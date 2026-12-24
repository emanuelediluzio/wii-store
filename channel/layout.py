"""Generate native Wii layout and animation tracks using Alameda (Python 2)."""
import sys, types
# Only packing layout and animation data. Alameda imports pywii for its debug hex dump.
sys.modules["pywii"] = types.ModuleType("pywii")
from Alameda import Brlyt, Brlan, Picture, Pane

kind = sys.argv[1]
icon = kind == "icon"
layout = Brlyt(None, None, None)
layout.Width, layout.Height = (170, 96) if icon else (810, 456)
layout.RootPane = Pane("RootPane")
layout.RootPane.Width, layout.RootPane.Height = layout.Width, layout.Height
for i, name in enumerate(("sky", "blue", "cyan")):
    layout.Textures.add(Brlyt.BrlytTexture(name + ".tpl"))
    mat = Brlyt.BrlytMaterial(name)
    mat.Textures.append((i, 0, 0))
    mat.TextureCoords.append([0, 0, 0, 1, 1])
    mat.SthB.append(0x01041e00)
    layout.Materials.add(mat)


def panel(name, material, x, y, w, h):
    pic = Picture(name)
    pic.Material = material
    pic.X, pic.Y, pic.Width, pic.Height = x, y, w, h
    layout.RootPane.Add(pic)


panel("sky", 0, 0, 0, layout.Width, layout.Height)
unit = 0.45 if icon else 1.65
# Half the tile pitch. The Wii Menu draws these tiles narrower than their pane
# (about 0.8) while keeping the spacing, so columns go closer than rows to look
# as tight as the logo, measured on the rendered menu.
half_x, half_y = 21.5, 27
heights = []
for i in range(4):
    x = (-half_x if i % 2 == 0 else half_x) * unit
    y = (11 if icon else 58) + (half_y if i < 2 else -half_y) * unit
    heights.append(y)
    panel("tile%d" % i, 2 if i == 1 else 1, x, y, 48 * unit, 48 * unit)

open("arc/blyt/%s.brlyt" % kind, "wb").write(layout.Pack())


def animate(name, intro):
    anim = Brlan()
    frames = 60 if intro else 180
    for i, y in enumerate(heights):
        track = Brlan.BrlanAnimSet("tile%d" % i)
        anim.Anim.add(track)
        xy = Brlan.BrlanAnimClass(Brlan.A_COORD)
        track.add(xy)
        motion = Brlan.BrlanAnim(Brlan.C_Y)
        xy.add(motion)
        if intro:
            start = 2 + 6 * i
            points = [(0,y-18), (start,y-18), (start+18,y+6), (start+34,y), (60,y)]
        else:
            start = 12 + i * 18
            points = [(0,y), (start,y), (start+17,y+6*unit), (start+38,y), (180,y)]
        motion.Triplets.extend((frame, value, 0) for frame, value in points)
    open("arc/anim/%s.brlan" % name, "wb").write(anim.Pack(frames))


if icon:
    animate("icon", False)
else:
    animate("banner_Start", True)
    animate("banner_Loop", False)
