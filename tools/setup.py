#!/usr/bin/env python3
"""Repository setup: copies the game files the tools need from *your* W:A installation into game/.

Why this exists
---------------
The repository contains no Team17 files: we may share our own code and data, not the game's
graphics. Decompilation and modding projects solve this the same way: everyone who works on
the project owns the game anyway, so a setup step copies the needed files from the local
installation into a folder that git ignores (see .gitignore: game/, editor/sheets/, editor/hats/).
Nothing from game/ is ever committed.

What it does
------------
1. Finds the W:A folder: the path you pass, else $WA_DIR, else a few usual install locations.
2. Copies DATA/Gfx/Gfx.dir (the archive with all sprites, ~4 MB) to game/Gfx.dir and checks its
   MD5 against the known 3.0 – 3.8.1 version, so you notice a different game version early.
3. Optionally (--editor) runs tools/export_editor.py: worm sprite sheets + automatic hat-line
   suggestions for the editor. That step takes ~15 minutes (it tracks the head through every frame).
4. Optionally (--reloaded [folder]) extracts the 144 hat textures of *Worms Reloaded* – if you own it
   and have it installed – to game/reloaded-hats/ (hat_000.png … hat_143.png, upright, 64×64 RGBA)
   plus an overview with numbers (_all_hats.png). Turn one into a W:A hat with tools/hatgen.py
   (see README → Make your own hat). These are Team17's graphics: for your own use only – don't
   commit or share them, and don't share hats made from them.

The other tools look for game/Gfx.dir by default, so after this you rarely need to pass paths.

Usage: setup.py [W:A folder] [--editor] [--reloaded [Worms Reloaded folder]]
"""
import hashlib
import re
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent      # repository root (this file is in tools/)
GAME = ROOT / "game"                                # git-ignored copy of the game files

# Gfx.dir is byte-identical in W:A 3.0 … 3.8.1 (checked against 8 installations); 1.0 differs.
KNOWN_GFX_MD5 = {"d380125d1f2d90d9c6d02090bad1e1d5": "W:A 3.0 – 3.8.1"}

# Usual install locations. Wine/Proton users can pass the folder inside the prefix instead.
CANDIDATES = [
    Path.home() / ".local/share/Steam/steamapps/common/Worms Armageddon",
    Path.home() / ".steam/steam/steamapps/common/Worms Armageddon",
    Path("C:/Program Files (x86)/Steam/steamapps/common/Worms Armageddon"),
    Path("C:/Program Files/Steam/steamapps/common/Worms Armageddon"),
    Path("C:/GOG Games/Worms Armageddon"),
    Path("C:/Team17/Worms Armageddon"),                 # CD installation default
]


def find_game(arg):
    """First folder that contains DATA/Gfx/Gfx.dir: argument → $WA_DIR → usual locations."""
    tries = ([Path(arg)] if arg else []) + ([Path(os.environ["WA_DIR"])] if os.environ.get("WA_DIR") else [])
    for d in tries + CANDIDATES:
        if (d / "DATA/Gfx/Gfx.dir").is_file():
            return d
    sys.exit("W:A folder not found – pass it as argument, e.g.  tools/setup.py \"/path/to/Worms Armageddon\"")


RELOADED_CANDIDATES = [
    Path.home() / ".local/share/Steam/steamapps/common/Worms Reloaded",
    Path.home() / ".steam/steam/steamapps/common/Worms Reloaded",
    Path("C:/Program Files (x86)/Steam/steamapps/common/Worms Reloaded"),
    Path("C:/Program Files/Steam/steamapps/common/Worms Reloaded"),
]


