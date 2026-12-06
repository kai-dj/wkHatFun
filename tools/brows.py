#!/usr/bin/env python3
"""Brow-line detection for worm sprite frames.

Reference line for hats = the *brow line* (aik, 2026-11-23):
- height: from the actual eyebrow pixels – short 1 px dark strokes just above the eye whites,
  inside the head (not the dark outline);
- tilt: from the head pose, NOT from the brows (brows carry the facial expression, e.g. the
  lowered brows of the accusing animation – a hat must not tilt with every angry look);
- width: the head width at brow height (useful later for scaling hats).
Fallback chain when no brows are visible: top of the eye whites − BROW_GAP → top of head + TOP_SINK.

All coordinates are in frame-cell pixels; L = face side (worm sprites face left).
"""
import math
from waspr import frame_pixels

EYE_COLOURS = {(252, 254, 252), (214, 210, 232), (230, 231, 236)}   # eye white + bluish shading
DARK_MAX = 60          # max luminance of a brow pixel
BROW_SEARCH = 5        # brows lie up to this many px above the top of the eye whites
BROW_GAP = 2           # fallback: brow line this many px above the eye whites
TOP_SINK = 4           # fallback: brow line this many px below the top of the head


def luminance(rgb):
    r, g, b = rgb
    return 0.299 * r + 0.587 * g + 0.114 * b


def _grid(s, i):
    x1, y1, fw, fh, px = frame_pixels(s, i)
    pal = s["pal"]

    def at(x, y):
        return px[y * fw + x] if 0 <= x < fw and 0 <= y < fh else 0
    return x1, y1, fw, fh, px, pal, at


def is_skin(rgb):
    """Worm skin: pinkish (red clearly above green and blue). Excludes the dark outline, white
    flags, yellow bazookas, green grenades …"""
    r, g, b = rgb
    # pink: red moderately above green/blue, green ≈ blue (pure reds like a red crown or bobble hat
    # have red far above green and are excluded)
    return r > 120 and 25 <= r - g <= 90 and 25 <= r - b <= 90 and abs(g - b) <= 30


def eye_columns(px, fw, fh, pal):
    """x-range of the real eyes: eye-white pixels touching skin (excludes white flags etc.)."""
    eye = {k for k, c in enumerate(pal) if c in EYE_COLOURS}
    skin = {k for k, c in enumerate(pal) if k and is_skin(c)}

    def at(x, y):
        return px[y * fw + x] if 0 <= x < fw and 0 <= y < fh else 0
    xs = [x for y in range(fh) for x in range(fw) if at(x, y) in eye and
          sum(at(x + dx, y + dy) in skin for dx in (-1, 0, 1) for dy in (-1, 0, 1)) >= 2]
    return (min(xs), max(xs)) if xs else None


OUTLINE_MAX = 3      # px: dark outline/shading rows above the first skin row that still belong to the head
OUTLINE_LUM = 110    # anything brighter above the skin (white flag, yellow weapon …) is not head


def head_top(px, fw, fh, pal=None):
    """Top of the head = top of its silhouette (outline), found from the skin upwards:
    first row with skin pixels in the columns above the eyes (raised arms, flags and weapons
    elsewhere don't count), then up through the dark outline rows (≤ OUTLINE_MAX) as long as at
    least half of those columns are opaque and dark. Independent of the crown's shading, which
    changes from frame to frame.
    Without a palette: topmost opaque row (old behaviour)."""
    rows = [px[y * fw:(y + 1) * fw] for y in range(fh)]
    if pal is not None:
        skin = {k for k, c in enumerate(pal) if k and is_skin(c)}
        cols = eye_columns(px, fw, fh, pal)
        x0, x1 = (max(0, cols[0] - 2), min(fw - 1, cols[1] + 2)) if cols else (0, fw - 1)
        top = next((y for y, r in enumerate(rows) if any(r[x] in skin for x in range(x0, x1 + 1))), None)
        if top is not None:
            xs = [x for y in range(top, min(top + 4, fh)) for x, v in enumerate(rows[y])
                  if v in skin and x0 <= x <= x1]
            # per column: from its first skin pixel up through dark opaque pixels (outline)
            best = top
            for x in range(x0, x1 + 1):
                y = next((yy for yy in range(top, min(top + 6, fh)) if rows[yy][x] in skin), None)
                if y is None:
                    continue
                for _ in range(OUTLINE_MAX):
                    v = rows[y - 1][x] if y > 0 else 0
                    if not v or v in skin or luminance(pal[v]) > OUTLINE_LUM:
                        break
                    y -= 1
                best = min(best, y)
            y = best
            return (min(xs) + max(xs)) / 2, y
    top = next(y for y, r in enumerate(rows) if any(r))
    xs = [x for y in range(top, min(top + 4, fh)) for x, v in enumerate(rows[y]) if v]
    return (min(xs) + max(xs)) / 2, top


def head_span(at, fw, y, cx):
    """Opaque run in row y that contains (or is nearest to) cx → (left, right)."""
    xs = [x for x in range(fw) if at(x, y)]
    if not xs:
        return None
    x = min(xs, key=lambda v: abs(v - cx))
    left = right = x
    while at(left - 1, y):
        left -= 1
    while at(right + 1, y):
        right += 1
    return left, right


