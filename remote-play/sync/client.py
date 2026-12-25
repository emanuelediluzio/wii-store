#!/usr/bin/env python3
"""wii-remote-play — sync client for a NAND folder on disk.

Syncs the saves found in a folder laid out like the Wii NAND
(`<root>/title/00010000/<lo>/data/...`) with the sync server. Dolphin's
`<user>/Wii` folder has exactly that layout, so this is what the launcher
uses for Dolphin. Pointed at a NAND extracted from a backup, it can also
stand in for the real Wii while testing.

    python3 sync/client.py --server http://127.0.0.1:8091 --device dolphin \
        --nand ~/dolphin-user/Wii
"""
from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import time
import re
import urllib.request
from pathlib import Path

# Disc games, downloaded channels (WiiWare/VC) and disc channels.
TITLE_TYPES = ("00010000", "00010001", "00010004")
# System titles in 00010001 that have nothing worth syncing.
SKIP = {"00010001/4c554c5a",   # Homebrew Channel
        "00010001/48415858"}   # HBC (old ID)


# The server only accepts these names; a title with anything else is skipped.
SAFE_PATH = re.compile(r"^(?!.*\.\.)[A-Za-z0-9_.\-]+(/[A-Za-z0-9_.\-]+)*$")


# --------------------------------------------------- GameCube memory cards --

def card_file(cards: Path, tid: str) -> Path:
    """gc/<hex ID4> -> <cards>/<ID4>.<region>.raw (the name Dolphin expects:
    it inserts the region into the configured memory card path)."""
    id4 = bytes.fromhex(tid.split("/")[1]).decode("ascii")
    if not re.fullmatch(r"[A-Z0-9]{4}", id4):
        raise ValueError(f"bad GameCube id in {tid}")
    region = {"E": "USA", "J": "JAP"}.get(id4[3], "EUR")
    return cards / f"{id4}.{region}.raw"


def scan_cards(cards: Path, only: set[str] | None = None) -> dict:
    out = {}
    if not cards.is_dir():
        return out
    for f in sorted(cards.glob("*.raw")):
        id4 = f.name.split(".")[0]
        if not re.fullmatch(r"[A-Z0-9]{4}", id4):
            continue
        tid = "gc/" + id4.encode().hex()
        if only and tid not in only:
            continue
        b = f.read_bytes()
        out[tid] = {"card.raw": {"sha1": hashlib.sha1(b).hexdigest(), "size": len(b)}}
    return out


def apply_card(cards: Path, tid: str, data: bytes, backup_root: Path) -> None:
    dest = card_file(cards, tid)
    cards.mkdir(parents=True, exist_ok=True)
    if dest.exists():
        keep = backup_root / tid.replace("/", "-")
        keep.mkdir(parents=True, exist_ok=True)
        shutil.copy2(dest, keep / f"{time.strftime('%Y%m%d-%H%M%S')}-{dest.name}")
    tmp = dest.with_suffix(".wrp-tmp")
    tmp.write_bytes(data)
    tmp.replace(dest)


# -------------------------------------------------------------- NAND scan --

def scan(root: Path, only: set[str] | None = None) -> dict:
    """tid -> {relative path: {sha1, size}} for every title with a data folder."""
    out = {}
    for hi in TITLE_TYPES:
        base = root / "title" / hi
        if not base.is_dir():
            continue
        for lo_dir in sorted(base.iterdir()):
            tid = f"{hi}/{lo_dir.name.lower()}"
            data = lo_dir / "data"
            if tid in SKIP or not data.is_dir() or (only and tid not in only):
                continue
            files = {}
            for f in sorted(data.rglob("*")):
                if f.is_file():
                    b = f.read_bytes()
                    files[f.relative_to(data).as_posix()] = {
                        "sha1": hashlib.sha1(b).hexdigest(), "size": len(b)}
            bad = [rel for rel in files if not SAFE_PATH.match(rel)]
            if files and not bad:
                out[tid] = files
    return out


def apply_version(root: Path, tid: str, files: dict, blobs: dict, backup_root: Path) -> None:
    """Replace a title's data folder with `files`, keeping a backup of the old one."""
    data = root / "title" / tid / "data"
    if data.is_dir() and any(data.iterdir()):
        dest = backup_root / tid.replace("/", "-") / time.strftime("%Y%m%d-%H%M%S")
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copytree(data, dest)
    tmp = data.with_name("data.wrp-tmp")
    shutil.rmtree(tmp, ignore_errors=True)
    for rel, meta in files.items():
        p = tmp / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(blobs[meta["sha1"]])
    tmp.mkdir(parents=True, exist_ok=True)
    shutil.rmtree(data, ignore_errors=True)
    tmp.rename(data)


