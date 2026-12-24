#!/usr/bin/env python3
"""Send a .dol to the Homebrew Channel over the network (wiiload, TCP 4299).

    python3 tools/wiiload.py <wii ip> boot.dol [arguments for the program...]

The Homebrew Channel must be open on the Wii. Nothing is stored on the console.
"""
import socket
import struct
import sys
import zlib
from pathlib import Path


def payload(name: str, data: bytes, args: list) -> bytes:
    """HAXX, protocol 0.5, args length, zlib data length, original length."""
    argv = b"".join(a.encode() + b"\0" for a in [name, *args])
    packed = zlib.compress(data, 9)
    return b"HAXX" + struct.pack(">BBHII", 0, 5, len(argv), len(packed), len(data)) + packed + argv


MARKER = b"@WRP_SERVER@".ljust(128, b"\0")


def bake(data: bytes, args: list) -> bytes:
    """Write the server address into the slot wii-sync reserves for it."""
    url = next((a for a in args if a.startswith("http://")), "").encode()
    if not url or len(url) >= len(MARKER) or data.count(MARKER) != 1:
        return data
    return data.replace(MARKER, url.ljust(len(MARKER), b"\0"))


def main() -> None:
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    ip, dol = sys.argv[1], Path(sys.argv[2])
    with socket.create_connection((ip, 4299), timeout=90) as s:
        s.sendall(payload(dol.name, bake(dol.read_bytes(), sys.argv[3:]), sys.argv[3:]))
        s.shutdown(socket.SHUT_WR)
        s.settimeout(90)
        while s.recv(64):      # stay until the Wii has read it all and closed
            pass
    print(f"sent {dol.name} to {ip}")


if __name__ == "__main__":
    main()