def detect(s, i):
    """Upright frames: returns (line [lx, ly, rx, ry] in cell px, method)."""
    x1, y1, fw, fh, px, pal, at = _grid(s, i)
    if fw <= 0 or fh <= 0 or not any(px):
        return None, "empty"
    tx, ty = head_top(px, fw, fh, pal)
    eye = {k for k, c in enumerate(pal) if c in EYE_COLOURS}
    eyes = [(x, y) for y in range(fh) for x in range(fw) if at(x, y) in eye]
    # eyes lie inside the head: below its top and not too far below / sideways (flags, grenades …)
    eyes = [(x, y) for x, y in eyes if ty + 2 <= y <= ty + 16 and abs(x - tx) <= 10]
    brow_y, method = None, "top"
    if eyes:
        eye_top = min(y for _, y in eyes)
        ex0, ex1 = min(x for x, _ in eyes), max(x for x, _ in eyes)
        cand = []
        for y in range(max(ty, eye_top - BROW_SEARCH), eye_top + 1):
            for x in range(ex0 - 1, ex1 + 2):
                v = at(x, y)
                if not v or v in eye or luminance(pal[v]) > DARK_MAX:
                    continue
                # inside the head: all 4 neighbours opaque (excludes the dark outline)
                if all(at(x + dx, y + dy) for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                    # not a pupil: no eye white directly above it
                    if at(x, y - 1) not in eye:
                        cand.append((x, y))
        if cand:
            brow_y, method = sum(y for _, y in cand) / len(cand), "brows"
        else:
            brow_y, method = eye_top - BROW_GAP, "eyes"
    if brow_y is None:
        brow_y = ty + TOP_SINK
    row = int(round(brow_y))
    span = head_span(at, fw, row, tx) or (int(tx) - 6, int(tx) + 6)
    left, right = span
    return [x1 + left, y1 + brow_y, x1 + right, y1 + brow_y], method


# ---------------------------------------------------------------- hybrid hat line
EXPRESSION_TOLERANCE = 1.5   # px: brows further from their usual height count as facial expression
DEFAULT_BROW_OFFSET = 4.5    # px below the head top (median over aik's ground truth)


def sprite_brow_offset(s):
    """Usual distance head top → brows for this animation (median over frames with visible brows)."""
    offs = []
    for i in range(len(s["frames"])):
        line, method = detect(s, i)
        if method == "brows":
            x1, y1, fw, fh, px = frame_pixels(s, i)
            _, ty = head_top(px, fw, fh, s["pal"])
            offs.append(line[1] - (y1 + ty))
    if not offs:
        return DEFAULT_BROW_OFFSET
    offs.sort()
    return offs[len(offs) // 2]


def hat_line(s, i, offset):
    """Hybrid (calibrated against aik's markings): the real brows, unless they are clearly off
    their usual height (expression) – then head top + usual offset. Tilt 0 (upright frames)."""
    line, method = detect(s, i)
    if line is None:
        return None, method
    x1, y1, fw, fh, px = frame_pixels(s, i)
    _, ty = head_top(px, fw, fh, s["pal"])
    usual = y1 + ty + offset
    y = line[1]
    if method != "brows" or abs(y - usual) > EXPRESSION_TOLERANCE:
        y, method = usual, method + "→usual" if method == "brows" else "usual"
    return [line[0], y, line[2], y], method


# ---------------------------------------------------------------- confidence of the automatic line
AGREE = 1.5                  # px: brows/eyes agree with "head top + 4" within this distance …
EXPRESSION = 4.0             # … or lie up to this much lower (lowered brows = facial expression;
#                              aik keeps the hat up there, ground truth waccuse: error ≤ 0.5 px)
HEAD_WIDTH = (11, 20)        # plausible head width at brow height (side view ≈ 15)
MAX_TILT = 10                # degrees: eyebrow tilt beyond this → the head is probably tilted


def confidence(s, i, offset=4):
    """True when the automatic brow line (head top + offset, tilt 0) is probably right:
    independent evidence (real brows or eye tops) agrees with it, the head width is plausible and
    the brows are not noticeably tilted. False → needs a look."""
    line, method = detect(s, i)
    if line is None or method == "top":
        return False
    x1, y1, fw, fh, px = frame_pixels(s, i)
    _, ty = head_top(px, fw, fh, s["pal"])
    d = line[1] - (y1 + ty + offset)
    if not -AGREE <= d <= (EXPRESSION if method == "brows" else AGREE):
        return False
    if not HEAD_WIDTH[0] <= line[2] - line[0] + 1 <= HEAD_WIDTH[1]:
        return False
    if method == "brows":
        tilt = brow_tilt(s, i)
        if tilt is not None and abs(tilt) > MAX_TILT:
            return False
    return True


def brow_tilt(s, i):
    """Tilt of the dark brow pixels (degrees, ccw), least squares; None if not measurable."""
    x1, y1, fw, fh, px, pal, at = _grid(s, i)
    tx, ty = head_top(px, fw, fh, pal)
    eye = {k for k, c in enumerate(pal) if c in EYE_COLOURS}
    eyes = [(x, y) for y in range(fh) for x in range(fw) if at(x, y) in eye and ty + 2 <= y <= ty + 16 and abs(x - tx) <= 10]
    if not eyes:
        return None
    eye_top = min(y for _, y in eyes)
    ex0, ex1 = min(x for x, _ in eyes), max(x for x, _ in eyes)
    pts = [(x, y) for y in range(max(int(ty), eye_top - BROW_SEARCH), eye_top + 1) for x in range(ex0 - 1, ex1 + 2)
           if at(x, y) and at(x, y) not in eye and luminance(pal[at(x, y)]) <= DARK_MAX
           and all(at(x + dx, y + dy) for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))) and at(x, y - 1) not in eye]
    if len(pts) < 3:
        return None
    mx = sum(x for x, _ in pts) / len(pts)
    my = sum(y for _, y in pts) / len(pts)
    sxx = sum((x - mx) ** 2 for x, _ in pts)
    if sxx == 0:
        return None
    sxy = sum((x - mx) * (y - my) for x, y in pts)
    return math.degrees(math.atan(-sxy / sxx))
