#!/usr/bin/env python3
"""Draws the black top hat source image (black-top-hat.png, 160×160 RGBA, upright).

Black on black only reads at 20 px if the shapes are separated by *value*: the crown's left edge
and the brim's upper edge get a dark-grey highlight, and a mid-grey band splits crown and brim.
Same approach as bobble-hat.py: big plain shapes in palette colours, hatgen.py does the rest.

Usage: black-top-hat.py [out.png]   →   then: hatgen.py black-top-hat.png ../black-top-hat --outline --width 20
"""
import sys
from pathlib import Path
from PIL import Image, ImageDraw

BLACK, DARK, MID, LIGHT = (4, 5, 10), (24, 19, 22), (44, 39, 42), (92, 97, 100)   # palette greys
N = 160


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_suffix(".png")
    im = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    # brim: wide flat ellipse, lit upper edge
    d.ellipse((14, 116, 146, 146), fill=BLACK)
    d.arc((14, 116, 146, 146), 190, 350, fill=MID, width=4)
    # crown: slightly wider at the top, like a real top hat
    d.polygon([(40, 22), (120, 22), (114, 128), (46, 128)], fill=BLACK)
    d.polygon([(48, 26), (62, 26), (62, 104), (54, 104)], fill=DARK)    # soft gloss
    d.polygon([(52, 30), (57, 30), (57, 100), (55, 100)], fill=MID)     # hard gloss line
    d.ellipse((40, 12, 120, 32), fill=DARK)                             # top surface
    # band just above the brim
    d.polygon([(45, 106), (115, 106), (114, 124), (46, 124)], fill=LIGHT)
    d.polygon([(45, 106), (115, 106), (115, 110), (45, 110)], fill=MID)
    im.save(out)
    print(out)


if __name__ == "__main__":
    main()
