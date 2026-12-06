#!/usr/bin/env python3
"""Draws the wizard hat source image (wizard-hat.png, 160×160 RGBA, upright).

Tall blue cone with a tip bent to the back, a wide brim and yellow stars and a moon. The bent tip
makes the hat asymmetric – worms face left, so the tip points right (backwards) and the hat is
mirrored together with the worm when it turns around.

Usage: wizard-hat.py [out.png]   →   then: hatgen.py wizard-hat.png ../wizard-hat --outline --width 20
"""
import math
import sys
from pathlib import Path
from PIL import Image, ImageDraw

BLUE, BLUE_LIGHT, BLUE_DARK = (42, 53, 158), (70, 93, 186), (54, 55, 106)   # palette colours
STAR = (252, 217, 0)
N = 160


def star(d, cx, cy, r, fill):
    """Five-pointed star: alternate outer and inner radius every 36°."""
    pts = [(cx + (r if k % 2 == 0 else r * 0.45) * math.sin(k * math.pi / 5),
            cy - (r if k % 2 == 0 else r * 0.45) * math.cos(k * math.pi / 5)) for k in range(10)]
    d.polygon(pts, fill=fill)


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_suffix(".png")
    im = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    # cone with the tip bent to the right (= back of the worm)
    cone = [(42, 128), (70, 40), (88, 14), (118, 22), (96, 40), (118, 128)]
    d.polygon(cone, fill=BLUE)
    d.polygon([(48, 124), (72, 44), (80, 40), (62, 124)], fill=BLUE_LIGHT)   # lit left side
    d.polygon([(104, 124), (98, 60), (118, 128)], fill=BLUE_DARK)           # shaded right side
    # brim
    d.ellipse((10, 116, 150, 142), fill=BLUE_DARK)
    d.ellipse((18, 116, 142, 134), fill=BLUE)
    # stars and moon
    star(d, 80, 90, 18, STAR)
    star(d, 102, 114, 11, STAR)
    d.ellipse((60, 46, 86, 72), fill=STAR)
    d.ellipse((69, 43, 92, 66), fill=BLUE)                                 # cut out → crescent
    im.save(out)
    print(out)


if __name__ == "__main__":
    main()
