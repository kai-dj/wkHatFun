#!/usr/bin/env python3
"""Head motion tracking between sprite frames (for smoothing hat lines and for copying lines
between sibling families, e.g. wbatfrd → wbatfrdd / wbatfrdu).

The head is a disc of radius RADIUS around the current hat-line centre. Every pixel gets a
colour class (transparent / skin / eye white / dark = outline, brows, pupils / other). We search
the rigid motion (shift dx, dy + rotation about the disc centre) that maps the head of frame A
onto frame B with the most matching classes. Pixel-art heads are redrawn per frame, so a match of
~60–80 % is normal; SCORE_MIN marks motions that are too unreliable to use.

Result per step: [dx, dy, dt, score] – dt in degrees, counter-clockwise (editor convention: the
"up" side of a line is the line rotated 90° ccw; screen y points down).

Usage (check against aik's lines): motion.py <Gfx.dir> <anchors.json> <family id> [sibling id]
"""
import json
import math
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).parent))
from waspr import frame_pixels   # noqa: E402
import brows                     # noqa: E402

RADIUS = 9
SHIFT = 5                                   # px search range per step
ANGLES = np.arange(-30, 30.01, 2.5)         # degrees per step
SCORE_MIN = 0.55
TRANSPARENT_WEIGHT = 0.3                    # silhouette counts, but less than the drawing itself


def classes(s, i):
    """Frame i as an h×w array of colour classes (0 = transparent)."""
    g = np.zeros((s["h"], s["w"]), np.int8)
    x1, y1, fw, fh, px = frame_pixels(s, i)
    if fw <= 0 or fh <= 0:
        return g
    lut = np.zeros(256, np.int8)
    for k, c in enumerate(s["pal"]):
        if k == 0:
            continue
        lut[k] = 2 if c in brows.EYE_COLOURS else 1 if brows.is_skin(c) else 3 if brows.luminance(c) < 60 else 4
    a = lut[np.frombuffer(px, np.uint8)].reshape(fh, fw)
    g[y1:y1 + fh, x1:x1 + fw] = a[:max(0, min(fh, s["h"] - y1)), :max(0, min(fw, s["w"] - x1))]
    return g


def track(ga, gb, cx, cy):
    """Best rigid motion of the head disc around (cx, cy) from class grid ga to gb."""
    h, w = ga.shape
    ys, xs = np.mgrid[0:h, 0:w]
    sel = (xs - cx) ** 2 + (ys - cy) ** 2 <= RADIUS ** 2
    px, py, cls = xs[sel] - cx, ys[sel] - cy, ga[sel]
    if not (cls > 0).any():
        return [0.0, 0.0, 0.0, 0.0]
    wgt = np.where(cls > 0, 1.0, TRANSPARENT_WEIGHT)
    shifts = np.arange(-SHIFT, SHIFT + 1)
    best = (-1.0, 0, 0, 0.0)
    for phi in ANGLES:                       # phi: clockwise on screen (y down)
        r = math.radians(phi)
        rx = cx + px * math.cos(r) - py * math.sin(r)
        ry = cy + px * math.sin(r) + py * math.cos(r)
        X = np.rint(rx[None, None, :] + shifts[None, :, None]).astype(int)   # [1, dx, p]
        Y = np.rint(ry[None, None, :] + shifts[:, None, None]).astype(int)   # [dy, 1, p]
        X, Y = np.broadcast_arrays(X, Y)
        inside = (X >= 0) & (X < w) & (Y >= 0) & (Y < h)
        got = np.where(inside, gb[np.clip(Y, 0, h - 1), np.clip(X, 0, w - 1)], 0)
        score = ((got == cls) * wgt).sum(axis=2) / wgt.sum()
        # prefer small motions on ties (pixel art has many equally good fits)
        score = score - 0.002 * (np.abs(shifts)[:, None] + np.abs(shifts)[None, :]) - 0.0005 * abs(phi)
        k = np.unravel_index(np.argmax(score), score.shape)
        if score[k] > best[0]:
            best = (float(score[k]), int(shifts[k[1]]), int(shifts[k[0]]), float(phi))
    sc, dx, dy, phi = best
    return [dx, dy, -phi, round(sc, 3)]


def centre(line):
    return (line[0] + line[2]) / 2, (line[1] + line[3]) / 2


def family_motion(s, lines):
    """Steps k → k+1 within one sprite; lines[k] = current best line of frame k (disc centre)."""
    g = [classes(s, i) for i in range(len(s["frames"]))]
    return [track(g[k], g[k + 1], *centre(lines[k])) for k in range(len(g) - 1)]


def sibling_motion(sa, sb, lines_a):
    """Per frame k: motion of the head from sprite A frame k to sprite B frame k."""
    return [track(classes(sa, k), classes(sb, k), *centre(lines_a[k])) for k in range(len(sa["frames"]))]


def apply(line, m):
    """Move a line by a motion [dx, dy, dt°, score] (rotation about the line centre)."""
    cx, cy = centre(line)
    t = math.atan2(-(line[3] - line[1]), line[2] - line[0]) + math.radians(m[2])
    h = math.hypot(line[2] - line[0], line[3] - line[1]) / 2
    cx, cy = cx + m[0], cy + m[1]
    vx, vy = math.cos(t), -math.sin(t)
    return [cx - h * vx, cy - h * vy, cx + h * vx, cy + h * vy]


if __name__ == "__main__":
    from wadir import read_dir
    from waspr import read_spr
    files = read_dir(sys.argv[1])
    K = json.load(open(sys.argv[2]))
    fid = sys.argv[3]
    L = K["families"][fid]["lines"]
    lines = [L[str(k)]["line"] for k in range(len(L))]
    s = read_spr(files[fid + ".spr"] if fid + ".spr" in files else files[fid.upper() + ".SPR"])
    mot = family_motion(s, lines)
    ang = lambda l: math.degrees(math.atan2(-(l[3] - l[1]), l[2] - l[0]))   # noqa: E731
    print(f"{fid}: tracked step vs aik's step (dx dy dt) – score")
    for k, m in enumerate(mot):
        a, b = lines[k], lines[k + 1]
        (ax, ay), (bx, by) = centre(a), centre(b)
        da = (ang(b) - ang(a) + 180) % 360 - 180
        print(f"  {k:2}→{k + 1:2}  track {m[0]:+d} {m[1]:+d} {m[2]:+6.1f}   aik {bx - ax:+5.1f} {by - ay:+5.1f} {da:+6.1f}   {m[3]:.2f}")
