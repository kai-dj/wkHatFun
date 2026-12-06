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

The other tools look for game/Gfx.dir by default, so after this you rarely need to pass paths.

Usage: setup.py [W:A folder] [--editor]
"""
import hashlib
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


def md5(path):
    h = hashlib.md5()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):   # read in 1 MB pieces
            h.update(block)
    return h.hexdigest()


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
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
