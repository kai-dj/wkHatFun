#!/usr/bin/env python3
"""Reader for Worms Armageddon sprites (.spr) – reverse engineered 2026-11-23,
verified against all 770 sprites in Gfx.dir (decompressed sizes match exactly).

Layout:
  0x00  "SPR\\x1a"   0x04 u32 size   0x08 u8 (8)   0x09 u8 flags (0xc0)
  0x0a  u16 palette entry count n, then n × RGB (indices 1..n; index 0 = transparent)
  then  u16 block count k, align to 4 bytes (file offset),
        k × 12 bytes block info (u32 compressed offset, u32 ?, u32 decompressed size), u32 ?
  then  u16 ?, u16 width, u16 height, u16 frame count
  then  frames × 12 bytes: u32 (offset | block << 24), u16 x1, y1, x2, y2
  then  pixel data per block, Team17 LZ compressed

Every sprite has its own palette (worm sprites with weapons add the weapon colours).

Writing: write_spr() / t17_compress() (2026-11-25), round-trip tested against all game sprites
(tools/test_waspr.py).

Usage: waspr.py <file.spr> <output dir>   → contact sheet PNG of all frames
"""
import struct
import sys
from pathlib import Path


def t17_decompress(src, pos, want):
    """Team17 LZ (as in IMG/SPR): byte < 0x80 = literal, otherwise a back reference."""
    out = bytearray()
    while len(out) < want and pos < len(src):
        cmd = src[pos]
        pos += 1
        if cmd & 0x80 == 0:
            out.append(cmd)
            continue
        length = (cmd >> 3) & 0x0F
        arg = src[pos]
        pos += 1
        dist = ((cmd << 8) | arg) & 0x7FF
        if length == 0:
            if dist == 0:
                break                              # end marker
            n, back = src[pos] + 18, dist          # long copy: distance = dist
            pos += 1
        else:
            n, back = length + 2, dist + 1         # short copy: distance = dist + 1
        for _ in range(n):
            out.append(out[-back])
    return bytes(out), pos


def t17_compress(data):
    """Team17 LZ encoder matching t17_decompress (greedy, hash chains):
    literal byte < 0x80 (values ≥ 0x80 can only be produced by copies → palettes ≤ 127 colours);
    short copy 3..17 bytes, distance 1..2048: cmd = 0x80 | (n-2) << 3 | (d-1) >> 8, arg = (d-1) & 0xFF;
    long copy 18..273 bytes, distance 1..2047: cmd = 0x80 | d >> 8, arg = d & 0xFF, extra = n-18;
    end marker 0x80 0x00 (present after every block in the game's files)."""
    out = bytearray()
    heads = {}                        # 3-byte key → recent positions
    i, n = 0, len(data)
    while i < n:
        best_len, best_d = 0, 0
        if i + 3 <= n:
            for j in reversed(heads.get(data[i:i + 3], ())):
                d = i - j
                if d > 2048:
                    break
                limit = min(273 if d <= 2047 else 17, n - i)
                k = 0
                while k < limit and data[j + k] == data[i + k]:   # overlapping copies are fine
                    k += 1
                if k > best_len:
                    best_len, best_d = k, d
                    if k == limit:
                        break
        if best_len >= 18 and best_d <= 2047:
            out += bytes((0x80 | best_d >> 8, best_d & 0xFF, best_len - 18))
            step = best_len
        elif best_len >= 3:
            m = min(best_len, 17)
            out += bytes((0x80 | (m - 2) << 3 | (best_d - 1) >> 8, (best_d - 1) & 0xFF))
            step = m
        else:
            if data[i] >= 0x80:
                raise ValueError(f"pixel value {data[i]} at {i} can't be encoded (palette > 127 colours)")
            out.append(data[i])
            step = 1
        for k in range(i, min(i + step, n - 2)):
            heads.setdefault(data[k:k + 3], []).append(k)
            if len(heads[data[k:k + 3]]) > 64:
                del heads[data[k:k + 3]][0]
        i += step
    out += b"\x80\x00"
    return bytes(out)


BLOCK_MAX = 0x8000   # bytes of decompressed pixels per block (game files use ≤ 37,828)


