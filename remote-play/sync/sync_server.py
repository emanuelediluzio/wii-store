#!/usr/bin/env python3
"""wii-remote-play — save sync server (runs on the home Linux box).

Keeps every Wii save in versions and tells each device (the real Wii, the
Dolphin launcher, later an iPhone) what to upload or download. It can also
arm the wake server, so the launcher can say "wake the Wii and fetch its
saves".

API (JSON, v1)
  POST /api/v1/devices/<dev>/plan      {"titles": {tid: {path: {sha1,size}}},
                                        "games": [...]}         -> actions per title
  POST /api/v1/devices/<dev>/commit    {"title": tid, "files": {...}, "force": false}
  POST /api/v1/devices/<dev>/ack       {"title": tid, "version": n}
  POST /api/v1/devices/<dev>/log       {"line": "..."}          (printed)
  POST /api/v1/devices/<dev>/done      {}                       -> {"standby": bool}
  GET  /                               status page, conflict resolution
  GET  /api/v1/titles/<hi>/<lo>/versions/<n>                    -> manifest
  POST /api/v1/titles/<hi>/<lo>/resolve {"version": n}          -> pick a conflict copy
  PUT  /api/v1/blobs/<sha1>            raw bytes (checked against sha1)
  GET  /api/v1/blobs/<sha1>
  GET  /api/v1/status                  devices, titles, conflicts, games
  POST /api/v1/wake                    {"stay_on": bool}: arms the wake server (--wake-url)

Standard library only. No authentication: LAN / tailnet only.
"""
from __future__ import annotations

import argparse
import json
import sys
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from store import DEVICE_RE, PATH_RE, SHA_RE, TITLE_RE, Store

MAX_BLOB = 64 << 20     # saves are a few MiB, memory cards up to 16 MiB


def valid_files(files) -> bool:
    if not isinstance(files, dict):
        return False
    for path, f in files.items():
        if not PATH_RE.match(path) or not isinstance(f, dict):
            return False
        if not SHA_RE.match(str(f.get("sha1", ""))) or not isinstance(f.get("size"), int):
            return False
    return True


