#!/usr/bin/env python3
"""Draws the tin foil hat source image (tinfoil-hat.png, 160×160 RGBA, upright).

A pointed cone of crumpled aluminium foil – idea from FoxHound in the TUS thread. Foil is drawn as
facets: the cone is cut into small triangles, and each gets one of the palette greys depending on
which way it "faces" (a fixed pseudo-random tilt per facet, lit from the upper left). A few white
glints on top make it read as metal at game size. The rim is folded over, so it's a lighter band.

Usage: tinfoil-hat.py [out.png]   →   then: hatgen.py tinfoil-hat.png ../tinfoil-hat --outline --width 18
"""
import random
import sys
from pathlib import Path
from PIL import Image, ImageDraw

# palette greys, dark → light (hats/palette-sprites-3.8.1.txt)
GREYS = [(92, 97, 100), (116, 124, 124), (156, 157, 156), (182, 184, 178), (238, 234, 240)]
WHITE = (252, 254, 252)
N = 160


def lerp(a, b, t):
    return (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t)


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_suffix(".png")
    rnd = random.Random(23)                      # fixed seed: the same crumples every time
    im = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    tip, left, right = (84, 8), (24, 126), (136, 126)
    # facets: rows from the tip down, each row split into triangles between two lines of points
    rows = 7
    prev = [tip]
    for r in range(1, rows + 1):
        t = r / rows
        a, b = lerp(tip, left, t), lerp(tip, right, t)
        n = r + 1
        cur = [lerp(a, b, k / (n - 1)) for k in range(n)]
        cur = [(x + rnd.uniform(-3, 3), y + rnd.uniform(-3, 3)) if 0 < k < n - 1 else (x, y)
               for k, (x, y) in enumerate(cur)]  # crumple the inner points a little
        for k in range(len(cur) - 1):
            tris = [(cur[k], cur[k + 1], prev[min(k, len(prev) - 1)])]
            if k < len(prev) - 1:
                tris.append((prev[k], prev[k + 1], cur[k + 1]))
            for tri in tris:
                cx = sum(p[0] for p in tri) / 3
                light = 1 - (cx - left[0]) / (right[0] - left[0])        # brighter on the left
                shade = min(len(GREYS) - 1, max(0, int(light * 3.2 + rnd.uniform(-1.2, 1.6))))
                d.polygon(tri, fill=GREYS[shade])
        prev = cur
    # folded rim
    d.polygon([(18, 118), (142, 118), (146, 136), (14, 136)], fill=GREYS[3])
    for x in range(22, 140, 14):
        d.polygon([(x, 120), (x + 7, 120), (x + 5, 134), (x - 2, 134)], fill=GREYS[2])
    # glints
    for x, y in [(62, 52), (74, 80), (48, 98)]:
        d.ellipse((x - 4, y - 4, x + 4, y + 4), fill=WHITE)
    im.save(out)
    print(out)


if __name__ == "__main__":
    main()
