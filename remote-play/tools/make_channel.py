#!/usr/bin/env python3
"""Pack wii-sync into a WAD: a hidden title that WC24 title booting can start.

    python3 tools/make_channel.py nand.bin keys.bin channel.dol \\
        --server http://192.168.1.15:8091 --out wii-remote-play.wad

Title 00010008-57525053 ("WRPS"). Titles of type 00010008 do not show up in
the Wii Menu, so there is no banner that could break it. Certificates, ticket
and TMD layout come from your own NAND dump (the Homebrew Channel's); the
result is fakesigned, so installing it needs a WAD manager with signature
checks disabled. Make a fresh BootMii NAND backup before installing anything.
"""
import argparse
import hashlib
import os
import struct
import sys
from pathlib import Path

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

sys.path.insert(0, str(Path(__file__).resolve().parent))
from nand_extract import Nand      # noqa: E402
from wiiload import MARKER, bake   # noqa: E402

TITLE_ID = 0x0001000857525053
HBC = "00010001/4c554c5a"
IOS = 58
COMMON_KEY_OFFSET = 0x114          # OTP copy inside BootMii's keys.bin


def aes_cbc(key: bytes, iv: bytes, data: bytes) -> bytes:
    enc = Cipher(algorithms.AES(key), modes.CBC(iv)).encryptor()
    return enc.update(data) + enc.finalize()


def pad(data: bytes, size: int) -> bytes:
    return data + bytes(-len(data) % size)


def fakesign(blob: bytearray, filler: int) -> bytes:
    """Zero signature, then vary an unused field until the SHA-1 starts with 00."""
    blob[4:0x104] = bytes(0x100)
    for n in range(0x10000):
        struct.pack_into(">H", blob, filler, n)
        if hashlib.sha1(blob[0x140:]).digest()[0] == 0:
            return bytes(blob)
    raise RuntimeError("could not fakesign")


def build_wad(certs: bytes, ticket: bytes, tmd: bytes, dol: bytes, common_key: bytes) -> bytes:
    title_key = os.urandom(16)
    tid = struct.pack(">Q", TITLE_ID)

    tik = bytearray(ticket[:0x2A4])
    tik[0x1BF:0x1CF] = aes_cbc(common_key, tid + bytes(8), title_key)
    tik[0x1D8:0x1DC] = bytes(4)                 # any console
    tik[0x1DC:0x1E4] = tid
    tik[0x1F1] = 0                              # normal common key

    meta = bytearray(tmd[:0x1E4]) + bytearray(36)
    struct.pack_into(">QQ", meta, 0x184, 0x100000000 + IOS, TITLE_ID)
    struct.pack_into(">H", meta, 0x19C, 3)      # region free
    struct.pack_into(">I", meta, 0x1D8, 3)      # keep AHBPROT, like the HBC
    struct.pack_into(">HHH", meta, 0x1DC, 1, 1, 0)   # version, contents, boot index
    struct.pack_into(">IHHQ", meta, 0x1E4, 0, 0, 1, len(dol))
    meta[0x1F4:0x208] = hashlib.sha1(dol).digest()

    tik_b = fakesign(tik, 0x1F2)
    tmd_b = fakesign(meta, 0x1E2)
    data = aes_cbc(title_key, bytes(16), pad(dol, 16))
    header = struct.pack(">IHHIIIIII", 0x20, 0x4973, 0, len(certs), 0,
                         len(tik_b), len(tmd_b), len(data), 0)
    return b"".join(pad(x, 64) for x in (header, certs, tik_b, tmd_b, data))


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("nand")
    ap.add_argument("keys")
    ap.add_argument("dol", type=Path)
    ap.add_argument("--server", required=True, help="sync server, written into the dol")
    ap.add_argument("--out", type=Path, required=True)
    a = ap.parse_args()

    nand = Nand(a.nand, a.keys)
    read = lambda p: nand.read_file(nand.lookup(p))
    raw = a.dol.read_bytes()
    if raw.count(MARKER) != 1 or not a.server.startswith("http://"):
        sys.exit("need an http:// server and a wii-sync dol")
    dol = bake(raw, [a.server])
    common = Path(a.keys).read_bytes()[COMMON_KEY_OFFSET:COMMON_KEY_OFFSET + 16]
    wad = build_wad(read("/sys/cert.sys"), read(f"/ticket/{HBC}.tik"),
                    read(f"/title/{HBC}/content/title.tmd"), dol, common)
    a.out.write_bytes(wad)
    print(f"{a.out}: {len(wad)} bytes, title {TITLE_ID:016x}, IOS{IOS}")


if __name__ == "__main__":
    main()
