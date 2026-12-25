#!/usr/bin/env python3
"""Minimal WC24 server that turns on the Wii with a boot mail.

Runs on the home computer (Python 3.8+ standard library only). When armed, it
hands out one boot mail with a NANDBOOTINFO attachment at the Wii's next
request, then disarms itself.

Two ways for the mail to reach the Wii (see docs/research.md):

  A) A "message board" entry in the WC24 download list (wii-waketask adds it):
     the Wii fetches  GET /bootmail  every few minutes, in standby too.
     This is the one that wakes a real Wii.
  B) A mail server (nwc24msg.cfg pointed here, like RiiConnect24):
     POST /cgi-bin/check.cgi, /cgi-bin/receive.cgi, /cgi-bin/delete.cgi
     A real Wii downloads this mail and throws it away. Use --list-only.

Control (home network or tailnet only, there is no password):
  POST /arm      turn the Wii on at its next check
  POST /disarm   cancel
  GET  /status   current state

Start:
  python3 wii_wake_server.py --friend-code 1234567812345678 --list-only
"""
import argparse
import base64
import hashlib
import hmac
import json
import os
import secrets
import sys
import threading
import time
from email.utils import formatdate
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
from nandbootinfo import build as build_nandbootinfo  # noqa: E402

# HMAC key of the check.cgi answer (from RiiConnect24/Mail-Go, check.go).
MAIL_CHECK_KEY = bytes.fromhex("ce4cf29a3d6be1c2619172b5cb298c8972d450ad")
HOMEBREW_CHANNEL = 0x000100014C554C5A  # LULZ
CRLF = "\r\n"


class State:
    def __init__(self, path: str):
        self.path = path
        self.lock = threading.Lock()
        self.data = {"armed": False, "armed_at": None, "delivered_at": None}
        if os.path.exists(path):
            with open(path) as f:
                self.data.update(json.load(f))

    def save(self) -> None:
        with open(self.path, "w") as f:
            json.dump(self.data, f, indent=2)

    def set_armed(self, armed: bool) -> None:
        with self.lock:
            self.data["armed"] = armed
            self.data["armed_at"] = time.time() if armed else None
            self.save()

    def take(self) -> bool:
        """True if it was armed; disarms it (one delivery only)."""
        with self.lock:
            if not self.data["armed"]:
                return False
            self.data["armed"] = False
            self.data["delivered_at"] = time.time()
            self.save()
            return True


def default_appid(title_id: int) -> str:
    """WiiBrew: parameter-low title ID-group ID. 4842 ("HB") is the Homebrew
    Channel's group, which our channel inherits."""
    return "1-%08X-4842" % (title_id & 0xFFFFFFFF)


def new_mail_flag() -> str:
    """33 random digits, never all zero."""
    return "".join(secrets.choice("123456789") for _ in range(33))


def boot_mail(mlid: str, title_id: int, cmd: str, appid: str) -> str:
    """Mail with the title booting headers and a NANDBOOTINFO attachment.

    Headers from WiiBrew, MIME layout as in board_mail. Wakes a real Wii when
    delivered through the download list.
    """
    nbi = base64.b64encode(build_nandbootinfo(title_id)).decode()
    nbi = CRLF.join(nbi[i:i + 76] for i in range(0, len(nbi), 76))
    text = base64.b64encode("Remote Play".encode("utf-16-be")).decode()
    inner = "--wiiwake-%d" % time.time()
    return CRLF.join([
        f"Date: {formatdate(usegmt=True)}",
        "From: w9999999900000000@wii.com",
        "To: allusers@wii.com",
        f"Message-ID: <{secrets.token_hex(12)}@wii.com>",
        "Subject: ",
        "MIME-Version: 1.0",
        f"X-Wii-AppID: {appid}",
        f"X-Wii-Cmd: {cmd}",
        f'Content-Type: multipart/mixed; boundary="{inner}"',
        "Content-Transfer-Encoding: base64",
        "",
        f"--{inner}",
        "Content-Type: text/plain; charset=utf-16be",
        "Content-Transfer-Encoding: base64",
        "",
        text,
        "", "", "", "",
        f"--{inner}",
        "Content-Type: application/octet-stream;",
        " name=NANDBOOTINFO",
        "Content-Transfer-Encoding: base64",
        "Content-Disposition: attachment;",
        " filename=NANDBOOTINFO",
        "",
        nbi,
        "",
        f"--{inner}--",
        "",
    ])


