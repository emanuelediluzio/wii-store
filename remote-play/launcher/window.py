"""The launcher's window: a page served on 127.0.0.1 only.

Every request needs the random token in its path and a local Host header, so
other web pages (or DNS rebinding) cannot start games.
"""
from __future__ import annotations

import json
import secrets
import threading
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from remote_play import CONFLICT_HELP, Config, Conflict, play


class State:
    """What the page shows; also the ui object for play()."""

    def __init__(self):
        self.lock = threading.Lock()
        self.reset()

    def reset(self):
        self.phase, self.game, self.steps, self.message = "library", None, [], ""

    def step(self, msg):
        self.steps.append({"text": msg, "state": "running"})

    def done(self):
        if self.steps:
            self.steps[-1]["state"] = "done"

    def warn(self, msg):
        if self.steps:
            self.steps[-1]["state"] = "warn"
        self.message = msg

    def playing(self):
        self.phase = "playing"

    def public(self):
        return {"phase": self.phase, "game": self.game, "steps": self.steps, "message": self.message}


def make_server(cfg: Config, games: dict, server_url: str, port: int = 0, covers: bool = True):
    state = State()
    token = secrets.token_urlsafe(16)
    page = (Path(__file__).parent / "window.html").read_bytes()

    def run(game):
        try:
            play(cfg, game, state)
            state.phase = "finished"
        except Conflict:
            state.warn(CONFLICT_HELP.format(url=server_url))
            state.phase = "conflict"
        except Exception as e:                  # shown to the player
            state.warn(str(e))
            state.phase = "error"

    def start(gid) -> bool:
        with state.lock:
            if gid not in games or state.phase in ("loading", "playing"):
                return False
            state.reset()
            state.phase = "loading"
            state.game = {k: games[gid][k] for k in ("id", "title", "platform")}
        threading.Thread(target=run, args=(games[gid],), daemon=True).start()
        return True

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def _send(self, code, body, ctype="application/json"):
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("Referrer-Policy", "no-referrer")
            self.send_header("X-Frame-Options", "DENY")
            self.end_headers()
            self.wfile.write(body)

        def _route(self):
            host = (self.headers.get("Host") or "").split(":")[0]
            parts = self.path.strip("/").split("/", 1)
            if host not in ("127.0.0.1", "localhost") or not secrets.compare_digest(parts[0], token):
                self._send(404, b"{}")
                return None
            return parts[1] if len(parts) > 1 else ""

        def do_GET(self):
            r = self._route()
            if r is None:
                return
            if r == "":
                return self._send(200, page, "text/html; charset=utf-8")
            if r == "games":
                lst = [{k: g[k] for k in ("id", "title", "platform")} for g in games.values()]
                return self._send(200, json.dumps({"games": lst, "covers": covers,
                                                   "status": server_url}).encode())
            if r == "state":
                return self._send(200, json.dumps(state.public()).encode())
            self._send(404, b"{}")

        def do_POST(self):
            r = self._route()
            if r is None:
                return
            body = self.rfile.read(min(int(self.headers.get("Content-Length") or 0), 4096))
            if r == "play":
                try:
                    ok = start(json.loads(body)["id"])
                except (ValueError, KeyError, TypeError):
                    ok = False
                return self._send(200 if ok else 409, json.dumps({"ok": ok}).encode())
            if r == "back":
                if state.phase not in ("loading", "playing"):
                    state.reset()
                return self._send(200, b"{}")
            self._send(404, b"{}")

    httpd = ThreadingHTTPServer(("127.0.0.1", port), Handler)
    return httpd, f"http://127.0.0.1:{httpd.server_port}/{token}/", start


def serve(cfg, games, autostart, server_url, port, browser, covers):
    httpd, url, start = make_server(cfg, games, server_url, port, covers)
    print(f"Wii Remote Play: {url}  ({len(games)} games, Ctrl+C to quit)", flush=True)
    if autostart:
        start(autostart)
    if browser:
        webbrowser.open(url)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
