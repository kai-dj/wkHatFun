#!/usr/bin/env python3
"""Animation families: worm sprites whose *worm body* moves identically frame by frame (only the
weapon / prop differs) → one hat line per frame index serves every member.

Same worm drawing = identical pixel colours wherever the worm body is visible in both; a prop
(weapon, cow, granny …) may cover parts of it. Two sprites with the same frame count and the same
slope (flat / u / d) belong together when (almost) every frame agrees (see frame_overlap).
A member may also run the family's frames in reverse (e.g. "put away" = "draw" backwards).

Usage: families.py <Gfx.dir> <out.json>
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from wadir import read_dir                 # noqa: E402
from waspr import read_spr, frame_pixels   # noqa: E402
import brows                               # noqa: E402

NOT_WORMS = ("wcrate", "wexhaust", "wjetflm", "wormhit", "woman")
# never grouped: single-frame sprites that are really successive frames of one animation, each with
# its own head position (aik, 2026-11-26: wjetfly1/2/3 = jetpack flight)
SEPARATE = {"wjetfly1", "wjetfly2", "wjetfly3",
            "wsellnk", "wsellnkd", "wsellnku"}   # aik 2026-12-03: phase-shifted against wselbak
FRAME_MIN = 0.90     # per-frame agreement needed in most frames …
FRAME_FLOOR = 0.85   # … and in every frame
SPRITE_MIN = 0.90    # share of frames that must reach FRAME_MIN


def body_masks(s):
    """Per frame: {cell position: RGB} of all opaque pixels."""
    pal = s["pal"]
    out = []
    for i in range(len(s["frames"])):
        x1, y1, fw, fh, px = frame_pixels(s, i)
        out.append({(x1 + k % fw, y1 + k // fw): pal[v] for k, v in enumerate(px) if v} if fw > 0 else {})
    return out


def is_body(rgb):
    return brows.is_skin(rgb) or rgb in brows.EYE_COLOURS


def frame_overlap(a, b):
    """Same worm drawing under different props? Over all pixels showing worm body (skin / eye) in
    at least one frame: identical colour = agreement; body vs. transparent = disagreement; body vs.
    another colour = covered by a prop → ignored."""
    same = diff = 0
    for pos in set(a) | set(b):
        ca, cb = a.get(pos), b.get(pos)
        if not ((ca and is_body(ca)) or (cb and is_body(cb))):
            continue
        if ca == cb:
            same += 1
        elif ca is None or cb is None:
            diff += 1
    return same / (same + diff) if same + diff else (1.0 if not a and not b else 0.0)


def slope(name, names):
    """'u' / 'd' for the slope variants (base name without the suffix exists), else ''."""
    return name[-1] if name[-1] in "ud" and name[:-1] in names else ""


def similar(ma, mb):
    """→ +1 (same order), -1 (reversed) or 0."""
    for direction, mb2 in ((1, mb), (-1, mb[::-1])):
        scores = [frame_overlap(a, b) for a, b in zip(ma, mb2)]
        if min(scores) >= FRAME_FLOOR and sum(v >= FRAME_MIN for v in scores) >= SPRITE_MIN * len(ma):
            return direction
    return 0


def build(files):
    """Gfx.dir contents → families [{"members": [[name, direction], ...]}], largest first.
    Frame k of the family = frame k of a member with direction +1, frame n−1−k with −1."""
    masks, sizes = {}, {}
    for name, data in sorted(files.items()):
        if not (name.startswith("w") and name.endswith(".spr")) or name.startswith(NOT_WORMS):
            continue
        s = read_spr(data)
        if s["frames"]:
            masks[name[:-4]] = body_masks(s)
            sizes[name[:-4]] = (s["w"], s["h"])
    families = []      # greedy: a sprite joins the first family whose first member it resembles
    for n in sorted(masks, key=lambda n: (-len(masks[n]), n)):
        for fam in families if n not in SEPARATE else []:
            rep = fam["members"][0][0]
            if rep in SEPARATE:
                continue
            if len(masks[rep]) == len(masks[n]) and sizes[rep] == sizes[n] \
                    and slope(rep, masks) == slope(n, masks):
                d = similar(masks[rep], masks[n])
                if d:
                    fam["members"].append([n, d])
                    break
        else:
            families.append({"members": [[n, 1]]})
    families.sort(key=lambda f: (-len(f["members"]) * len(masks[f["members"][0][0]]), f["members"][0][0]))
    return families


def main():
    families = build(read_dir(sys.argv[1]))
    Path(sys.argv[2]).write_text(json.dumps(families, indent=0))
    print(f"{len(families)} families ({sum(len(f['members']) > 1 for f in families)} with >1 member)")


if __name__ == "__main__":
    main()
