"""Build the Wii Menu media resources. No console keys or game assets required."""
import argparse
import hashlib
import math
import os
from pathlib import Path
from struct import pack
import subprocess as sp
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent


def align(n):
    return (n + 31) & ~31


def archive(root):
    # Wii U8 archive, directory nodes hold parent and subtree end indices.
    nodes, files, names = [], [], bytearray()

    def visit(path, parent):
        idx = len(nodes)
        name = len(names)
        names.extend((path.name if idx else "").encode() + b"\0")
        nodes.append(None)
        if path.is_dir():
            for child in sorted(path.iterdir()):
                visit(child, idx)
            nodes[idx] = (name | 0x01000000, parent, len(nodes))
        else:
            files.append((idx, name, path.read_bytes()))

    visit(root, 0)
    length = 12 * len(nodes) + len(names)
    start = align(32 + length)
    data = bytearray()
    for idx, name, content in files:
        nodes[idx] = (name, start + len(data), len(content))
        data += content + bytes(align(len(content)) - len(content))
    header = pack(">IIII16x", 0x55AA382D, 32, length, start)
    index = b"".join(pack(">III", *n) for n in nodes) + names
    return (header + index).ljust(start, b"\0") + data


def wrap(data):
    return pack(">4sI8x", b"IMD5", len(data)) + hashlib.md5(data).digest() + data


def texture(text, path):
    svg = path.with_suffix(".svg")
    svg.write_text(text)
    sp.run(["rsvg-convert", str(svg), "-o", str(path)], check=True)


def build(tmp, hbc, python2, out):
    out.mkdir(exist_ok=True, parents=True)
    env = dict(os.environ, PYTHONPATH=os.pathsep.join(str(hbc / "pywii" / d) for d in ("Common", "Alameda")))
    for tool in ("png2tpl", "mkbns"):
        flags = sp.check_output(["pkg-config", "--cflags", "--libs", "libpng"], text=True).split()
        sp.run(["cc", str(hbc / "channel/banner/tools" / (tool + ".c")), "-o", str(tmp / tool), *flags, "-lm"], check=True)
    meta = tmp / "data/meta"
    meta.mkdir(parents=True)
    sizes = []
    for kind, width, height, font, baseline in (("icon", 172, 96, 17, 83), ("banner", 640, 360, 37, 264)):
        base = tmp / kind
        for d in ("anim", "blyt", "timg"):
            (base / "arc" / d).mkdir(parents=True)
        for name, color in (("blue", "#006bc8"), ("cyan", "#00bcec"), ("sky", None)):
            if color:
                svg = f'<svg xmlns="http://www.w3.org/2000/svg" width="80" height="80"><rect width="80" height="80" rx="26" fill="{color}"/></svg>'
            else:
                svg = f"""<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}">
                <defs><linearGradient id="sky" x2="0" y2="1"><stop stop-color="#f2fbff"/><stop offset="1" stop-color="#92dcff"/></linearGradient></defs>
                <rect width="100%" height="100%" fill="url(#sky)"/>
                <g transform="scale({width/640} {height/360})" fill="white" opacity=".36">
                <path d="M0 245 Q140 190 320 249 T640 226 V360 H0Z"/>
                <path d="M0 277 Q140 327 320 266 T640 290 V360 H0Z"/></g>
                <text x="50%" y="{baseline}" text-anchor="middle" fill="#143458" font-family="sans-serif" font-weight="bold" font-size="{font}">Wii Store</text></svg>"""
            png = tmp / (name + ".png")
            texture(svg, png)
            sp.run([tmp/"png2tpl", png, base/"arc/timg"/(name+".tpl"), "0", "0"], check=True)
        sp.run([python2, HERE/"layout.py", kind], env=env, cwd=base, check=True)
        data = archive(base)
        sizes.append(len(data))
        (meta/(kind+".bin")).write_bytes(wrap(data))
    # Three soft bell notes, 32 kHz stereo for the Wii channel preview.
    samples = bytearray()
    for i in range(56000):
        t = i / 32000
        v = sum(math.sin(2*math.pi*f*(t-delay))*math.exp(-5*(t-delay))*min(1,(t-delay)*100)
                for f, delay in [(523.25,0), (659.25,.14), (880,.29)] if t >= delay)
        samples += pack("<h", round(v*7400)) * 2
    (tmp/"sound.raw").write_bytes(samples)
    sp.run([tmp/"mkbns", tmp/"sound.raw", tmp/"sound.bns"], check=True)
    sound = (tmp/"sound.bns").read_bytes()
    (meta/"sound.bin").write_bytes(wrap(sound))
    header = bytes(64) + pack(">4sIIIIII", b"IMET", 0x600, 3, *sizes, len(sound), 1)
    header += "Wii Store".encode("utf-16be").ljust(84, b"\0") * 10
    header = header.ljust(1536,b"\0")
    imet = header[:-16] + hashlib.md5(header).digest()
    (out/"opening.bnr").write_bytes(bytes(64) + imet + archive(tmp/"data"))
    for f in meta.iterdir():
        (out/f.name).write_bytes(f.read_bytes())


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("hbc", type=Path)
    parser.add_argument("python2", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as work:
        build(Path(work), args.hbc.resolve(), args.python2.resolve(), args.output)
