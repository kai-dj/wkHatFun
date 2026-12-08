#!/usr/bin/env python3
"""Exports all worm sprites plus automatic hat-line suggestions for the anchor editor.

Output in <editor dir>/:
  sheets/<name>.png   frames side by side in W×H cells (RGBA, transparent)
  hats/<name>.png     hat sheets (from <hats dir>/*/<name>_sheet.png + <name>.ini)
  data.js             window.WKHAT_DATA = {sprites: {...}, hats: [...], families: [...]}
                      sprites[name] = {w, h, n, auto, rotation, conf: [1 = automatic line probably right,
                                       0 = needs a look], note, fam: [family index, direction ±1]}
                      families[k] = {id (first member), n, members: [[name, ±1]], rep, auto, conf, note}
Hat line = [lx, ly, rx, ry] in frame coordinates; L = face side (worm sprites face left).

                      families[k].motion  = per step k → k+1: [dx, dy, dt°, score] (head tracking, motion.py)
                      families[k].siblings = {family id: per frame j: [source frame k, dx, dy, dt°, score]}
                                             (slope variants X / Xd / Xu: head of X frame k → this frame j)
Tracking centres: the lines of [anchors.json] where aik has set them, otherwise the automatic lines.

Usage: export_editor.py <Gfx.dir> <editor dir> <hats dir> [anchors.json]
"""
import configparser
import json
import math
import shutil
import sys
from pathlib import Path
from PIL import Image

sys.path.insert(0, str(Path(__file__).parent))
from wadir import read_dir           # noqa: E402
from waspr import read_spr, frame_pixels   # noqa: E402
import brows                               # noqa: E402
import families as fam_mod                 # noqa: E402
import motion                              # noqa: E402

EYE_COLOURS = {(252, 254, 252), (214, 210, 232), (230, 231, 236)}   # white + bluish shading
NOT_WORMS = ("wcrate", "wexhaust", "wjetflm", "wormhit", "woman")          # start with "w" but aren't worms
# known rigid rotation sequences: name → direction (−1 = clockwise per frame)
ROTATION = {"wbatrope": -1, "wbackflp": -1}
ROTATION_PREFIX = ("wfly", "wroll")
# animations where the game already puts something on the worm's head (checked by eye, see NOTES.org)
HEADWEAR = [("wsv", "headwear: crown (team colour)"), ("waxe", "headwear: viking helmet"),
            ("wbow", "headwear: Robin Hood hat"), ("wbsb", "headwear: baseball cap"),
            ("wicelnk", "headwear: bobble hat"), ("wkami", "headwear: headband"),
            ("wbaz3", "headwear? goggles/visor"), ("wbz3", "headwear? goggles/visor"),
            ("wminif", "headwear? goggles/visor"),
            ("wicebak", "frozen in ice block"), ("wicelk", "frozen in ice block"),
            ("wicestnd", "frozen in ice block"), ("wiceblnk", "frozen in ice block"),
            ("wiceglnt", "frozen in ice block"), ("wicelook", "frozen in ice block")]


def sprite_note(name):
    return next((note for prefix, note in HEADWEAR if name.startswith(prefix)), None)


def wears_something(s, i, min_pixels=12):
    """Something sits on the head in this frame: opaque pixels connected to the head more than
    3 rows above the first skin pixel of their column (columns above the eyes)."""
    x1, y1, fw, fh, px = frame_pixels(s, i)
    if fw <= 0 or not any(px):
        return False
    pal = s["pal"]
    cols = brows.eye_columns(px, fw, fh, pal)
    if not cols:
        return False
    skin = {k for k, c in enumerate(pal) if k and brows.is_skin(c)}
    count = 0
    for x in range(max(0, cols[0] - 3), min(fw - 1, cols[1] + 3) + 1):
        y = next((yy for yy in range(fh) if px[yy * fw + x] in skin), None)
        if y is None:
            continue
        k = 0
        while y - 1 >= 0 and px[(y - 1) * fw + x]:
            y -= 1
            k += 1
        count += max(0, k - 3)
    return count >= min_pixels


def is_aim(name, n):
    """Aiming animations (32 aim steps): the head tilts with the aim → automatic tilt 0 is unreliable."""
    return n == 32 and not name.startswith(ROTATION_PREFIX)


def confident(s, name, i):
    """Automatic line probably right (→ yellow in the editor), otherwise needs a look (red)."""
    return name not in ROTATION and not name.startswith(ROTATION_PREFIX) \
        and not is_aim(name, len(s["frames"])) and brows.confidence(s, i, BROW_OFFSET)
BROW_OFFSET = 4   # brow line = top of head (skin) + 4 px – calibrated on aik's ground truth
#                   (groundtruth/, tools/eval_brows.py: mean error 0.6 px on upright frames)


