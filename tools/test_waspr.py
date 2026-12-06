#!/usr/bin/env python3
"""Round-trip test of the SPR writer: every sprite of Gfx.dir (or any .dir) is decoded, written
again with write_spr() and decoded once more – palette, size, frame boxes and all pixels must be
identical. Also reports the compressed size relative to Team17's files.

Usage: test_waspr.py <file.dir> [<file.dir> …]
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from wadir import read_dir                              # noqa: E402
from waspr import read_spr, frame_pixels, write_spr     # noqa: E402


def anim_fields(b):
    k = struct.unpack_from("<H", b, 0x0a)[0]
    p = 0x0c + 3 * k
    nb = struct.unpack_from("<H", b, p)[0]
    p = ((p + 2 + 3) & ~3) + 12 * nb
    return struct.unpack_from("<I", b, p)[0], struct.unpack_from("<H", b, p + 4)[0]


def main():
    ok = bad = skipped = 0
    orig_size = new_size = 0
    for d in sys.argv[1:]:
        for name, b in sorted(read_dir(d).items()):
            if not name.endswith(".spr") or b[:4] != b"SPR\x1a":
                skipped += 1
                continue
            try:
                s = read_spr(b)
            except Exception:          # older sprite variant (e.g. Water.dir layer.spr) – not supported yet
                skipped += 1
                continue
            frames = []
            for i in range(len(s["frames"])):
                x1, y1, fw, fh, px = frame_pixels(s, i)
                frames.append((x1, y1, x1 + fw, y1 + fh, bytes(px)))
            anim, flags = anim_fields(b)
            out = write_spr(s["pal"][1:], s["w"], s["h"], frames, anim, flags)
            t = read_spr(out)
            same = (t["pal"] == s["pal"] and (t["w"], t["h"]) == (s["w"], s["h"]) and
                    len(t["frames"]) == len(s["frames"]) and anim_fields(out) == (anim, flags) and
                    all(frame_pixels(t, i)[:4] == frame_pixels(s, i)[:4] and
                        bytes(frame_pixels(t, i)[4]) == bytes(frame_pixels(s, i)[4])
                        for i in range(len(s["frames"]))) and
                    struct.unpack_from("<I", out, 4)[0] == len(out))
            if same:
                ok += 1
            else:
                bad += 1
                print("MISMATCH", d, name)
            orig_size += len(b)
            new_size += len(out)
    print(f"{ok} sprites identical after round trip, {bad} mismatches, {skipped} other files; "
          f"size {new_size / orig_size:.1%} of the originals")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
