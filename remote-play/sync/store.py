"""Versioned save store shared by the sync server and its tests.

A *save set* is the content of one title's `data` folder on the NAND, for
example `title/00010000/524d4350/data`, as a map  relative path -> sha1.
Blobs are stored once by sha1; every change creates a new numbered version.

Each device (`wii`, `dolphin`, later `iphone`) remembers its *base*: the
last version it was in sync with. Comparing device snapshot, base and head
gives the action:

    device == head                    -> in sync
    device != base, head == base      -> device changed      -> upload
    device == base, head != base      -> server is newer     -> download
    device != base, head != base      -> both changed        -> conflict
"""
from __future__ import annotations

import hashlib
import json
import re
import threading
import time
from pathlib import Path

# NAND titles, plus "gc/<ID4 as hex>": a Nintendont/Dolphin raw memory card.
TITLE_RE = re.compile(r"^(000100(00|01|04)|gc)/[0-9a-f]{8}$")
DEVICE_RE = re.compile(r"^[a-z][a-z0-9_-]{0,31}$")
SHA_RE = re.compile(r"^[0-9a-f]{40}$")
# Paths inside a save folder: no "..", no absolute paths, NAND-safe names.
PATH_RE = re.compile(r"^(?!.*\.\.)[A-Za-z0-9_.\-]+(/[A-Za-z0-9_.\-]+)*$")


def snapshot_equal(a: dict | None, b: dict | None) -> bool:
    return (a or {}) == (b or {})


