"""Bundle the channel banner and a DOL as a fakesigned Wii channel WAD (title 00010001-WSTQ).

For real consoles pass the small forwarder (channel/forwarder): it starts
apps/wii-store/boot.dol from SD or USB, so Wii Store updates never need a new WAD.
The certificate chain holds Nintendo's public signing certificates; get it once with
`python channel/package.py --fetch-certs certs.bin` (libWiiPy downloads it from the NUS).
"""
import argparse
import hashlib
import secrets
from pathlib import Path

from libWiiPy.title import Title
from libWiiPy.title.crypto import encrypt_title_key, encrypt_content

CERTS_SHA1 = "ace0f15d2a851c383fe4657afc3840d6ffe30ad0"

parser = argparse.ArgumentParser()
parser.add_argument("banner", type=Path, nargs="?")
parser.add_argument("dol", type=Path, nargs="?")
parser.add_argument("output", type=Path, nargs="?")
parser.add_argument("--certs", type=Path, help="certificate chain (see --fetch-certs)")
parser.add_argument("--fetch-certs", type=Path, metavar="FILE", help="download the public cert chain and exit")
parser.add_argument("--version", type=int, default=2, help="title version shown to WAD managers")
args = parser.parse_args()

if args.fetch_certs:
    from libWiiPy.title.nus import download_cert_chain
    chain = download_cert_chain()
    if hashlib.sha1(chain).hexdigest() != CERTS_SHA1:
        raise SystemExit("Unexpected certificate chain")
    args.fetch_certs.write_bytes(chain)
    raise SystemExit(0)

if not (args.banner and args.dol and args.output and args.certs):
    parser.error("banner, dol, output and --certs are required")
certs = args.certs.read_bytes()
if hashlib.sha1(certs).hexdigest() != CERTS_SHA1:
    raise SystemExit("Unexpected certificate chain")

media = args.banner.read_bytes()
from entry import channel_dol
app = channel_dol(args.dol.read_bytes())
if media[128:132] != b"IMET" or media[1600:1604] != b"U\xaa8-" or len(app) < 256:
    raise ValueError("Invalid channel media or executable")

tid = bytes.fromhex("00010001") + b"WSTQ"
title = Title()
# Standard Wii title structures, fakesigned below (zero signature, body hash starting 00).
ticket = bytearray(0x2a4)
ticket[:4] = (0x10001).to_bytes(4)
ticket[0x1dc:0x1e4] = tid
ticket[0x1e4:0x1e6] = b"\xff\xff"  # ticket view access mask: 0xFFFF in retail and Homebrew Channel tickets
title.ticket.load(bytes(ticket))
title.ticket.signature_issuer = "Root-CA00000001-XS00000003"
title.ticket.title_key_enc = encrypt_title_key(hashlib.sha1(b"Wii Store channel title key").digest()[:16], 0, tid)  # fixed: reinstalls keep the same key
title.ticket.ticket_id = secrets.token_bytes(8)
title.ticket.unknown1 = b"\xff\xff"
title.ticket.content_access_permissions = b"\xff" * 64  # like retail tickets; real ES checks this, Dolphin does not
manifest = bytearray(0x1e4)
manifest[:4] = (0x10001).to_bytes(4)
manifest[0x184:0x18c] = bytes.fromhex("000000010000003a")  # IOS58, on every Wii Menu 4.3
manifest[0x18c:0x194] = tid
manifest[0x194:0x198] = (1).to_bytes(4)  # title type: ordinary Wii title
manifest[0x1d8:0x1dc] = (3).to_bytes(4)  # access rights: AHB and DVD, like the Homebrew Channel
title.tmd.load(bytes(manifest))
title.tmd.signature_issuer = "Root-CA00000001-CP00000004"
title.tmd.group_id = 0x5753
title.tmd.region = 3  # region free
title.tmd.boot_index = 1
title.tmd.title_version = args.version
title.ticket.title_version = args.version
for idx, payload in enumerate((media, app)):
    encrypted = encrypt_content(payload, title.ticket.get_title_key(), idx)
    title.add_enc_content(encrypted, idx, idx, 1, len(payload), hashlib.sha1(payload).hexdigest().encode())
title.tmd.num_contents = 2
title.fakesign()
title.wad.set_cert_data(certs)
title.wad.set_tmd_data(title.tmd.dump())
title.wad.set_ticket_data(title.ticket.dump())
data, size = title.content.dump()
title.wad.set_content_data(data, size)
args.output.write_bytes(title.wad.dump())
print("fakesigned:", title.get_is_fakesigned())
