#!/usr/bin/env python3
"""Hat sheet (PNG from hatgen.py: N square cells side by side, anchor = cell centre) → W:A sprite.

- transparency: alpha < 128 (and, like maps, pure black (0,0,0) when the sheet has no alpha);
- palette: the sheet's colours (≤ 96 like the game's own sprites; more → quantised with a warning);
- every frame is stored cropped to its bounding box (like Team17's sprites); cell = sprite size.
Writes <hat dir>/<name>.spr next to hat.ini and checks the result by decoding it again.

Game palette: W:A has only ~110 slots for *all* in-game sprites (105 used after loading, 5 free –
those stay reserved for the game). So hats are mapped to the logged sprite palette
(hats/palette-sprites-3.8.1.txt) here, offline – what you see in the preview is what the game shows.
Colour distance: CIELAB ΔE76 (keeps hues; weighted RGB turned the olive helmet mauve).

Shared hat colours: hats/palette-hat-extra.txt lists the colours hats may bring into the game's free
slots – one list for *all* hats, so that they share the slots. It always counts as part of the palette.
--extra N: total budget of that list; if it holds fewer than N colours, the hat's own colours that
reduce its visible error most (greedy, ΔE × pixels) are added to it. In game the DLL lets hats take
at most HatColourSlots free slots altogether (wkHatFun.ini) – keep N = HatColourSlots (1–2).

Usage: hat2spr.py [--palette FILE | --no-palette] [--extra N] <hat dir> [<hat dir> …]
"""
import configparser
import sys
from pathlib import Path
from PIL import Image

sys.path.insert(0, str(Path(__file__).parent))
from waspr import read_spr, frame_pixels, write_spr   # noqa: E402

MAX_COLOURS = 96
DEFAULT_PALETTE = Path(__file__).parent.parent / "hats" / "palette-sprites-3.8.1.txt"
SHARED_EXTRA = Path(__file__).parent.parent / "hats" / "palette-hat-extra.txt"


def load_palette(path):
    return [tuple(map(int, l.split()[1:4])) for l in open(path) if l.strip() and not l.startswith(";")]


def _lab(c):
    """sRGB → CIELAB (D65)."""
    def lin(v):
        v /= 255
        return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4
    r, g, b = (lin(v) for v in c)
    x = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047
    y = 0.2126 * r + 0.7152 * g + 0.0722 * b
    z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883
    f = lambda t: t ** (1 / 3) if t > 0.008856 else 7.787 * t + 16 / 116   # noqa: E731
    fx, fy, fz = f(x), f(y), f(z)
    return 116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz)


_lab_cache = {}


def nearest(c, pal):
    """Nearest palette colour by CIELAB distance (ΔE76) – keeps hues (olive stays olive)."""
    if id(pal) not in _lab_cache:
        _lab_cache[id(pal)] = [(_lab(q), q) for q in pal]
    L, a, b = _lab(c)
    return min(_lab_cache[id(pal)], key=lambda e: (e[0][0] - L) ** 2 + (e[0][1] - a) ** 2 + (e[0][2] - b) ** 2)[1]


def _de(a, b):
    return sum((x - y) ** 2 for x, y in zip(_lab(a), _lab(b))) ** 0.5


VISIBLE = 10.0   # ΔE76 below this isn't worth a palette slot


def pick_extra(colours_count, pal, n):
    """Greedy: add the hat colour that lowers the summed ΔE (weighted by pixels) of the visibly
    wrong colours most, n times."""
    err = {c: min(_de(c, q) for q in pal) for c in colours_count}
    extra = []
    for _ in range(n):
        best, gain = None, 0.0
        for e in colours_count:
            if e in extra:
                continue
            g = sum(k * max(0.0, err[c] - _de(c, e)) for c, k in colours_count.items() if err[c] > VISIBLE)
            if g > gain:
                best, gain = e, g
        if best is None or gain < 1:
            break
        extra.append(best)
        err = {c: min(err[c], _de(c, best)) for c in err}
    return extra