class Store:
    def __init__(self, root: Path):
        self.root = root
        self.blobs = root / "blobs"
        self.titles = root / "titles"
        self.state_path = root / "state.json"
        self.lock = threading.RLock()
        self.blobs.mkdir(parents=True, exist_ok=True)
        self.titles.mkdir(parents=True, exist_ok=True)
        self.state = self._load()

    # ------------------------------------------------------------ state --
    def _load(self) -> dict:
        if self.state_path.exists():
            return json.loads(self.state_path.read_text())
        return {"titles": {}, "devices": {}, "games": {}}

    def _save(self) -> None:
        tmp = self.state_path.with_suffix(".tmp")
        tmp.write_text(json.dumps(self.state, indent=2, sort_keys=True))
        tmp.replace(self.state_path)

    def _title(self, tid: str) -> dict:
        return self.state["titles"].setdefault(
            tid, {"head": 0, "last": 0, "bases": {}, "conflicts": []})

    def touch_device(self, device: str, games: list | None = None) -> None:
        with self.lock:
            self.state["devices"].setdefault(device, {})["last_seen"] = time.time()
            if games is not None:
                self.state["games"][device] = games
            self._save()

    # ------------------------------------------------------------- wake --
    WAKE_WINDOW = 30 * 60  # the Wii may take 12+ minutes to notice the order

    def wake_requested(self, stay_on: bool = False) -> None:
        """Remember a remote wake; with stay_on the Wii is left on afterwards."""
        with self.lock:
            self.state["wake"] = 0 if stay_on else time.time()
            self._save()

    def device_done(self, device: str) -> bool:
        """A sync round finished. True if the Wii should go back to standby
        (it was woken remotely)."""
        with self.lock:
            now = time.time()
            self.state["devices"].setdefault(device, {})["last_done"] = now
            standby = device == "wii" and now - self.state.get("wake", 0) < self.WAKE_WINDOW
            if standby:
                self.state["wake"] = 0
            self._save()
            return standby

    # ------------------------------------------------------------ blobs --
    def has_blob(self, sha: str) -> bool:
        return (self.blobs / sha[:2] / sha).exists()

    def put_blob(self, sha: str, data: bytes) -> bool:
        if hashlib.sha1(data).hexdigest() != sha:
            return False
        d = self.blobs / sha[:2]
        d.mkdir(exist_ok=True)
        tmp = d / f".{sha}.tmp"
        tmp.write_bytes(data)
        tmp.replace(d / sha)
        return True

    def blob_path(self, sha: str) -> Path:
        return self.blobs / sha[:2] / sha

    # --------------------------------------------------------- versions --
    def version(self, tid: str, n: int) -> dict | None:
        if n == 0:
            return {"version": 0, "files": {}}
        p = self.titles / tid.replace("/", "-") / f"{n}.json"
        return json.loads(p.read_text()) if p.exists() else None

    def _write_version(self, tid: str, device: str, files: dict, make_head: bool = True) -> int:
        t = self._title(tid)
        n = t["last"] + 1
        d = self.titles / tid.replace("/", "-")
        d.mkdir(parents=True, exist_ok=True)
        rec = {"version": n, "title": tid, "source": device, "created": time.time(), "files": files}
        (d / f"{n}.json").write_text(json.dumps(rec, indent=2, sort_keys=True))
        t["last"] = n
        if make_head:
            t["head"] = n
        return n

    # ------------------------------------------------------------- sync --
    def plan(self, device: str, snapshots: dict) -> dict:
        """Decide what each title needs. snapshots: tid -> {path: {sha1, size}}."""
        out = {}
        with self.lock:
            tids = set(snapshots) | {
                tid for tid, t in self.state["titles"].items() if t["head"] > 0
            }
            for tid in sorted(tids):
                t = self._title(tid)
                head = self.version(tid, t["head"])["files"]
                base_n = t["bases"].get(device, 0)
                base = (self.version(tid, base_n) or {"files": {}})["files"]
                mine = snapshots.get(tid)
                if mine is None:
                    # Device does not have this title's save at all.
                    out[tid] = {"action": "download", "version": t["head"]}
                    continue
                if snapshot_equal(mine, head):
                    t["bases"][device] = t["head"]
                    out[tid] = {"action": "none", "version": t["head"]}
                elif snapshot_equal(head, base):
                    missing = sorted({f["sha1"] for f in mine.values()
                                      if not self.has_blob(f["sha1"])})
                    out[tid] = {"action": "upload", "missing": missing}
                elif snapshot_equal(mine, base):
                    out[tid] = {"action": "download", "version": t["head"]}
                else:
                    missing = sorted({f["sha1"] for f in mine.values()
                                      if not self.has_blob(f["sha1"])})
                    out[tid] = {"action": "conflict", "version": t["head"], "missing": missing}
            self._save()
        return out

    def commit(self, device: str, tid: str, files: dict, force: bool = False) -> dict:
        """Store the device's save set as the new head (after uploading blobs)."""
        with self.lock:
            missing = sorted({f["sha1"] for f in files.values() if not self.has_blob(f["sha1"])})
            if missing:
                return {"ok": False, "missing": missing}
            t = self._title(tid)
            base_n = t["bases"].get(device, 0)
            if t["head"] != base_n and not force and files != self.version(tid, t["head"])["files"]:
                # Someone else changed it meanwhile: keep this copy aside.
                for c in t["conflicts"]:
                    if c["device"] == device and self.version(tid, c["version"])["files"] == files:
                        return {"ok": False, "conflict": c["version"]}
                t["conflicts"] = [c for c in t["conflicts"] if c["device"] != device]
                n = self._write_version(tid, device, files, make_head=False)
                t["conflicts"].append({"version": n, "device": device, "created": time.time()})
                self._save()
                return {"ok": False, "conflict": n}
            n = self._write_version(tid, device, files)
            t["bases"][device] = n
            self._save()
            return {"ok": True, "version": n}

    def resolve(self, tid: str, n: int) -> bool:
        """The user picked version n (the head or a conflicting copy).

        Each device with a pending copy gets that copy as its base: its
        content is now "known", so the next plan says download (or none if
        its copy is the one picked) instead of conflict again.
        """
        with self.lock:
            t = self._title(tid)
            rec = self.version(tid, n)
            if rec is None or n == 0:
                return False
            pending = t["conflicts"]
            for c in pending:
                t["bases"][c["device"]] = c["version"]
            if n != t["head"]:
                new = self._write_version(tid, f"resolve:{rec['source']}", rec["files"])
                for c in pending:
                    if c["version"] == n:
                        t["bases"][c["device"]] = new
            t["conflicts"] = []
            self._save()
            return True

    def ack(self, device: str, tid: str, n: int) -> bool:
        """The device applied version n."""
        with self.lock:
            t = self._title(tid)
            if self.version(tid, n) is None:
                return False
            t["bases"][device] = n
            self._save()
            return True
