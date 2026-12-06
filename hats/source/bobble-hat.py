#!/usr/bin/env python3
"""Draws the bobble hat source image (bobble-hat.png, 160×160 RGBA, upright).

Drawn large with plain shapes on purpose: tools/hatgen.py rotates at this resolution and only then
shrinks to game size, so every rotation frame gets the same clean pixel look. Colours are taken
from the game's sprite palette (hats/palette-sprites-3.8.1.txt), so nothing has to be remapped
later. Shading is just a lighter and a darker shade of the base colour (cel style, like W:A's
sprites), and the outline is added by hatgen.py --outline.

Colour variants: red (default) and green – the shapes stay the same, only the three shades of
the body change. That's all a recolour needs when the drawing is built from named colours.

Usage: bobble-hat.py [red|green] [out.png]   →   then: hatgen.py bobble-hat.png ../bobble-hat --outline --width 18
"""
import sys
from pathlib import Path
from PIL import Image, ImageDraw

VARIANTS = {   # base, light, dark – all palette colours
    "red": ((240, 48, 24), (236, 81, 54), (170, 0, 0)),
    "green": ((80, 152, 28), (106, 185, 68), (64, 96, 14)),
}
WHITE, WHITE_SHADE = (252, 254, 252), (182, 184, 178)
N = 160


def main():
    variant = sys.argv[1] if len(sys.argv) > 1 else "red"
    RED, RED_LIGHT, RED_DARK = VARIANTS[variant]
    default = Path(__file__).with_suffix(".png") if variant == "red" else Path(__file__).with_name(f"bobble-hat-{variant}.png")
    out = Path(sys.argv[2]) if len(sys.argv) > 2 else default
    im = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    # body: a dome sitting on the cuff
    d.chord((22, 40, 138, 170), 180, 360, fill=RED)
    d.chord((30, 48, 98, 150), 200, 290, fill=RED_LIGHT)            # highlight, upper left
    d.chord((22, 40, 138, 170), 300, 360, fill=RED_DARK)            # shadow, right side
    d.rectangle((22, 96, 138, 105), fill=WHITE)                    # white stripe
    # cuff: folded rim with ribs
    d.rounded_rectangle((16, 104, 144, 136), radius=8, fill=RED_DARK)
    for x in range(24, 140, 12):
        d.rectangle((x, 108, x + 5, 132), fill=RED)
    # pompom
    d.ellipse((58, 6, 102, 50), fill=WHITE)
    d.ellipse((76, 22, 100, 48), fill=WHITE_SHADE)
    d.ellipse((62, 10, 86, 34), fill=WHITE)
    im.save(out)
    print(out)


if __name__ == "__main__":
    main()
