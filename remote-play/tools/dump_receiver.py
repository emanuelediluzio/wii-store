#!/usr/bin/env python3
"""Receives the files sent by wii-maildump. LAN only, no authentication.

  dump_receiver.py <empty output folder> [--port 8092]

The files identify the console (friend code, mail): keep them private.
"""
import argparse
import os
import re
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

NAMES = {"NANDBOOTINFO", "misc.bin", "nwc24msg.cfg", "wc24recv.ctl", "wc24recv.mbx"}
MAX_SIZE = 16 * 2**20


def main() -> None:
    a = argparse.ArgumentParser()
    a.add_argument("out", type=Path)
    a.add_argument("--port", type=int, default=8092)
    a = a.parse_args()
    os.umask(0o077)
    a.out.mkdir(parents=True, exist_ok=True)

    class Handler(BaseHTTPRequestHandler):
        def do_PUT(self):
            m = re.fullmatch(r"/([\w.]+)/(\d{1,8})", self.path)
            n = int(self.headers.get("Content-Length") or 0)
            if not m or m[1] not in NAMES or int(m[2]) + n > MAX_SIZE:
                self.send_error(400)
                return
            data = self.rfile.read(n)
            if len(data) != n:
                return
            path = a.out / m[1]
            with open(path, "r+b" if path.exists() else "w+b") as f:
                f.seek(int(m[2]))
                f.write(data)
            self.send_response(201)
            self.send_header("Content-Length", "0")
            self.end_headers()

    HTTPServer(("", a.port), Handler).serve_forever()


if __name__ == "__main__":
    main()
