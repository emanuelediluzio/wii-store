#!/usr/bin/env python3
"""Reads and edits the Wii's /shared2/wc24/nwc24msg.cfg.

Layout from https://wiibrew.org/wiki//shared2/wc24/nwc24msg.cfg

Commands:
  info        <file>                 show the fields and check the checksum
  set-wakeup  <file> <0|1>           set the wakeup flag (0x3F8)
  set-url     <file> <slot> <url>    set a URL (slot 0..4)

Before writing it makes <file>.bak, and it refuses to go on if the original
checksum does not match (unexpected format).
"""
import shutil
import struct
import sys

SIZE = 0x400
MAGIC = b"WcCf"
OFF_WAKEUP = 0x3F8
OFF_CHECKSUM = 0x3FC
OFF_URLS = 0x9C
URL_LEN = 0x80
URL_SLOTS = ["account", "check", "receive", "delete", "send"]


def checksum(data: bytes) -> int:
    """Sum of the big-endian words in the first 1020 bytes, & 0xFFFFFFFF."""
    words = struct.unpack(">255I", data[:OFF_CHECKSUM])
    return sum(words) & 0xFFFFFFFF


def load(path: str) -> bytearray:
    with open(path, "rb") as f:
        data = bytearray(f.read())
    if len(data) != SIZE:
        sys.exit(f"error: size is {len(data)} bytes, expected {SIZE}")
    if data[:4] != MAGIC:
        sys.exit(f"error: magic {bytes(data[:4])!r}, expected {MAGIC!r}")
    return data


def stored_checksum(data: bytes) -> int:
    return struct.unpack_from(">I", data, OFF_CHECKSUM)[0]


def cstr(raw: bytes) -> str:
    return raw.split(b"\0", 1)[0].decode("ascii", "replace")


def info(path: str) -> None:
    data = load(path)
    version, = struct.unpack_from(">I", data, 0x4)
    fc, = struct.unpack_from(">Q", data, 0x8)
    reg, = struct.unpack_from(">I", data, 0x14)
    wakeup, = struct.unpack_from(">I", data, OFF_WAKEUP)
    stored, calc = stored_checksum(data), checksum(data)
    print(f"version        : {version}")
    print(f"friend code    : {fc:016d}")
    print(f"registered     : {'yes' if reg == 2 else 'no'} ({reg})")
    print(f"mail domain    : {cstr(data[0x18:0x58])}")
    for i, name in enumerate(URL_SLOTS):
        off = OFF_URLS + i * URL_LEN
        print(f"url {i} {name:<8} : {cstr(data[off:off + URL_LEN])}")
    print(f"wakeup flag    : {wakeup}")
    status = "OK" if stored == calc else "MISMATCH"
    print(f"checksum       : stored {stored:08X}, computed {calc:08X} -> {status}")


def write(path: str, data: bytearray) -> None:
    struct.pack_into(">I", data, OFF_CHECKSUM, checksum(data))
    shutil.copy2(path, path + ".bak")
    with open(path, "wb") as f:
        f.write(data)
    print(f"wrote {path} (backup in {path}.bak), checksum {checksum(data):08X}")


def require_valid(data: bytes) -> None:
    if stored_checksum(data) != checksum(data):
        sys.exit("error: the original checksum does not match, nothing changed")


def set_wakeup(path: str, value: str) -> None:
    data = load(path)
    require_valid(data)
    struct.pack_into(">I", data, OFF_WAKEUP, int(value, 0))
    write(path, data)


def set_url(path: str, slot: str, url: str) -> None:
    data = load(path)
    require_valid(data)
    i = int(slot)
    if not 0 <= i < len(URL_SLOTS):
        sys.exit("error: slot must be 0..4")
    raw = url.encode("ascii")
    if len(raw) >= URL_LEN:
        sys.exit(f"error: URL too long (max {URL_LEN - 1} characters)")
    off = OFF_URLS + i * URL_LEN
    data[off:off + URL_LEN] = raw.ljust(URL_LEN, b"\0")
    write(path, data)


def main(argv: list) -> None:
    commands = {"info": (info, 1), "set-wakeup": (set_wakeup, 2), "set-url": (set_url, 3)}
    if len(argv) < 2 or argv[1] not in commands or len(argv) - 2 != commands[argv[1]][1]:
        sys.exit(__doc__)
    fn, _ = commands[argv[1]]
    fn(*argv[2:])


if __name__ == "__main__":
    main(sys.argv)