# ------------------------------------------------------------------ HTTP --

class Server:
    def __init__(self, url: str):
        self.url = url.rstrip("/")

    def _req(self, method: str, path: str, body: bytes | None = None, ctype: str = "application/json"):
        req = urllib.request.Request(self.url + path, data=body, method=method)
        if body is not None:
            req.add_header("Content-Type", ctype)
        with urllib.request.urlopen(req, timeout=30) as r:
            return r.read()

    def post(self, path: str, obj) -> dict:
        return json.loads(self._req("POST", path, json.dumps(obj).encode()))

    def get_json(self, path: str) -> dict:
        return json.loads(self._req("GET", path))

    def get_blob(self, sha: str) -> bytes:
        data = self._req("GET", f"/api/v1/blobs/{sha}")
        if hashlib.sha1(data).hexdigest() != sha:
            raise IOError(f"corrupt blob {sha}")
        return data

    def put_blob(self, sha: str, data: bytes) -> None:
        self._req("PUT", f"/api/v1/blobs/{sha}", data, "application/octet-stream")


# ------------------------------------------------------------------ sync --

def sync(server: Server, device: str, root: Path, backup_root: Path,
         only: set[str] | None = None, games: list | None = None, log=print,
         cards: Path | None = None) -> dict:
    """One full round. Returns {tid: result} with result in
    none / uploaded / downloaded / conflict / error."""
    local = scan(root, only)
    if cards:
        local.update(scan_cards(cards, only))

    def source(tid: str, rel: str) -> Path:
        if tid.startswith("gc/"):
            return card_file(cards, tid)
        return root / "title" / tid / "data" / rel

    body = {"titles": local}
    if games is not None:
        body["games"] = games
    plan = server.post(f"/api/v1/devices/{device}/plan", body)["actions"]
    results = {}
    for tid, act in plan.items():
        if only and tid not in only:
            continue
        kind = act["action"]
        try:
            if kind in ("upload", "conflict"):
                # On conflict the server keeps this copy aside (no data lost)
                # and the user picks one later with /resolve.
                files = local[tid]
                by_sha = {}
                for rel, meta in files.items():
                    by_sha.setdefault(meta["sha1"], rel)
                for sha in act.get("missing", []):
                    server.put_blob(sha, source(tid, by_sha[sha]).read_bytes())
                r = server.post(f"/api/v1/devices/{device}/commit", {"title": tid, "files": files})
                results[tid] = "uploaded" if r.get("ok") else f"conflict (copy v{r.get('conflict')})"
            elif kind == "download":
                rec = server.get_json(f"/api/v1/titles/{tid}/versions/{act['version']}")
                blobs = {m["sha1"]: server.get_blob(m["sha1"]) for m in rec["files"].values()}
                if tid.startswith("gc/"):
                    if not cards:
                        continue    # this device keeps no memory cards
                    apply_card(cards, tid, blobs[rec["files"]["card.raw"]["sha1"]], backup_root)
                elif rec["files"]:
                    apply_version(root, tid, rec["files"], blobs, backup_root)
                server.post(f"/api/v1/devices/{device}/ack", {"title": tid, "version": rec["version"]})
                results[tid] = "downloaded"
            else:
                results[tid] = kind
        except (OSError, KeyError, ValueError) as e:
            results[tid] = f"error: {e}"
        log(f"  {tid}: {results[tid]}")
    return results


def main() -> None:
    ap = argparse.ArgumentParser(description="sync a NAND folder's saves with the sync server")
    ap.add_argument("--server", required=True)
    ap.add_argument("--device", required=True, help="e.g. dolphin, wii-test")
    ap.add_argument("--nand", required=True, type=Path, help="folder with title/0001xxxx/...")
    ap.add_argument("--backups", type=Path, help="where old save folders go (default: <nand>/../wrp-backups)")
    ap.add_argument("--cards", type=Path, help="folder with GameCube memory cards (<ID4>.<REGION>.raw)")
    ap.add_argument("--title", action="append", help="only this title, e.g. 00010000/524d4350")
    a = ap.parse_args()
    backups = a.backups or a.nand.parent / "wrp-backups"
    sync(Server(a.server), a.device, a.nand, backups, set(a.title) if a.title else None,
         cards=a.cards)


if __name__ == "__main__":
    main()
