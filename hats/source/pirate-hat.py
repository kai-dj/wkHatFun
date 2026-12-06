#!/usr/bin/env python3
"""Draws the pirate captain's hat source image (pirate-hat.png, 160×160 RGBA, upright).

A wide black hat with a raised front, gold trim and a white skull & crossbones – the classic toy
pirate captain look. The shape is one polygon; the gold trim is the same outline drawn again as a
thick line, so trim and hat can never get out of step. At game size (≈ 24 px) the skull shrinks
to a few white pixels: details are only worth drawing if they survive that.

Usage: pirate-hat.py [out.png]   →   then: hatgen.py pirate-hat.png ../pirate-hat --outline --width 24
"""
import sys
from pathlib import Path
from PIL import Image, ImageDraw

BLACK, DARK = (24, 19, 22), (44, 39, 42)          # palette colours
GOLD, GOLD_DARK = (242, 185, 6), (188, 144, 0)
WHITE = (252, 254, 252)
N = 160


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_suffix(".png")
    im = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    # hat body: wide brim curling up at both ends, high point in the middle
    top = [(4, 58), (28, 80), (54, 46), (80, 22), (106, 46), (132, 80), (156, 58)]
    body = top + [(148, 128), (12, 128)]
    d.polygon(body, fill=BLACK)
    d.polygon([(60, 52), (80, 32), (88, 40), (70, 70)], fill=DARK)      # soft highlight on the crown
    d.line(top, fill=GOLD, width=9, joint="curve")                       # gold trim along the top edge
    d.line([(12, 126), (148, 126)], fill=GOLD_DARK, width=6)             # band at the bottom
    # skull & crossbones
    d.line([(52, 108), (108, 78)], fill=WHITE, width=11)
    d.line([(52, 78), (108, 108)], fill=WHITE, width=11)
    d.ellipse((62, 50, 98, 86), fill=WHITE)
    d.rectangle((69, 80, 91, 94), fill=WHITE)                            # jaw
    d.ellipse((68, 60, 78, 70), fill=BLACK)                              # eyes
    d.ellipse((82, 60, 92, 70), fill=BLACK)
    im.save(out)
    print(out)


if __name__ == "__main__":
    main()
