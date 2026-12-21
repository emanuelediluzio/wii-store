"""Build the GX IA4 font atlas. Run from wii/ with freetype-py and Nunito[wght].ttf."""
from pathlib import Path
import sys
import freetype

face = freetype.Face(sys.argv[1])
face.set_var_design_coords([760])
face.set_pixel_sizes(0, 24)
pixels = bytearray([15]) * (512 * 512)
widths = bytearray(256)
# Cell zero is solid white for drawing shapes with the same texture.
for y in range(32):
    for x in range(32):
        pixels[y * 512 + x] = 255
for code in range(32, 256):
    face.load_char(chr(code), freetype.FT_LOAD_RENDER)
    glyph = face.glyph
    bits = glyph.bitmap
    widths[code] = glyph.advance.x >> 6
    data = bits.buffer
    for y in range(bits.rows):
        for x in range(bits.width):
            px = 3 + glyph.bitmap_left + x
            py = 24 - glyph.bitmap_top + y
            if 0 <= px < 32 and 0 <= py < 32:
                offset = (code // 16 * 32 + py) * 512 + code % 16 * 32 + px
                pixels[offset] = (data[y * bits.pitch + x] & 240) | 15
tiled = bytes(pixels[(y + j) * 512 + x + i]
              for y in range(0, 512, 4) for x in range(0, 512, 8)
              for j in range(4) for i in range(8))
Path('assets/nunito.ia4').write_bytes(tiled + widths)
