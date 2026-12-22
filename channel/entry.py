"""Add the Wii channel's physical entry page to an ordinary libogc DOL."""
from struct import pack, unpack_from, pack_into


def channel_dol(image):
    entry = unpack_from(">I", image, 0xe0)[0]
    base = 0x80003400
    if entry != 0x80003f00 or unpack_from(">I",image,4)[0]:
        raise ValueError("Unexpected libogc entry or second code section")
    for addr, size in zip(unpack_from(">18I",image,0x48),unpack_from(">18I",image,0x90)):
        if size and addr < entry and addr + size > base:
            raise ValueError("Channel boot region occupied")

    # libogc crt0 initializes its own memory mappings. Enter it in real mode.
    stub = pack(">I28x", 0x48000000 | (entry-base))
    out = bytearray(image)
    pack_into(">I",out,4,len(image))
    pack_into(">I",out,0x4c,base)
    pack_into(">I",out,0x94,len(stub))
    pack_into(">I",out,0xe0,base)
    return bytes(out)+stub
