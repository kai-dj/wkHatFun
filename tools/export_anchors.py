#!/usr/bin/env python3
"""Anchor table for the DLL: brow lines per sprite frame → plain text file.

Same resolution as the editor:
  line:              sprite-frame exception → family frame → automatic (family representative)
  view / visibility: sprite-frame exception → whole sprite → family → default (side, front)
Family frame k of a member = frame k, or n−1−k when the member plays the family backwards.
Saved families carry their member list (familyMembers), so they keep working for exactly those
sprites even if a later detection regroups the families.

Sources:
  editor/data.js   automatic lines and families (tools/export_editor.py)
  anchors.json     editor file, format "wkhatfun-anchors" version 4 (optional)

Format anchors.txt:
  <sprite.spr> <frames> <cell width> <cell height> <anim flags>
                                       (sprite header: 1 = loops, else clamps at the end; 2 = ping-pong)
  <mx> <my> <angle> <visible> <view>   (per frame; mx/my = brow-line centre in cell pixels,
                                        angle in degrees counter-clockwise,
                                        visible 0=hidden 1=front 2=behind, view 0=side 1=front 2=back)

Usage: export_anchors.py [--gfx Gfx.dir] <editor/data.js> [anchors.json] <output.txt>
  --gfx: game archive for the anim flags (default: $WA_GFX, else game/Gfx.dir from tools/setup.py)
"""
import json
import math
import os
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))   # also with python -I
from wadir import read_dir  # noqa: E402

# default game archive: $WA_GFX, else game/Gfx.dir (copied there by tools/setup.py),
# else the dev setup (~/worms/installationen/steam), else Steam on Linux
GFX = next((p for p in (Path(os.environ["WA_GFX"]) if os.environ.get("WA_GFX") else None,
                        Path(__file__).resolve().parent.parent / "game/Gfx.dir",
                        Path(__file__).resolve().parents[3] / "installationen/steam/DATA/Gfx/Gfx.dir",
                        Path.home() / ".local/share/Steam/steamapps/common/Worms Armageddon/DATA/Gfx/Gfx.dir")
            if p and p.exists()), None)


def anim_flags(spr):
    """u16 in the sprite header right before width/height (layout: waspr.py)"""
    p = 0x0c + 3 * struct.unpack_from("<H", spr, 0x0a)[0]
    if spr[9] & 0x40:
        p = ((p + 2 + 3) & ~3) + 12 * struct.unpack_from("<H", spr, p)[0] + 4
    else:
        p += 4
    return struct.unpack_from("<H", spr, p)[0]

VISIBILITY = {"hidden": 0, "front": 1, "behind": 2}
VIEW = {"side": 0, "front": 1, "back": 2}


def main():
    args = sys.argv[1:]
    gfx = GFX
    if args[:1] == ["--gfx"]:
        gfx, args = Path(args[1]), args[2:]
    if gfx is None:
        sys.exit("Gfx.dir not found – pass --gfx <WA>/DATA/Gfx/Gfx.dir or set WA_GFX")
    game = read_dir(gfx)
    data = json.loads(Path(args[0]).read_text().split("=", 1)[1].rstrip().rstrip(";"))
    fams, frames, sprite_props, saved_members = {}, {}, {}, {}
    if len(args) == 3 and Path(args[1]).exists():
        ed = json.loads(Path(args[1]).read_text())
        if ed.get("format") != "wkhatfun-anchors" or ed.get("version") != 4:
            sys.exit(f"{args[1]}: not a wkhatfun-anchors v4 file")
        fams, frames, sprite_props = ed.get("families", {}), ed.get("frames", {}), ed.get("sprites", {})
        saved_members = ed.get("familyMembers", {})
    # sprite → (family id, direction): saved membership wins over the current grouping
    member_of = {}
    for f in data["families"]:
        for m, d in f["members"]:
            member_of[m] = (f["id"], d)
    for fid, members in saved_members.items():
        for m, d in members:
            member_of[m] = (fid, d)
    out = Path(args[-1])
    lines, n_fam, n_frame = [], 0, 0
    for name, s in sorted(data["sprites"].items()):
        n = s["n"]
        fid, d = member_of[name]
        fam = fams.get(fid, {})
        lines.append(f"{name}.spr {n} {s['w']} {s['h']} {anim_flags(game[name + '.spr'])}")
        for i in range(n):
            k = i if d > 0 else n - 1 - i
            fx = frames.get(name, {}).get(str(i)) or {}
            fl = fam.get("lines", {}).get(str(k))
            sp = sprite_props.get(name, {})
            if fx.get("line"):
                line, n_frame = fx["line"], n_frame + 1
            elif fl:
                line, n_fam = fl["line"], n_fam + 1
            else:
                cur = data["families"][s["fam"][0]]
                line = cur["auto"][i if s["fam"][1] > 0 else n - 1 - i]
            vis = fx.get("visibility") or sp.get("visibility") or fam.get("visibility") or "front"
            view = fx.get("view") or sp.get("view") or fam.get("view") or "side"
            lx, ly, rx, ry = line
            mx, my = (lx + rx) / 2 + 0.5, (ly + ry) / 2 + 0.5
            angle = math.degrees(math.atan2(-(ry - ly), rx - lx))
            lines.append(f"{mx:.1f} {my:.1f} {angle:.1f} {VISIBILITY[vis]} {VIEW[view]}")
    out.write_text("\n".join(lines) + "\n")
    total = sum(s["n"] for s in data["sprites"].values())
    print(f"{len(data['sprites'])} sprites, {total} frames → {out} "
          f"(from family frames: {n_fam}, sprite-frame exceptions: {n_frame})")


if __name__ == "__main__":
    main()
