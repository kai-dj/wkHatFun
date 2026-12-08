#!/usr/bin/env python3
"""Hat generator: one hat image (any resolution) → sprite sheet with N rotation steps at
pixel size. Rotation happens at high resolution, downscaling afterwards (cleaner pixels
than rotating pixel art).

Usage: hatgen.py <hat.png> <output dir> [--width 16] [--frames 32] [--colors 8] [--outline]
                 [--flip] [--anchor x,y | --anchor-rel fx,fy] [--name NAME]
  anchor: point that sits on the worm's hat line, in source pixels (default: bottom centre);
          --anchor-rel is relative to the cropped source (y > 1 = below the hat, e.g. a halo)
  --flip: mirror vertically (raw Worms Reloaded hat textures are stored upside down;
          tools/setup.py --reloaded already flips them, so no --flip for those)
Output: <name>_sheet.png (frames side by side, square cells, anchor = cell centre),
        hat.ini ([Hat] kept if present, [Build] new), <name>_preview.png (enlarged)

TODO: flexible palette handling / posterisation for user hats; input like maps
(PNG, black and/or alpha as transparency, reduce automatically with a warning).
"""
import argparse
import math
from pathlib import Path
from PIL import Image, ImageFilter

OUTLINE_COLOUR = (34, 30, 22, 255)   # dark outline like the W:A worms


def crop_alpha(im):
    return im.crop(im.getchannel("A").point(lambda a: 255 if a > 16 else 0).getbbox())


def pixelize(im, width, colors, outline):
    height = max(1, round(im.height * width / im.width))
    small = im.resize((width, height), Image.LANCZOS)
    alpha = small.getchannel("A").point(lambda v: 255 if v >= 110 else 0)
    rgb = small.convert("RGB").quantize(colors, method=Image.MEDIANCUT, dither=Image.NONE).convert("RGB")
    out = rgb.convert("RGBA")
    out.putalpha(alpha)
    if outline:
        pad = Image.new("RGBA", (width + 2, height + 2), (0, 0, 0, 0))
        pad.alpha_composite(out, (1, 1))
        grown = pad.getchannel("A").filter(ImageFilter.MaxFilter(3))
        ring = Image.new("RGBA", pad.size, OUTLINE_COLOUR)
        ring.putalpha(grown)
        ring.alpha_composite(pad)
        out = ring
    return out


def write_hat_ini(out, name, cell, frames, tool):
    """hat.ini of a hat folder (format 1, see README "The hat folder"): [Hat] = what the DLL reads,
    [Build] = how the sprite was made (read by hat2spr.py, ignored by the DLL). An existing [Hat]
    section (author, offsets …) is kept, only [Build] is written anew."""
    build = (f"[Build]\n; how the sprite was made – not read by the DLL\nCell={cell}\nFrames={frames}\n"
             f"PivotX={cell // 2}\nPivotY={cell // 2}\nMirror=1\n"
             f"; pivot = cell centre; frame i = rotation by i*360/Frames degrees counter-clockwise ({tool})\n")
    f = Path(out) / "hat.ini"
    hat = f"[Hat]\nFormat=1\nName={name}\nOffsetX=0\nOffsetY=0\n"
    if f.exists():
        old = f.read_text()
        hat = old.split("[Build]")[0].rstrip() + "\n"
    f.write_text(hat + "\n" + build)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("hat")
    ap.add_argument("out")
    ap.add_argument("--width", type=int, default=16, help="hat width in game pixels")
    ap.add_argument("--frames", type=int, default=32, help="number of rotation steps")
    ap.add_argument("--colors", type=int, default=8)
    ap.add_argument("--outline", action="store_true", help="1 px dark outline")
    ap.add_argument("--flip", action="store_true", help="mirror vertically (Reloaded textures)")
    ap.add_argument("--anchor", default=None, help="x,y in source pixels")
    ap.add_argument("--anchor-rel", default=None, help="fx,fy relative to the cropped source")
    ap.add_argument("--name", default=None)
    a = ap.parse_args()

    src = crop_alpha(Image.open(a.hat).convert("RGBA"))
    if a.flip:
        src = src.transpose(Image.FLIP_TOP_BOTTOM)
    up = 8                                   # upscale factor for a clean rotation
    big = src.resize((src.width * up, src.height * up), Image.LANCZOS)
    if a.anchor_rel:
        fx, fy = map(float, a.anchor_rel.split(","))
        ax, ay = fx * src.width, fy * src.height
    elif a.anchor:
        ax, ay = map(float, a.anchor.split(","))
    else:
        ax, ay = src.width / 2, src.height - 1
    scale = a.width / src.width
    reach = max(math.hypot(ax - x, ay - y) for x in (0, src.width) for y in (0, src.height))
    cell = int(math.ceil(2 * reach * scale)) + 4   # large enough for any rotation around the anchor

    frames = []
    for i in range(a.frames):
        angle = 360 * i / a.frames
        # rotate around the anchor: move the anchor to the canvas centre, then rotate
        pad = max(big.size) * 2
        canvas = Image.new("RGBA", (pad, pad), (0, 0, 0, 0))
        canvas.alpha_composite(big, (int(pad / 2 - ax * up), int(pad / 2 - ay * up)))
        rotated = canvas.rotate(angle, resample=Image.BICUBIC)
        px = pixelize(rotated, round(pad * scale / up), a.colors, a.outline)
        c = Image.new("RGBA", (cell, cell), (0, 0, 0, 0))   # fixed cell, anchor = cell centre
        c.alpha_composite(px, (cell // 2 - px.width // 2, cell // 2 - px.height // 2))
        frames.append(c)

    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    name = a.name or Path(a.hat).stem
    sheet = Image.new("RGBA", (cell * a.frames, cell), (0, 0, 0, 0))
    for i, f in enumerate(frames):
        sheet.alpha_composite(f, (i * cell, 0))
    sheet.save(out / f"{name}_sheet.png")
    write_hat_ini(out, name, cell, a.frames, "tools/hatgen.py")
    preview = Image.new("RGBA", sheet.size, (40, 44, 52, 255))
    preview.alpha_composite(sheet)
    preview.resize((sheet.width * 6, sheet.height * 6), Image.NEAREST).save(out / f"{name}_preview.png")
    print(f"{name}: cell {cell}px, {a.frames} frames → {out}")


if __name__ == "__main__":
    main()
