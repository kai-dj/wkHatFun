#!/usr/bin/env python3
"""Find animation families whose frames are (roughly) one drawing rotated about the cell centre
(wroll, wbatrope: exactly; wfly3: 180° in 32 frames; wbackflp: a flip with uneven speed and some
deformation). For those, one hat line is a good base – the editor (key R) carries it into every other
frame with the measured rotation + shift.

Per family (representative member, editor sheets), frame k is registered against frame 0: angle
(tracked from frame k−1, ±MAX_STEP°, 1° steps) and shift (centroid difference, refined ±2 px),
score = IoU of the opaque shapes. Accepted when the mean IoU ≥ MIN_IOU and the family turns by at
least MIN_TURN° in total (otherwise it is just a worm that wobbles a little).

Writes <editor dir>/spin.js:
  window.WKHAT_SPIN = {family id: {frames: [[deg ccw, dx, dy] per family frame, relative to frame 0],
                                   iou: mean IoU, min: worst frame IoU}}

Usage: spin.py <editor dir> [family id …]   (ids: only test these, print every frame)
"""
import json
import sys
from pathlib import Path

import numpy as np
from PIL import Image

MIN_IOU = 0.65
MIN_TURN = 90
MAX_STEP = 40


def load_data(editor):
    s = (Path(editor) / "data.js").read_text()
    return json.loads(s[s.index("{"):s.rstrip().rstrip(";").rindex("}") + 1])


def iou(a, b):
    return (a & b).sum() / max(1, (a | b).sum())


def centroid(m):
    ys, xs = np.nonzero(m)
    return (xs.mean(), ys.mean()) if len(xs) else (0.0, 0.0)


def shifted(m, dx, dy):
    return np.roll(np.roll(m, dy, 0), dx, 1)


def register(f0, mk, w, h, a0):
    """best (iou, angle, dx, dy) of frame 0 rotated by angle (ccw) + shifted onto mask mk"""
    ck = centroid(mk)
    best = (-1, 0, 0, 0)
    for a in np.arange(a0 - MAX_STEP, a0 + MAX_STEP + 0.1, 1.0):
        r = np.array(f0.rotate(a, resample=Image.NEAREST, center=(w / 2, h / 2)))[:, :, 3] > 0
        cr = centroid(r)
        bx, by = round(ck[0] - cr[0]), round(ck[1] - cr[1])
        for dx in range(bx - 2, bx + 3):
            for dy in range(by - 2, by + 3):
                s = iou(shifted(r, dx, dy), mk)
                if s > best[0]:
                    best = (s, float(a), dx, dy)
    return best


def track(fr, w, h):
    masks = [np.array(f)[:, :, 3] > 0 for f in fr]
    out, a = [[0.0, 0, 0, 1.0]], 0.0
    for k in range(1, len(fr)):
        s, a, dx, dy = register(fr[0], masks[k], w, h, a)
        out.append([a, dx, dy, s])
    return out


def main():
    editor = Path(sys.argv[1])
    only = set(sys.argv[2:])
    D = load_data(editor)
    out = {}
    for F in D["families"]:
        n = F["n"]
        if (only and F["id"] not in only) or (not only and n < 8):
            continue
        name, d = F["members"][0]
        s = D["sprites"][name]
        w, h = s["w"], s["h"]
        sheet = Image.open(editor / "sheets" / f"{name}.png").convert("RGBA")
        fr = [sheet.crop((i * w, 0, (i + 1) * w, h)) for i in range(s["n"])]
        if d < 0:
            fr = fr[::-1]                       # family frame order
        t = track(fr, w, h)
        ious = [x[3] for x in t[1:]]
        turn = max(x[0] for x in t) - min(x[0] for x in t)
        m = float(np.mean(ious))
        ok = m >= MIN_IOU and turn >= MIN_TURN
        if only:
            for k, x in enumerate(t):
                print(f"  {k:3} {x[0]:+7.1f}° {x[1]:+3} {x[2]:+3}  IoU {x[3]:.3f}")
        if ok or only:
            print(f"{F['id']:10} {n:3} frames  turn {turn:5.0f}°  IoU mean {m:.3f} min {min(ious):.3f}"
                  + ("" if ok else "  (rejected)"))
        if ok:
            out[F["id"]] = {"frames": [x[:3] for x in t], "iou": round(m, 3), "min": round(min(ious), 3)}
    if only:
        return                                  # test run: spin.js stays as it is
    (editor / "spin.js").write_text("window.WKHAT_SPIN = " + json.dumps(out) + ";\n")
    print(f"{len(out)} rotating families → {editor / 'spin.js'}")


if __name__ == "__main__":
    main()
