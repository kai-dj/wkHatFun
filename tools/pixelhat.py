#!/usr/bin/env python3
"""Pixel-art accessory → hat sheet, pixel-exact (no smoothing): for things drawn directly at game
resolution (e.g. pixel sunglasses), where hatgen.py's high-res rotation would blur.

The art is given in *sprite-cell coordinates* of a reference frame together with that frame's hat
line, so it sits exactly where it was drawn; frame i = rotation by i·360/n ccw about the line centre
(nearest neighbour on an 8× upscale, sampled at the block centres) – frame 0 is the art 1:1.

Writes <out>/<name>_sheet.png + <name>.ini like hatgen.py (then tools/hat2spr.py).

Usage: pixelhat.py <art.png (cell-sized, RGBA)> <lx,ly,rx,ry hat line> <out dir> [--name N] [--frames 32]
"""
import argparse
import math
from pathlib import Path

from PIL import Image

UP = 8


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("art")
    ap.add_argument("line")
    ap.add_argument("out")
    ap.add_argument("--name", default=None)
    ap.add_argument("--frames", type=int, default=32)
    a = ap.parse_args()
    art = Image.open(a.art).convert("RGBA")
    lx, ly, rx, ry = map(float, a.line.split(","))
    # anchor in continuous coordinates – the same rule the editor/DLL use (line index + 0.5)
    ax, ay = (lx + rx) / 2 + 0.5, (ly + ry) / 2 + 0.5
    bbox = art.getbbox()
    reach = max(math.hypot(ax - x, ay - y) for x in (bbox[0], bbox[2]) for y in (bbox[1], bbox[3]))
    cell = 2 * int(math.ceil(reach)) + 4
    x0, y0 = round(ax - cell / 2), round(ay - cell / 2)     # where the game puts the cell
    base = Image.new("RGBA", (cell, cell))
    base.alpha_composite(art.crop((x0, y0, x0 + cell, y0 + cell)) if x0 >= 0 and y0 >= 0
                         else art.crop((max(0, x0), max(0, y0), x0 + cell, y0 + cell)),
                         (max(0, -x0), max(0, -y0)))
    big = base.resize((cell * UP, cell * UP), Image.NEAREST)
    cx, cy = (ax - x0) * UP, (ay - y0) * UP                  # anchor in the upscaled cell
    frames = []
    for i in range(a.frames):
        r = big.rotate(360 * i / a.frames, resample=Image.NEAREST, center=(cx, cy))
        small = Image.new("RGBA", (cell, cell))
        px, sp = r.load(), small.load()
        for y in range(cell):
            for x in range(cell):
                sp[x, y] = px[x * UP + UP // 2, y * UP + UP // 2]
        frames.append(small)
    name = a.name or Path(a.art).stem
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    sheet = Image.new("RGBA", (cell * a.frames, cell))
    for i, f in enumerate(frames):
        sheet.alpha_composite(f, (i * cell, 0))
    sheet.save(out / f"{name}_sheet.png")
    (out / f"{name}.ini").write_text(
        f"[Hat]\nName={name}\nCell={cell}\nFrames={a.frames}\nAnchorX={cell // 2}\nAnchorY={cell // 2}\n"
        f"Mirror=1\n; frame i = rotation by i*360/Frames degrees counter-clockwise (tools/pixelhat.py)\n")
    print(f"{name}: cell {cell}px, {a.frames} frames → {out}")


if __name__ == "__main__":
    main()