def test_mails(mlid: str) -> list:
    """Test messages for the message board, one for each mix of sender and
    headers: the one that shows up tells which form the Wii accepts."""
    nintendo = "w9999999900000000@wii.com"
    own = f"{mlid}@wii.com"
    # WiiBrew's example values for a message board mail
    board = ["X-Wii-AppID: 3-48414541-3031", "X-Wii-Cmd: 00048001"]
    out = []
    for name, sender, extra in (("A", own, []), ("B", own, board),
                                ("C", nintendo, []), ("D", nintendo, board)):
        text = base64.b64encode(f"Test {name}".encode("utf-16-be")).decode()
        out.append(CRLF.join([
            f"Date: {formatdate(usegmt=False)}",
            f"From: {sender}",
            f"To: {mlid}@wii.com",
            f"Message-ID: <{secrets.token_hex(12)}@wii.com>",
            "Subject: ",
            "MIME-Version: 1.0",
            "Content-Type: text/plain; charset=utf-16BE",
            "Content-Transfer-Encoding: base64",
            *extra, "", text, ""]))
    return out


def download_body(mails: list) -> str:
    """Container for messages fetched through the download list (not the mail
    server): format from WiiBrew and WiiLink's announcements."""
    b = "--BoundaryForDL%s/%07d" % (time.strftime("%Y%m%d%H%M"), secrets.randbelow(10**7))
    head = f"{b}{CRLF}Content-Type: text/plain{CRLF}{CRLF}"
    return (head + "This part is ignored." + CRLF * 4
            + "".join(f"{head}{m}{CRLF}" for m in mails) + f"{b}--{CRLF}")


def board_mail() -> str:
    """Test message for the message board, like WiiLink's announcements."""
    b64 = lambda t: base64.b64encode(t.encode("utf-16-be")).decode()
    inner = "--wiitest-%d" % time.time()
    return CRLF.join([
        f"Date: {formatdate(usegmt=True)}",
        "From: w9999999900000000@wii.com",
        "To: allusers@wii.com",
        f"Message-ID: <{secrets.token_hex(12)}@wii.com>",
        "Subject: ",
        "MIME-Version: 1.0",
        f"X-Wii-AltName: {b64('Remote Play')}",
        "X-Wii-MB-NoReply: 1",
        f'Content-Type: multipart/mixed; boundary="{inner}"',
        "Content-Transfer-Encoding: base64",
        "",
        f"--{inner}",
        "Content-Type: text/plain; charset=utf-16be",
        "Content-Transfer-Encoding: base64",
        "",
        b64("Remote Play test: it works!"),
        "", "", "", "",
        f"--{inner}--",
        "",
    ])


