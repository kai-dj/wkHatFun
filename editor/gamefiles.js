// wkHatFun editor – reading the game's own files in the browser (JavaScript version of
// tools/wadir.py + tools/waspr.py). The web editor never ships Team17 graphics: every user picks the
// Gfx.dir from their own W:A installation, and the worm sprites are unpacked right here.
//
// DIR archive (Gfx.dir):  "DIR\x1a", u32 size, u32 offset of the table of contents (TOC).
//   TOC: u32, 1024 × u32 hash bucket heads, then entries: u32 next, u32 offset, u32 length, name\0,
//   each padded to 4 bytes.
// SPR sprite: "SPR\x1a", u32 size, u8 8, u8 flags (0x40 = block-compressed), u16 palette size n,
//   n × RGB (indices 1..n, 0 = transparent), [u16 block count, align 4, blocks × 12 bytes, u32] or
//   [u32] for flat sprites, u16 ?, u16 w, u16 h, u16 frames, align 4,
//   frames × 12 bytes (u32 offset | block << 24, u16 x1, y1, x2, y2), pixels (Team17 LZ per block).
"use strict";

// Gfx.dir is byte-identical in W:A 3.0 … 3.8.1 (SHA-256 of the 3.8.1 file).
const GFX_DIR_SHA256 = "ab0d12037df08043d6eb56dc042219ded3a28febdb1e20ec3e8e7b6d466183ff";

function readDir(buf) {
  const b = new Uint8Array(buf), v = new DataView(buf);
  if (b[0] !== 0x44 || b[1] !== 0x49 || b[2] !== 0x52 || b[3] !== 0x1a) throw new Error("not a DIR archive (Gfx.dir)");
  const toc = v.getUint32(8, true);
  let p = toc + 4 + 1024 * 4;
  const files = new Map();
  while (p + 12 <= b.length) {
    const off = v.getUint32(p + 4, true), len = v.getUint32(p + 8, true);
    let end = p + 12;
    while (end < b.length && b[end]) end++;
    if (end === p + 12) break;
    let name = "";
    for (let i = p + 12; i < end; i++) name += String.fromCharCode(b[i]);
    files.set(name, b.subarray(off, off + len));
    p = (end + 1 + 3) & ~3;
  }
  return files;
}

// Team17 LZ: byte < 0x80 = literal, otherwise a copy from earlier output.
function t17Decompress(src, pos, want) {
  const out = new Uint8Array(want);
  let n = 0;
  while (n < want && pos < src.length) {
    const cmd = src[pos++];
    if (!(cmd & 0x80)) { out[n++] = cmd; continue; }
    const length = (cmd >> 3) & 0x0F, arg = src[pos++], dist = ((cmd << 8) | arg) & 0x7FF;
    let count, back;
    if (length === 0) {
      if (dist === 0) break;                       // end marker
      count = src[pos++] + 18; back = dist;        // long copy
    } else { count = length + 2; back = dist + 1; } // short copy
    for (let i = 0; i < count && n < want; i++, n++) out[n] = out[n - back];
  }
  return out;
}

function readSpr(b) {
  if (b[0] !== 0x53 || b[1] !== 0x50 || b[2] !== 0x52 || b[3] !== 0x1a) throw new Error("not a SPR file");
  const v = new DataView(b.buffer, b.byteOffset, b.byteLength);
  const npal = v.getUint16(0x0a, true), pal = [[0, 0, 0]];
  for (let i = 0; i < npal; i++) pal.push([b[0x0c + 3 * i], b[0x0d + 3 * i], b[0x0e + 3 * i]]);
  let p = 0x0c + 3 * npal;
  const flat = !(b[9] & 0x40), blocks = [];
  if (flat) p += 4;
  else {
    const nb = v.getUint16(p, true);
    p = (p + 2 + 3) & ~3;
    for (let i = 0; i < nb; i++) blocks.push([v.getUint32(p + 12 * i, true), v.getUint32(p + 12 * i + 8, true)]);
    p += 12 * nb + 4;
  }
  const w = v.getUint16(p + 2, true), h = v.getUint16(p + 4, true), nf = v.getUint16(p + 6, true);
  p = (p + 8 + 3) & ~3;
  const frames = [];
  for (let i = 0; i < nf; i++) {
    const off = v.getUint32(p + 12 * i, true);
    frames.push({ off: off & 0xFFFFFF, block: off >>> 24, x1: v.getUint16(p + 12 * i + 4, true), y1: v.getUint16(p + 12 * i + 6, true),
                  x2: v.getUint16(p + 12 * i + 8, true), y2: v.getUint16(p + 12 * i + 10, true) });
  }
  p += 12 * nf;
  const data = flat ? [b.subarray((p + 3) & ~3)] : blocks.map(([off, size]) => t17Decompress(b, p + off, size));
  return { pal, w, h, frames, data };
}

// Frame i as {x1, y1, w, h, px} (palette indices, 0 = transparent).
function framePixels(s, i) {
  const f = s.frames[i], w = f.x2 - f.x1, h = f.y2 - f.y1;
  return { x1: f.x1, y1: f.y1, w, h, px: s.data[f.block].subarray(f.off, f.off + w * h) };
}

// All frames side by side in w×h cells, as RGBA (like tools/export_editor.py's sheets/<name>.png).
function sheetRGBA(s) {
  const W = s.w * s.frames.length, out = new Uint8ClampedArray(W * s.h * 4);
  s.frames.forEach((_, i) => {
    const f = framePixels(s, i);
    for (let y = 0; y < f.h; y++)
      for (let x = 0; x < f.w; x++) {
        const c = f.px[y * f.w + x];
        if (!c) continue;
        const o = ((f.y1 + y) * W + i * s.w + f.x1 + x) * 4, rgb = s.pal[c];
        out[o] = rgb[0]; out[o + 1] = rgb[1]; out[o + 2] = rgb[2]; out[o + 3] = 255;
      }
  });
  return { w: W, h: s.h, data: out };
}

if (typeof module !== "undefined") module.exports = { readDir, readSpr, framePixels, sheetRGBA, t17Decompress };