def write_spr(pal, w, h, frames, anim=0, anim_flags=0, compressed=True):
    """Builds a .spr file. pal: list of (r, g, b) for indices 1..n (≤ 127); frames: list of
    (x1, y1, x2, y2, pixels) with pixels = (x2-x1)*(y2-y1) palette indices (0 = transparent).
    anim / anim_flags: the two unknown header values (game: 0 or n<<16 – maybe a frame rate –
    and 0/1/3); 0 for hats, whose frame is chosen explicitly.
    compressed=False writes the flat variant (flags 0x80, no blocks, raw pixels after the frame
    table): ProcessSprite remaps those pixels into the game palette at load time. Block-compressed
    sprites (0xC0) loaded from outside an archive are drawn without that remap (all white) – use
    the flat variant for own sprites."""
    if len(pal) > 127:
        raise ValueError("at most 127 colours")
    if not compressed:
        head = bytearray(b"SPR\x1a\0\0\0\0\x08\x80") + struct.pack("<H", len(pal))
        for c in pal:
            head += bytes(c)
        head += struct.pack("<I", anim) + struct.pack("<HHHH", anim_flags, w, h, len(frames))
        head += b"\0" * ((-len(head)) % 4)
        pixels = bytearray()
        for x1, y1, x2, y2, px in frames:
            assert len(px) == (x2 - x1) * (y2 - y1)
            head += struct.pack("<IHHHH", len(pixels), x1, y1, x2, y2)
            pixels += px
        pixels += b"\0" * ((-len(pixels)) % 4)     # the remap works on whole dwords
        data = bytes(head) + bytes(pixels)
        return data[:4] + struct.pack("<I", len(data)) + data[8:]
    blocks, cur, metas = [], bytearray(), []
    for x1, y1, x2, y2, px in frames:
        assert len(px) == (x2 - x1) * (y2 - y1)
        if cur and len(cur) + len(px) > BLOCK_MAX:
            blocks.append(bytes(cur))
            cur = bytearray()
        metas.append((len(cur) | len(blocks) << 24, x1, y1, x2, y2))
        cur += px
    blocks.append(bytes(cur))
    comp = [t17_compress(b) for b in blocks]
    head = bytearray(b"SPR\x1a\0\0\0\0\x08\xc0") + struct.pack("<H", len(pal))
    for c in pal:
        head += bytes(c)
    head += struct.pack("<H", len(blocks))
    head += b"\0" * ((-len(head)) % 4)
    off = 0
    for b, c in zip(blocks, comp):
        head += struct.pack("<III", off, 0, len(b))
        off += len(c)
    head += struct.pack("<I", anim) + struct.pack("<HHHH", anim_flags, w, h, len(frames))
    for m in metas:
        head += struct.pack("<IHHHH", *m)
    data = bytes(head) + b"".join(comp)
    return data[:4] + struct.pack("<I", len(data)) + data[8:]


def read_spr(b):
    assert b[:4] == b"SPR\x1a", "not a SPR file"
    npal = struct.unpack_from("<H", b, 0x0a)[0]
    pal = [(0, 0, 0)] + [tuple(b[0x0c + 3 * i:0x0f + 3 * i]) for i in range(npal)]
    p = 0x0c + 3 * npal
    flat = not (b[9] & 0x40)                        # flags 0x4000: block-compressed pixels
    if flat:
        nblocks, blocks = 0, []
        p += 4                                      # u32 ?
    else:
        nblocks = struct.unpack_from("<H", b, p)[0]
        p = (p + 2 + 3) & ~3                        # u16 count, then 4-byte alignment
        blocks = [struct.unpack_from("<III", b, p + 12 * i) for i in range(nblocks)]
        p += 12 * nblocks + 4
    _unknown, w, h, nframes = struct.unpack_from("<HHHH", b, p)
    p = (p + 8 + 3) & ~3                            # frame table is 4-byte aligned (ProcessSprite)
    frames = []
    for i in range(nframes):
        off, x1, y1, x2, y2 = struct.unpack_from("<IHHHH", b, p + 12 * i)
        frames.append((off & 0xFFFFFF, off >> 24, x1, y1, x2, y2))
    p += 12 * nframes
    if flat:
        p = (p + 3) & ~3
        data = [b[p:]]
    else:
        data = [t17_decompress(b, p + blk[0], blk[2])[0] for blk in blocks]
    return dict(pal=pal, w=w, h=h, frames=frames, data=data, blocks=blocks, flags=b[9])


def frame_pixels(s, i):
    """Returns (x1, y1, width, height, palette-indexed pixels) of frame i."""
    off, block, x1, y1, x2, y2 = s["frames"][i]
    fw, fh = x2 - x1, y2 - y1
    return x1, y1, fw, fh, s["data"][block][off:off + fw * fh]


if __name__ == "__main__":
    from PIL import Image
    s = read_spr(Path(sys.argv[1]).read_bytes())
    out = Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    print(f"{len(s['pal']) - 1} colours, {s['w']}x{s['h']}, {len(s['frames'])} frames, "
          f"blocks {[b[2] for b in s['blocks']]} → decompressed {[len(d) for d in s['data']]}")
    flat = [c for rgb in s["pal"] for c in rgb] + [0] * (768 - 3 * len(s["pal"]))
    sheet = Image.new("P", (s["w"] * len(s["frames"]), s["h"]))
    sheet.putpalette(flat)
    for i in range(len(s["frames"])):
        x1, y1, fw, fh, px = frame_pixels(s, i)
        sheet.paste(Image.frombytes("P", (fw, fh), px), (i * s["w"] + x1, y1))
    sheet.convert("RGB").resize((sheet.width * 3, sheet.height * 3), Image.NEAREST) \
        .save(out / (Path(sys.argv[1]).stem + "_sheet.png"))