def extract_reloaded(arg):
    """Worms Reloaded keeps its hats in Bundles/WormAddons.bdl, a XOM container ("MOIK"). Each texture
    is a "CTNR" chunk: CTNR, 3 zero bytes, a packed id, then a header that starts with width 64, height
    64, 7 mipmap levels … – and 61 bytes after that header start the RGBA pixels, stored upside down
    (64×64×4 bytes, the smaller mipmaps follow). The 144 hat textures are the only ones with exactly
    this header; numbered in file order (= the numbers used in this project's notes, e.g. #30)."""
    from PIL import Image, ImageDraw
    tries = ([Path(arg)] if arg else []) + ([Path(os.environ["RELOADED_DIR"])] if os.environ.get("RELOADED_DIR") else [])
    bdl = next((d / "Bundles/WormAddons.bdl" for d in tries + RELOADED_CANDIDATES
                if (d / "Bundles/WormAddons.bdl").is_file()), None)
    if not bdl:
        sys.exit("Worms Reloaded not found – pass its folder: tools/setup.py --reloaded \"/path/to/Worms Reloaded\"")
    data = bdl.read_bytes()
    head = b"\x40\x00\x40\x00\x07\x00\x02\x00\x07\x00\x01\x00"   # 64, 64, 7 levels, …
    starts = []
    for m in re.finditer(re.escape(b"CTNR\x00\x00\x00"), data):
        i = m.end()
        while data[i] & 0x80:          # skip the packed id (7 bits per byte, high bit = "more")
            i += 1
        i += 1
        if data[i:i + len(head)] == head:
            starts.append(i + len(head) + 61)
    if len(starts) != 144:
        print(f"  WARNING: expected 144 hat textures, found {len(starts)} – different Reloaded version?")
    out = GAME / "reloaded-hats"
    out.mkdir(parents=True, exist_ok=True)
    sheet = Image.new("RGBA", (16 * 72, -(-len(starts) // 16) * 84), (90, 140, 200, 255))
    draw = ImageDraw.Draw(sheet)
    for n, s in enumerate(starts):
        im = Image.frombytes("RGBA", (64, 64), data[s:s + 64 * 64 * 4]).transpose(Image.FLIP_TOP_BOTTOM)
        im.save(out / f"hat_{n:03d}.png")
        x, y = n % 16 * 72, n // 16 * 84
        sheet.alpha_composite(im, (x + 4, y + 16))
        draw.text((x + 4, y + 2), f"#{n}", fill=(255, 255, 255, 255))
    sheet.save(out / "_all_hats.png")
    print(f"extracted {len(starts)} Worms Reloaded hats → {out.relative_to(ROOT)}/ (overview: _all_hats.png)")
    print("  for your own use only – don't commit or share them (Team17's graphics)")


def md5(path):
    h = hashlib.md5()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):   # read in 1 MB pieces
            h.update(block)
    return h.hexdigest()


def main():
    argv = sys.argv[1:]
    if "--reloaded" in argv:                     # --reloaded [folder]: optional folder right after it
        k = argv.index("--reloaded")
        rel = argv[k + 1] if k + 1 < len(argv) and not argv[k + 1].startswith("--") else None
        del argv[k:k + (2 if rel else 1)]
        GAME.mkdir(exist_ok=True)
        extract_reloaded(rel)
        if not argv:                             # only --reloaded given: done
            return
    args = [a for a in argv if not a.startswith("--")]
    game_dir = find_game(args[0] if args else None)
    src = game_dir / "DATA/Gfx/Gfx.dir"
    GAME.mkdir(exist_ok=True)
    dst = GAME / "Gfx.dir"
    shutil.copy2(src, dst)
    version = KNOWN_GFX_MD5.get(md5(dst))
    print(f"copied {src} → {dst.relative_to(ROOT)}")
    print(f"  version: {version}" if version else
          "  WARNING: unknown Gfx.dir – the hat lines were made for W:A 3.8.1 and may not fit")

    if "--editor" in sys.argv:
        print("exporting editor sheets (takes ~15 min) …")
        subprocess.run([sys.executable, str(ROOT / "tools/export_editor.py"), str(dst),
                        str(ROOT / "editor"), str(ROOT / "hats"), str(ROOT / "anchors.json")], check=True)
    else:
        print("editor sheets: run again with --editor when you want to use the hat-line editor")


if __name__ == "__main__":
    main()