def convert(hat_dir, game_pal=None, extra=0):
    d = Path(hat_dir)
    ini = configparser.ConfigParser()
    ini.read(d / "hat.ini" if (d / "hat.ini").exists() else next(d.glob("*.ini")))   # *.ini: up to 0.3.0
    h = ini["Build"] if ini.has_section("Build") else ini["Hat"]
    name, cell, n = d.name, int(h["Cell"]), int(h["Frames"])
    sheet = Image.open(d / f"{name}_sheet.png")
    has_alpha = sheet.mode in ("RGBA", "LA") or "transparency" in sheet.info
    im = sheet.convert("RGBA")
    if im.width < cell * n:
        raise ValueError(f"{name}: sheet {im.width} px wide, expected {cell * n}")
    opaque = lambda c: c[3] >= 128 if has_alpha else c[:3] != (0, 0, 0)   # noqa: E731
    colours = sorted({c[:3] for c in im.getdata() if opaque(c)})
    if len(colours) > MAX_COLOURS:
        print(f"warning: {name} has {len(colours)} colours → quantised to {MAX_COLOURS}")
        rgb = im.convert("RGB").quantize(MAX_COLOURS, dither=Image.Dither.NONE).convert("RGB")
        mask = im.getchannel("A")
        im = rgb.convert("RGBA")
        im.putalpha(mask)
        colours = sorted({c[:3] for c in im.getdata() if opaque(c)})
    if game_pal:
        shared = load_palette(SHARED_EXTRA) if SHARED_EXTRA.exists() else []
        game_pal = list(game_pal) + shared
        if extra > len(shared):
            from collections import Counter
            cnt = Counter(c[:3] for c in im.getdata() if opaque(c))
            add = pick_extra(cnt, game_pal, extra - len(shared))
            if add:
                print(f"{name}: new shared hat colours (free palette slots): {add}")
                with open(SHARED_EXTRA, "a") as f:
                    if not shared:
                        f.write("; colours hats may bring into the free slots of the game's sprite palette –\n"
                                "; shared by all hats (tools/hat2spr.py --extra N); keep ≤ HatColourSlots\n")
                    f.writelines(f"x {r} {g} {b}  {name}\n" for r, g, b in add)
                game_pal += add
    if game_pal:
        mapping = {c: nearest(c, game_pal) for c in colours}
        px_all = [mapping.get(c[:3], c[:3]) + (c[3],) for c in im.getdata()]
        im = Image.new("RGBA", im.size)
        im.putdata(px_all)
        colours = sorted(set(mapping.values()))
        preview = im.resize((im.width * 4, im.height * 4), Image.NEAREST)
        preview.save(d / f"{name}_ingame.png")
    index = {c: i + 1 for i, c in enumerate(colours)}
    frames = []
    for f in range(n):
        cellim = im.crop((f * cell, 0, (f + 1) * cell, cell))
        px = [index[c[:3]] if opaque(c) else 0 for c in cellim.getdata()]
        xs = [k % cell for k, v in enumerate(px) if v]
        ys = [k // cell for k, v in enumerate(px) if v]
        if not xs:
            frames.append((0, 0, 1, 1, b"\0"))
            continue
        x1, x2, y1, y2 = min(xs), max(xs) + 1, min(ys), max(ys) + 1
        crop = bytes(px[y * cell + x] for y in range(y1, y2) for x in range(x1, x2))
        frames.append((x1, y1, x2, y2, crop))
    data = write_spr(colours, cell, cell, frames, compressed=False)   # flat: game remaps the palette
    out = d / f"{name}.spr"
    out.write_bytes(data)
    # verify
    s = read_spr(data)
    for f, (x1, y1, x2, y2, crop) in enumerate(frames):
        fx1, fy1, fw, fh, px = frame_pixels(s, f)
        assert (fx1, fy1, fx1 + fw, fy1 + fh) == (x1, y1, x2, y2) and bytes(px) == crop, (name, f)
    print(f"{out}: {n} frames {cell}×{cell}, {len(colours)} colours, {len(data)} bytes – verified")


if __name__ == "__main__":
    args = sys.argv[1:]
    pal = DEFAULT_PALETTE
    if args and args[0] == "--no-palette":
        pal, args = None, args[1:]
    elif args and args[0] == "--palette":
        pal, args = Path(args[1]), args[2:]
    extra = 0
    if args and args[0] == "--extra":
        extra, args = int(args[1]), args[2:]
    game_pal = load_palette(pal) if pal else None
    for a in args:
        convert(a, game_pal, extra)
