"""Bundle our media and DOL as an unsigned development channel for Dolphin."""
import argparse
import secrets, hashlib
from pathlib import Path
from libWiiPy.title import Title
from libWiiPy.title.crypto import encrypt_title_key, encrypt_content

parser = argparse.ArgumentParser()
parser.add_argument("banner", type=Path)
parser.add_argument("dol", type=Path)
parser.add_argument("output", type=Path)
args = parser.parse_args()
media = args.banner.read_bytes()
from entry import channel_dol
app = channel_dol(args.dol.read_bytes())
if media[128:132] != b"IMET" or media[1600:1604] != b"U\xaa8-" or len(app) < 256:
    raise ValueError("Invalid channel media or executable")
tid = bytes.fromhex("00010001") + b"WSTQ"
title = Title()
# Standard Wii title structures. Leave both signature fields empty.
ticket = bytearray(0x2a4)
ticket[:4] = (0x10001).to_bytes(4)
ticket[0x1dc:0x1e4] = tid
title.ticket.load(bytes(ticket))
title.ticket.title_key_enc = encrypt_title_key(secrets.token_bytes(16), 0, tid)
title.ticket.ticket_id = secrets.token_bytes(8)
title.ticket.content_access_permissions = bytes([3]) + bytes(63)
manifest = bytearray(0x1e4)
manifest[:4] = (0x10001).to_bytes(4)
manifest[0x184:0x18c] = bytes.fromhex("000000010000003a")  # IOS58
manifest[0x18c:0x194] = tid
manifest[0x194:0x198] = (1).to_bytes(4)
title.tmd.load(bytes(manifest))
title.tmd.group_id = 0x5753
title.tmd.region = 3
title.tmd.boot_index = 1
title.tmd.title_version = 1
title.ticket.title_version = 1
for idx, payload in enumerate((media, app)):
    encrypted = encrypt_content(payload, title.ticket.get_title_key(), idx)
    title.add_enc_content(encrypted, idx, idx, 1, len(payload), hashlib.sha1(payload).hexdigest().encode())
title.tmd.num_contents = 2
title.wad.set_tmd_data(title.tmd.dump())
title.wad.set_ticket_data(title.ticket.dump())
data, size = title.content.dump()
title.wad.set_content_data(data, size)
args.output.write_bytes(title.wad.dump())