def make_handler(state: State, cfg: argparse.Namespace):
    mlid = "w%016d" % cfg.friend_code

    class Handler(BaseHTTPRequestHandler):
        server_version = "wii-remote-play-wake/0.1"

        def log_message(self, fmt, *args):
            sys.stderr.write("%s %s\n" % (time.strftime("%H:%M:%S"), fmt % args))

        def send_text(self, body: str, status=200, ctype="text/plain;charset=utf-8",
                      headers=None) -> None:
            raw = body.encode()
            self.send_response(status)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(raw)))
            for k, v in (headers or {}).items():
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(raw)

        def form(self) -> dict:
            n = int(self.headers.get("Content-Length") or 0)
            body = self.rfile.read(n).decode("latin-1") if n else ""
            f = {k: v[0] for k, v in parse_qs(body).items()}
            # never passwd, mlid or chlng: they identify the console
            shown = {k: f[k] for k in ("maxsize", "delnum") if k in f}
            if shown:
                self.log_message("%s %s", self.path, shown)
            return f

        def mail(self) -> str:
            return boot_mail(mlid, cfg.title_id, cfg.cmd, cfg.appid)

        # --- way A: WC24 download list ----------------------------------
        def do_GET(self):
            if self.path.split("?")[0] == "/bootmail":
                if state.take():
                    plain = state.data.get("plain")
                    self.log_message("%s delivered through /bootmail",
                                     "test message" if plain else "wake order")
                    self.send_text(download_body([board_mail() if plain else self.mail()]),
                                   ctype="text/plain",
                                   headers={"Last-Modified": formatdate(usegmt=True)})
                else:
                    self.send_response(304)
                    self.end_headers()
            elif self.path == "/status":
                self.send_text(json.dumps(state.data, indent=2), ctype="application/json")
            else:
                self.send_text("not found\n", 404)

        def do_POST(self):
            path = self.path.split("?")[0]
            if path == "/testmail":
                state.data["plain"] = True
                state.set_armed(True)
                self.send_text("ready: test message at the next check\n")
            elif path == "/arm":
                state.data["plain"] = False
                state.set_armed(True)
                self.send_text("armed: the Wii will turn on at its next check\n")
            elif path == "/disarm":
                state.set_armed(False)
                self.send_text("disarmed\n")
            elif path == "/cgi-bin/check.cgi":
                self.check(self.form())
            elif path == "/cgi-bin/receive.cgi":
                self.receive(self.form())
            elif path == "/cgi-bin/delete.cgi":
                f = self.form()
                self.send_text(f"cd=100\nmsg=Success.\ndeletenum={f.get('delnum', '0')}")
            else:
                self.send_text("not found\n", 404)

        # --- way B: mail server ------------------------------------------
        def check(self, f: dict) -> None:
            interval = str(cfg.interval)
            # KD seems to download only when mail.flag changes: with a fixed
            # value the second boot mail is ignored.
            # With --list-only there is no normal mail: KD discards it, and
            # it would use up the order meant for the download list.
            armed = state.data["armed"] and not cfg.list_only
            flag = new_mail_flag() if armed else ("0" * 33)
            msg = "\n".join([f.get("chlng", ""), mlid, flag, interval]).encode()
            res = hmac.new(MAIL_CHECK_KEY, msg, hashlib.sha1).hexdigest()
            self.send_text(
                f"cd=100\nmsg=Success.\nres={res}\nmail.flag={flag}\ninterval={interval}",
                headers={"X-Wii-Mail-Download-Span": interval,
                         "X-Wii-Mail-Check-Span": interval})

        def receive(self, f: dict) -> None:
            boundary = "%s/%d" % (time.strftime("%Y%m%d%H%M"), os.getpid())
            mails = []
            if not cfg.list_only and state.take():
                if state.data.get("plain"):
                    mails = test_mails(mlid)
                    self.log_message("%d test messages delivered", len(mails))
                else:
                    mails.append(self.mail())
                    self.log_message("boot mail delivered through receive.cgi")
            parts = "".join(f"\r\n--{boundary}\r\nContent-Type: text/plain\r\n\r\n{m}"
                            for m in mails)
            size = sum(len(m) for m in mails)
            body = (f"--{boundary}\r\nContent-Type: text/plain\r\n\r\n"
                    "This part is ignored.\r\n\r\n\r\n\n"
                    f"cd=100\nmsg=Success.\nmailnum={len(mails)}\nmailsize={size}\n"
                    f"allnum={len(mails)}\n{parts}\r\n--{boundary}--\r\n")
            self.send_text(body, ctype=f"multipart/mixed; boundary={boundary}")

    return Handler


def main() -> None:
    p = argparse.ArgumentParser(description="WC24 server that turns on the Wii")
    p.add_argument("--friend-code", type=int, required=True,
                   help="the Wii's friend code (16 digits, from nwc24msg.cfg)")
    p.add_argument("--title-id", type=lambda s: int(s, 16), default=HOMEBREW_CHANNEL,
                   help="title to boot (default: Homebrew Channel)")
    p.add_argument("--cmd", default="00020002", help="X-Wii-Cmd value")
    p.add_argument("--appid", default=None,
                   help="X-Wii-AppID value (default: 1-<low title ID>-4842, "
                        "the title to boot)")
    p.add_argument("--interval", type=int, default=1,
                   help="polling interval suggested to the Wii (minutes)")
    p.add_argument("--list-only", action="store_true",
                   help="deliver only through the download list (/bootmail)")
    p.add_argument("--host", default="0.0.0.0")
    p.add_argument("--port", type=int, default=8080)
    p.add_argument("--state", default="wii_wake_state.json")
    cfg = p.parse_args()
    if not cfg.appid:
        cfg.appid = default_appid(cfg.title_id)
    state = State(cfg.state)
    srv = ThreadingHTTPServer((cfg.host, cfg.port), make_handler(state, cfg))
    print(f"wake server listening on {cfg.host}:{cfg.port} (armed: {state.data['armed']})")
    srv.serve_forever()


if __name__ == "__main__":
    main()
