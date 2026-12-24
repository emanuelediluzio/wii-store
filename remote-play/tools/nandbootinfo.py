#!/usr/bin/env python3
"""Creates or reads a NANDBOOTINFO file (/shared2/sys/NANDBOOTINFO).

Layout and argument packing as in libogc (libogc/wiilaunch.c):
  0x00 u32 checksum   sum of the big-endian words after the first
  0x04 u32 argsoff
  0x08 u8  unk1, u8 unk2, u8 apptype, u8 titletype
  0x0C u32 launchcode
  0x10 u32 unknown[2]
  0x18 u64 launcher
  0x20 u8  argbuf[0x1000]
0x1020 bytes in all. Checksum verified on a real NANDBOOTINFO.

For WC24 title booting WiiBrew gives titletype = 8 and argv[0] = title ID in
ASCII hex. apptype 0x80 as in yellows8's libwc24. On the console we tested the
Wii Menu ignored the title with 0x80 and 0x81: wii-bootpick reads this file
instead.

Usage:
  nandbootinfo.py make <titleid> <output> [--titletype 8] [--launchcode 0] [arg ...]
  nandbootinfo.py info <file>

Example (Homebrew Channel, LULZ):
  nandbootinfo.py make 000100014C554C5A NANDBOOTINFO
"""
import argparse
import struct
import sys

SIZE = 0x1020
ARGBUF = 0x20
ARGBUF_SIZE = 0x1000
SYSMENU = 0x0000000100000002


def checksum(data: bytes) -> int:
    words = struct.unpack(">%dI" % (len(data) // 4), data)
    return sum(words[1:]) & 0xFFFFFFFF


def build(title_id: int, extra_args=(), titletype=8, apptype=0x80,
          launchcode=0, launcher=SYSMENU) -> bytes:
    argv = ["%016x" % title_id, *extra_args]
    raw = [a.encode("ascii") + b"\0" for a in argv]
    argslen = sum(len(a) for a in raw)
    buflen = ((argslen + 3) & ~3) + 4 * len(argv) + 8
    if buflen > ARGBUF_SIZE:
        raise ValueError("arguments too long")

    buf = bytearray(ARGBUF_SIZE)
    argp = ARGBUF_SIZE - argslen
    argvp = ARGBUF_SIZE - buflen
    argsoff = 0x1000 + argvp
    struct.pack_into(">I", buf, argvp, len(argv))
    argvp += 4
    for a in raw:
        buf[argp:argp + len(a)] = a
        struct.pack_into(">I", buf, argvp, argp + 0x1000)
        argvp += 4
        argp += len(a)
    struct.pack_into(">I", buf, argvp, 0)

    data = bytearray(SIZE)
    struct.pack_into(">IIBBBBIIIQ", data, 0, 0, argsoff, 0, 0, apptype,
                     titletype, launchcode, 0, 0, launcher)
    data[ARGBUF:] = buf
    struct.pack_into(">I", data, 0, checksum(data))
    return bytes(data)


def describe(data: bytes) -> str:
    (stored, argsoff, _, _, apptype, titletype, launchcode, _, _,
     launcher) = struct.unpack_from(">IIBBBBIIIQ", data, 0)
    lines = [
        f"size       : {len(data):#x}",
        f"checksum   : {stored:08X} (computed {checksum(data):08X})",
        f"argsoff    : {argsoff:#x}",
        f"apptype    : {apptype:#x}",
        f"titletype  : {titletype}",
        f"launchcode : {launchcode}",
        f"launcher   : {launcher:016X}",
    ]
    if argsoff:
        base = argsoff - 0x1000 + ARGBUF
        argc, = struct.unpack_from(">I", data, base)
        for i in range(argc):
            off, = struct.unpack_from(">I", data, base + 4 + 4 * i)
            start = off - 0x1000 + ARGBUF
            arg = data[start:data.index(b"\0", start)].decode()
            lines.append(f"argv[{i}]    : {arg}")
    return "\n".join(lines)


def main() -> None:
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    m = sub.add_parser("make")
    m.add_argument("titleid")
    m.add_argument("output")
    m.add_argument("args", nargs="*")
    m.add_argument("--titletype", type=int, default=8)
    m.add_argument("--apptype", type=lambda s: int(s, 0), default=0x80)
    m.add_argument("--launchcode", type=int, default=0)
    i = sub.add_parser("info")
    i.add_argument("file")
    a = p.parse_args()
    if a.cmd == "make":
        data = build(int(a.titleid, 16), a.args, a.titletype, a.apptype, a.launchcode)
        with open(a.output, "wb") as f:
            f.write(data)
        print(describe(data))
    else:
        with open(a.file, "rb") as f:
            print(describe(f.read()))


if __name__ == "__main__":
    sys.exit(main())
