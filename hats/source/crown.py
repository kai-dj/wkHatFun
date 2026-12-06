#!/usr/bin/env python3
"""Draws the king's crown source image (crown.png, 160×160 RGBA, upright).

Gold band with five points, each tipped with a small ball, and red/blue jewels on the band. Metal
in cel style: one base gold, a light gold for the lit (left) parts and a dark gold for the shaded
right part – three flat colours read as "shiny" at pixel size.

Usage: crown.py [out.png]   →   then: hatgen.py crown.png ../crown --outline --width 17
"""
import sys
from pathlib import Path
from PIL import Image, ImageDraw

GOLD, GOLD_LIGHT, GOLD_DARK = (242, 185, 6), (252, 217, 0), (188, 144, 0)   # palette colours
RUBY, SAPPHIRE, WHITE = (246, 1, 0), (0, 1, 220), (252, 254, 252)
N = 160


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_suffix(".png")
    im = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    # points: zig-zag from the band up to five tips
    xs = [20, 50, 80, 110, 140]
    tips = []
    for i, x in enumerate(xs):
        tips += [(x, 40 if i % 2 == 0 else 54)]
        if i < len(xs) - 1:
            tips += [(x + 15, 92)]
    d.polygon([(20, 130), (20, 40)] + tips + [(140, 130)], fill=GOLD)
    d.polygon([(110, 54), (125, 92), (140, 40), (140, 130), (110, 130)], fill=GOLD_DARK)   # shaded side
    for i, (x, y) in enumerate(t for t in tips if t[1] < 90):
        d.ellipse((x - 8, y - 14, x + 8, y + 2), fill=GOLD_LIGHT if x < 110 else GOLD)
    # band with jewels
    d.rectangle((20, 96, 140, 130), fill=GOLD_LIGHT)
    d.rectangle((110, 96, 140, 130), fill=GOLD)
    d.ellipse((70, 102, 90, 124), fill=RUBY)
    d.ellipse((36, 104, 52, 122), fill=SAPPHIRE)
    d.ellipse((108, 104, 124, 122), fill=SAPPHIRE)
    d.ellipse((74, 105, 80, 111), fill=WHITE)                          # glint on the ruby
    im.save(out)
    print(out)


if __name__ == "__main__":
    main()