class Handler(BaseHTTPRequestHandler):
    store: Store
    wake_url: str | None = None
    server_version = "wii-remote-play-sync/0.1"

    # ------------------------------------------------------------ utils --
    def _json(self, code: int, obj) -> None:
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _body(self, limit: int) -> bytes | None:
        n = int(self.headers.get("Content-Length") or 0)
        if n > limit:
            return None
        return self.rfile.read(n)

    def _json_body(self):
        raw = self._body(16 << 20)
        try:
            return json.loads(raw or b"{}")
        except ValueError:
            return None

    def _parts(self):
        return self.path.split("?", 1)[0].strip("/").split("/")

    # ------------------------------------------------------------- GET --
    def do_GET(self):
        p = self._parts()
        if p == [""]:
            page = (Path(__file__).parent / "status.html").read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(page)))
            self.send_header("X-Frame-Options", "DENY")
            self.end_headers()
            self.wfile.write(page)
            return
        if p == ["api", "v1", "status"]:
            st = self.store.state
            return self._json(200, {
                "devices": st["devices"],
                "games": st["games"],
                "titles": {tid: {"head": t["head"], "bases": t["bases"], "conflicts": t["conflicts"]}
                           for tid, t in st["titles"].items()},
            })
        if len(p) == 4 and p[:3] == ["api", "v1", "blobs"] and SHA_RE.match(p[3]):
            path = self.store.blob_path(p[3])
            if not path.exists():
                return self._json(404, {"error": "no such blob"})
            data = path.read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return
        if len(p) == 7 and p[:3] == ["api", "v1", "titles"] and p[5] == "versions":
            tid = f"{p[3]}/{p[4]}"
            if TITLE_RE.match(tid) and p[6].isdigit():
                rec = self.store.version(tid, int(p[6]))
                if rec is not None:
                    return self._json(200, rec)
        self._json(404, {"error": "not found"})

    # ------------------------------------------------------------- PUT --
    def do_PUT(self):
        p = self._parts()
        if len(p) == 4 and p[:3] == ["api", "v1", "blobs"] and SHA_RE.match(p[3]):
            data = self._body(MAX_BLOB)
            if data is None:
                return self._json(413, {"error": "too large"})
            if not self.store.put_blob(p[3], data):
                return self._json(400, {"error": "sha1 mismatch"})
            return self._json(201, {"ok": True})
        self._json(404, {"error": "not found"})

    # ------------------------------------------------------------ POST --
    def do_POST(self):
        p = self._parts()
        # A web page from another origin cannot send this type without a CORS
        # preflight (which we never answer): blocks cross-site requests.
        if not (self.headers.get("Content-Type") or "").startswith("application/json"):
            return self._json(415, {"error": "Content-Type must be application/json"})
        if p == ["api", "v1", "wake"]:
            body = self._json_body()
            return self._wake(isinstance(body, dict) and body.get("stay_on") is True)
        body = self._json_body()
        if body is None:
            return self._json(400, {"error": "bad json"})

        if len(p) == 5 and p[:3] == ["api", "v1", "devices"] and DEVICE_RE.match(p[3]):
            dev, op = p[3], p[4]
            if op == "plan":
                titles = body.get("titles", {})
                if not isinstance(titles, dict) or not all(
                        TITLE_RE.match(t) and valid_files(f) for t, f in titles.items()):
                    return self._json(400, {"error": "bad titles"})
                games = body.get("games")
                self.store.touch_device(dev, games if isinstance(games, list) else None)
                return self._json(200, {"actions": self.store.plan(dev, titles)})
            if op == "commit":
                tid, files = body.get("title", ""), body.get("files")
                if not TITLE_RE.match(tid) or not valid_files(files):
                    return self._json(400, {"error": "bad commit"})
                return self._json(200, self.store.commit(dev, tid, files, bool(body.get("force"))))
            if op == "log":     # what the homebrew shows on the TV
                line = str(body.get("line", ""))[:200]
                print(f"[{dev}] {line!r}", file=sys.stderr, flush=True)
                return self._json(200, {"ok": True})
            if op == "done":
                return self._json(200, {"standby": self.store.device_done(dev)})
            if op == "ack":
                tid, n = body.get("title", ""), body.get("version")
                if not TITLE_RE.match(tid) or not isinstance(n, int):
                    return self._json(400, {"error": "bad ack"})
                return self._json(200, {"ok": self.store.ack(dev, tid, n)})

        if len(p) == 6 and p[:3] == ["api", "v1", "titles"] and p[5] == "resolve":
            tid, n = f"{p[3]}/{p[4]}", body.get("version")
            if TITLE_RE.match(tid) and isinstance(n, int):
                return self._json(200, {"ok": self.store.resolve(tid, n)})
        self._json(404, {"error": "not found"})

    def _wake(self, stay_on: bool):
        if not self.wake_url:
            return self._json(501, {"error": "no --wake-url configured"})
        try:
            req = urllib.request.Request(self.wake_url.rstrip("/") + "/arm", method="POST")
            with urllib.request.urlopen(req, timeout=5):
                pass                    # any 2xx means armed
        except OSError as e:
            return self._json(502, {"error": f"wake server: {e}"})
        self.store.wake_requested(stay_on)
        return self._json(200, {"ok": True})


def main() -> None:
    ap = argparse.ArgumentParser(description="wii-remote-play save sync server")
    ap.add_argument("--store", type=Path, default=Path("saves_store"))
    ap.add_argument("--wake-url", help="wake server, e.g. http://127.0.0.1:8080")
    ap.add_argument("--host", default="0.0.0.0")
    ap.add_argument("--port", type=int, default=8091)
    a = ap.parse_args()
    Handler.store = Store(a.store)
    Handler.wake_url = a.wake_url
    print(f"sync server on {a.host}:{a.port}, store {a.store}")
    ThreadingHTTPServer((a.host, a.port), Handler).serve_forever()


if __name__ == "__main__":
    main()