def top_anchor(px, fw, fh):
    """Top of the head: topmost opaque row; x = centre of the opaque pixels in the top 4 rows."""
    rows = [px[y * fw:(y + 1) * fw] for y in range(fh)]
    top = next(y for y, r in enumerate(rows) if any(r))
    xs = [x for y in range(top, min(top + 4, fh)) for x, v in enumerate(rows[y]) if v]
    return (min(xs) + max(xs)) / 2, top


def head_width(px, fw, fh, ax, ay, depth=0):
    """Width of the head in row ay + depth (contiguous run around ax)."""
    y = min(fh - 1, int(round(ay)) + depth)
    row = px[y * fw:(y + 1) * fw]
    x = int(round(ax))
    if not (0 <= x < fw) or not row[x]:
        xs = [i for i, v in enumerate(row) if v]
        return (max(xs) - min(xs) + 1) if xs else 10
    left = x
    while left > 0 and row[left - 1]:
        left -= 1
    right = x
    while right < fw - 1 and row[right + 1]:
        right += 1
    return right - left + 1


def eye_centre(s, i):
    """Centroid of the eye pixels (found by colour – every sprite has its own palette)."""
    x1, y1, fw, fh, px = frame_pixels(s, i)
    eye = {k for k, c in enumerate(s["pal"]) if c in EYE_COLOURS}
    pts = [(x1 + k % fw, y1 + k // fw) for k, v in enumerate(px) if v in eye]
    return (sum(p[0] for p in pts) / len(pts), sum(p[1] for p in pts) / len(pts)) if pts else None


def suggest(s, name):
    """Brow line per frame. Upright sprites: top of head (skin-based) + BROW_OFFSET, tilt 0 (head
    tilts in upright poses are < half a hat rotation step). Rotation sequences: the frame-0 line,
    rotated around the eye centroid by the frame angle."""
    n = len(s["frames"])
    out = []
    x1, y1, fw, fh, px = frame_pixels(s, 0)
    a0x, a0y = brows.head_top(px, fw, fh, s["pal"])
    width0 = head_width(px, fw, fh, a0x, a0y + BROW_OFFSET)
    a0x, a0y = a0x + x1, a0y + y1 + BROW_OFFSET
    e0 = eye_centre(s, 0)
    for i in range(n):
        x1, y1, fw, fh, px = frame_pixels(s, i)
        if name in ROTATION and e0:
            t = math.radians(ROTATION[name] * 360 * i / n)
            ei = eye_centre(s, i) or e0
            dx, dy = a0x - e0[0], a0y - e0[1]
            mx = ei[0] + dx * math.cos(t) + dy * math.sin(t)
            my = ei[1] - dx * math.sin(t) + dy * math.cos(t)
            width = width0
        else:
            ax, ay = brows.head_top(px, fw, fh, s["pal"])
            width = head_width(px, fw, fh, ax, ay + BROW_OFFSET)
            mx, my, t = ax + x1, ay + y1 + BROW_OFFSET, 0.0
        vx, vy = math.cos(t), -math.sin(t)           # along the line (t = 0: to the right)
        h = width / 2
        out.append([round(mx - h * vx, 1), round(my - h * vy, 1), round(mx + h * vx, 1), round(my + h * vy, 1)])
    return out


def export_sprite(s, path):
    pal = [c for rgb in s["pal"] for c in rgb] + [0] * (768 - 3 * len(s["pal"]))
    sheet = Image.new("RGBA", (s["w"] * len(s["frames"]), s["h"]), (0, 0, 0, 0))
    for i in range(len(s["frames"])):
        x1, y1, fw, fh, px = frame_pixels(s, i)
        if fw <= 0 or fh <= 0:
            continue
        fr = Image.frombytes("P", (fw, fh), px)
        fr.putpalette(pal)
        fr = fr.convert("RGBA")
        fr.putalpha(Image.frombytes("L", (fw, fh), bytes(255 if v else 0 for v in px)))
        sheet.alpha_composite(fr, (i * s["w"] + x1, y1))
    sheet.save(path)


def main():
    gfx, outdir, hats_dir = sys.argv[1:4]
    out = Path(outdir)
    (out / "sheets").mkdir(parents=True, exist_ok=True)
    (out / "hats").mkdir(exist_ok=True)
    files = read_dir(gfx)
    sprites = {}
    for name, data in sorted(files.items()):
        if not (name.startswith("w") and name.endswith(".spr")) or name.startswith(NOT_WORMS):
            continue
        s = read_spr(data)
        if not s["frames"]:
            continue
        n = name[:-4]
        export_sprite(s, out / "sheets" / f"{n}.png")
        try:
            auto = suggest(s, n)
        except Exception:
            auto = [[s["w"] / 2 - 5, 15, s["w"] / 2 + 5, 15]] * len(s["frames"])
        note = sprite_note(n)
        if note and not note.startswith("frozen") and not any(wears_something(s, i) for i in range(len(s["frames"]))):
            note = None
        sprites[n] = {"w": s["w"], "h": s["h"], "n": len(s["frames"]), "auto": auto, "rotation": n in ROTATION,
                      "conf": [1 if confident(s, n, i) else 0 for i in range(len(s["frames"]))], "note": note}

    hats = []
    for d in sorted(Path(hats_dir).iterdir()):
        # since 0.4.0: hat.ini with [Build] Cell/Frames (older folders: <name>.ini with them in [Hat])
        inis = ([d / "hat.ini"] if (d / "hat.ini").exists() else list(d.glob("*.ini"))) if d.is_dir() else []
        sheets = list(d.glob("*_sheet.png")) if d.is_dir() else []
        if not inis or not sheets:
            continue
        ini = configparser.ConfigParser()
        ini.read(inis[0])
        build = ini["Build"] if ini.has_section("Build") else ini["Hat"]
        name = d.name
        shutil.copy(sheets[0], out / "hats" / f"{name}.png")
        hats.append({"name": name, "sheet": f"hats/{name}.png", "cell": int(build["Cell"]),
                     "frames": int(build["Frames"])})
    hats.sort(key=lambda h: (h["name"] != "calibration", h["name"] != "mushroom-helmet", h["name"]))
    # animation families (tools/families.py): one hat line per family frame for all members.
    # Representative = member with the most confident automatic lines (least disturbed by props);
    # its automatic lines are the family's.
    families, tracking = [], {}
    anchors = json.loads(Path(sys.argv[4]).read_text())["families"] if len(sys.argv) > 4 else {}
    for fi, f in enumerate(fam_mod.build(files)):
        members = [m for m in f["members"] if m[0] in sprites]
        if not members:
            continue
        n = sprites[members[0][0]]["n"]
        # members showing the game's own headwear are poor references (wbrth1u once took the crown variant)
        rep, rep_dir = max(members, key=lambda m: (not sprites[m[0]]["note"], sum(sprites[m[0]]["conf"]),
                                                   m[0] == members[0][0]))
        fr = lambda k, d: k if d > 0 else n - 1 - k                                  # noqa: E731
        auto = [sprites[rep]["auto"][fr(k, rep_dir)] for k in range(n)]
        conf = [sprites[rep]["conf"][fr(k, rep_dir)] for k in range(n)]
        notes = sorted({sprites[m]["note"] for m, _ in members if sprites[m]["note"]})
        note = "; ".join(f"{t} – " + ", ".join(m for m, _ in members if sprites[m]["note"] == t) for t in notes)
        fid = members[0][0]
        aik_lines = (anchors.get(fid) or {}).get("lines") or {}
        centres = [aik_lines[str(k)]["line"] if str(k) in aik_lines else auto[k] for k in range(n)]
        spr = read_spr(files[rep + ".spr"])
        grids = [motion.classes(spr, fr(k, rep_dir)) for k in range(n)]
        mot = [motion.track(grids[k], grids[k + 1], *motion.centre(centres[k])) for k in range(n - 1)]
        tracking[fid] = (grids, centres)
        families.append({"id": fid, "n": n, "members": members, "rep": rep, "auto": auto, "conf": conf, "note": note,
                         "motion": mot, "siblings": {}})
        for m, d in members:
            sprites[m]["fam"] = [len(families) - 1, d]
    # slope variants: X, Xd, Xu with the same frame count → head of X frame k (k = j ± 2) → frame j
    by_id = {F["id"]: F for F in families}
    for F in families:
        base = F["id"][:-1] if F["id"][-1] in "du" and F["id"][:-1] in by_id else F["id"]
        group = [G for G in (by_id.get(base), by_id.get(base + "d"), by_id.get(base + "u"))
                 if G and G is not F and G["n"] == F["n"]]
        gb = tracking[F["id"]][0]
        for G in group:
            ga, ca = tracking[G["id"]]
            sib = []
            for j in range(F["n"]):
                cands = [motion.track(ga[k], gb[j], *motion.centre(ca[k])) + [k]
                         for k in range(max(0, j - 2), min(F["n"], j + 3))]
                m = max(cands, key=lambda r: r[3] - 0.01 * abs(r[4] - j))
                sib.append([m[4]] + m[:4])
            F["siblings"][G["id"]] = sib
    (out / "data.js").write_text("window.WKHAT_DATA = " + json.dumps(
        {"sprites": sprites, "hats": hats, "families": families}) + ";\n")
    print(f"{len(sprites)} sprites, {sum(v['n'] for v in sprites.values())} frames, {len(families)} families "
          f"({sum(f['n'] for f in families)} family frames), {len(hats)} hats → {out}")


if __name__ == "__main__":
    main()
