// wkHatFun hat maker – the image work, without any browser parts (so it also runs under node for tests).
// Same steps as tools/hatgen.py + tools/hat2spr.py:
//   picture → crop to the visible part → for each of N rotation steps: rotate around the anchor and
//   shrink to game size (supersampling) → hard alpha edge → reduce colours (median cut) → optional
//   dark outline → map to the game's sprite palette (CIELAB) → crop each frame → flat .spr file.
// An image here is {w, h, data} with data = RGBA bytes (like the browser's ImageData).
"use strict";

const OUTLINE = [34, 30, 22];      // dark outline like the W:A worms

// ---------------------------------------------------------------- crop / flip
function cropAlpha(img) {
  let x1 = img.w, y1 = img.h, x2 = -1, y2 = -1;
  for (let y = 0; y < img.h; y++)
    for (let x = 0; x < img.w; x++)
      if (img.data[(y * img.w + x) * 4 + 3] > 16) {
        if (x < x1) x1 = x; if (x > x2) x2 = x; if (y < y1) y1 = y; if (y > y2) y2 = y;
      }
  if (x2 < 0) return null;                                  // nothing visible
  const w = x2 - x1 + 1, h = y2 - y1 + 1, data = new Uint8ClampedArray(w * h * 4);
  for (let y = 0; y < h; y++)
    data.set(img.data.subarray(((y + y1) * img.w + x1) * 4, ((y + y1) * img.w + x2 + 1) * 4), y * w * 4);
  return { w, h, data };
}
function flipVertical(img) {
  const data = new Uint8ClampedArray(img.data.length), row = img.w * 4;
  for (let y = 0; y < img.h; y++) data.set(img.data.subarray(y * row, (y + 1) * row), (img.h - 1 - y) * row);
  return { w: img.w, h: img.h, data };
}

// ---------------------------------------------------------------- rotate + shrink
// Premultiplied colours (colour × alpha), so transparent pixels don't bleed dark edges into the hat.
function premultiplied(img) {
  const p = new Float32Array(img.data.length);
  for (let i = 0; i < img.data.length; i += 4) {
    const a = img.data[i + 3] / 255;
    p[i] = img.data[i] * a; p[i + 1] = img.data[i + 1] * a; p[i + 2] = img.data[i + 2] * a; p[i + 3] = a;
  }
  return p;
}
function sample(img, pm, x, y, out) {                       // bilinear, outside = transparent
  x -= 0.5; y -= 0.5;
  const x0 = Math.floor(x), y0 = Math.floor(y), fx = x - x0, fy = y - y0;
  for (let k = 0; k < 4; k++) out[k] = 0;
  for (let j = 0; j < 2; j++)
    for (let i = 0; i < 2; i++) {
      const xx = x0 + i, yy = y0 + j;
      if (xx < 0 || yy < 0 || xx >= img.w || yy >= img.h) continue;
      const wgt = (i ? fx : 1 - fx) * (j ? fy : 1 - fy), o = (yy * img.w + xx) * 4;
      for (let k = 0; k < 4; k++) out[k] += pm[o + k] * wgt;
    }
}
// One frame: the hat turned by `deg` degrees counter-clockwise around (ax, ay) (source pixels),
// drawn into a cell × cell image at `scale` game pixels per source pixel, anchor = cell centre.
// Each game pixel averages k×k rotated samples (≈ rotating big, then shrinking – like hatgen.py).
function renderFrame(img, pm, ax, ay, deg, scale, cell, k) {
  const out = { w: cell, h: cell, data: new Uint8ClampedArray(cell * cell * 4) };
  const t = deg * Math.PI / 180, c = Math.cos(t), s = Math.sin(t), c2 = cell / 2, px = [0, 0, 0, 0];
  for (let Y = 0; Y < cell; Y++)
    for (let X = 0; X < cell; X++) {
      let r = 0, g = 0, b = 0, a = 0;
      for (let j = 0; j < k; j++)
        for (let i = 0; i < k; i++) {
          const dx = (X + (i + 0.5) / k - c2) / scale, dy = (Y + (j + 0.5) / k - c2) / scale;
          // screen y points down: turning the hat counter-clockwise = sampling clockwise
          sample(img, pm, ax + dx * c - dy * s, ay + dx * s + dy * c, px);
          r += px[0]; g += px[1]; b += px[2]; a += px[3];
        }
      const o = (Y * cell + X) * 4, n = k * k;
      if (a > 0) { out.data[o] = r / a; out.data[o + 1] = g / a; out.data[o + 2] = b / a; }
      out.data[o + 3] = Math.round(a / n * 255);
    }
  return out;
}

// ---------------------------------------------------------------- colours
function medianCut(colours, n) {                              // colours: [[r,g,b,count], …] → n colours
  let boxes = [colours];
  while (boxes.length < n) {
    let best = -1, bestRange = 0, bestCh = 0;
    boxes.forEach((box, i) => {
      if (box.length < 2) return;
      for (let ch = 0; ch < 3; ch++) {
        let lo = 255, hi = 0;
        for (const c of box) { if (c[ch] < lo) lo = c[ch]; if (c[ch] > hi) hi = c[ch]; }
        if (hi - lo > bestRange) { bestRange = hi - lo; best = i; bestCh = ch; }
      }
    });
    if (best < 0) break;
    const box = boxes[best].slice().sort((p, q) => p[bestCh] - q[bestCh]);
    const total = box.reduce((s, c) => s + c[3], 0);
    let acc = 0, cut = 1;
    for (let i = 0; i < box.length - 1; i++) { acc += box[i][3]; if (acc >= total / 2) { cut = i + 1; break; } }
    boxes.splice(best, 1, box.slice(0, cut), box.slice(cut));
  }
  return boxes.map(box => {
    const t = box.reduce((s, c) => s + c[3], 0);
    return [0, 1, 2].map(ch => Math.round(box.reduce((s, c) => s + c[ch] * c[3], 0) / t));
  });
}
function lab(c) {                                             // sRGB → CIELAB (D65)
  const lin = v => (v /= 255) <= 0.04045 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4);
  const [r, g, b] = c.map(lin);
  const f = t => t > 0.008856 ? Math.cbrt(t) : 7.787 * t + 16 / 116;
  const fx = f((0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047), fy = f(0.2126 * r + 0.7152 * g + 0.0722 * b),
        fz = f((0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883);
  return [116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz)];
}
function nearestIn(palLab) {
  return c => {
    const L = lab(c);
    let best = 0, bd = Infinity;
    palLab.forEach((q, i) => { const d = (q[0] - L[0]) ** 2 + (q[1] - L[1]) ** 2 + (q[2] - L[2]) ** 2; if (d < bd) { bd = d; best = i; } });
    return best;
  };
}
// Frame → palette indices (-1 = transparent): alpha edge, own colours reduced to `colours`,
// outline, then nearest game colour.
function toIndices(frame, colours, outline, nearest) {
  const n = frame.w * frame.h, d = frame.data, opaque = new Uint8Array(n);
  const counts = new Map();
  for (let i = 0; i < n; i++)
    if (d[i * 4 + 3] >= 110) {
      opaque[i] = 1;
      const key = d[i * 4] << 16 | d[i * 4 + 1] << 8 | d[i * 4 + 2];
      counts.set(key, (counts.get(key) || 0) + 1);
    }
  const list = [...counts].map(([k, c]) => [k >> 16 & 255, k >> 8 & 255, k & 255, c]);
  const reduced = list.length > colours ? medianCut(list, colours) : list.map(c => c.slice(0, 3));
  const redLab = reduced.map(lab), toReduced = nearestIn(redLab), cache = new Map();
  const idx = new Int16Array(n).fill(-1);
  for (let i = 0; i < n; i++) {
    if (!opaque[i]) continue;
    const key = d[i * 4] << 16 | d[i * 4 + 1] << 8 | d[i * 4 + 2];
    if (!cache.has(key)) cache.set(key, nearest(reduced[toReduced([d[i * 4], d[i * 4 + 1], d[i * 4 + 2]])]));
    idx[i] = cache.get(key);
  }
  if (outline != null)
    for (let y = 0; y < frame.h; y++)
      for (let x = 0; x < frame.w; x++) {
        if (opaque[y * frame.w + x]) continue;
        let near = false;
        for (let j = -1; j <= 1 && !near; j++)
          for (let i = -1; i <= 1; i++) {
            const xx = x + i, yy = y + j;
            if (xx >= 0 && yy >= 0 && xx < frame.w && yy < frame.h && opaque[yy * frame.w + xx]) { near = true; break; }
          }
        if (near) idx[y * frame.w + x] = outline;
      }
  return idx;
}

// ---------------------------------------------------------------- the whole hat
// opts: {width, frames, colours, outline, flip, anchorX, anchorY (relative to the cropped picture: 0.5, 1 = bottom centre)}
// → {cell, frames: [Int16Array cell×cell, -1 = transparent], palette: [[r,g,b] …] (indices into it)}
function makeHat(img, opts, onProgress) {
  let src = cropAlpha(img);
  if (!src) throw new Error("the picture has no visible pixels (needs transparency around the hat)");
  if (opts.flip) src = flipVertical(src);
  const pal = GAME_PALETTE.concat(HAT_EXTRA), nearest = nearestIn(pal.map(lab));
  const outline = opts.outline ? nearest(OUTLINE) : null;
  // anchorY 1 = bottom pixel row (as before); scaled on (h − 1) so the slider moves without a jump at 0
  const ax = opts.anchorX * src.w, ay = opts.anchorY * (src.h - 1);
  const scale = opts.width / src.w;
  let reach = 0;
  for (const x of [0, src.w]) for (const y of [0, src.h]) reach = Math.max(reach, Math.hypot(ax - x, ay - y));
  const cell = Math.ceil(2 * reach * scale) + 4;
  const k = Math.max(2, Math.min(8, Math.round(1 / scale)));   // samples per game pixel and axis
  const pm = premultiplied(src), frames = [];
  for (let i = 0; i < opts.frames; i++) {
    frames.push(toIndices(renderFrame(src, pm, ax, ay, 360 * i / opts.frames, scale, cell, k), opts.colours, outline, nearest));
    if (onProgress) onProgress(i + 1, opts.frames);
  }
  return { cell, frames, palette: pal };
}

// ---------------------------------------------------------------- .spr (flat variant, see tools/waspr.py)
// Flat = not block-compressed: the game maps these pixels into its palette when it loads the sprite.
function writeSpr(hat) {
  const used = [...new Set(hat.frames.flatMap(f => [...f].filter(v => v >= 0)))].sort((a, b) => a - b);
  if (used.length > 127) throw new Error("too many colours");
  const sprIndex = new Map(used.map((v, i) => [v, i + 1]));    // 0 = transparent
  const cell = hat.cell, metas = [], pixels = [];
  for (const f of hat.frames) {
    let x1 = cell, y1 = cell, x2 = -1, y2 = -1;
    for (let y = 0; y < cell; y++) for (let x = 0; x < cell; x++)
      if (f[y * cell + x] >= 0) { if (x < x1) x1 = x; if (x > x2) x2 = x; if (y < y1) y1 = y; if (y > y2) y2 = y; }
    if (x2 < 0) { metas.push([pixels.length, 0, 0, 1, 1]); pixels.push(0); continue; }
    metas.push([pixels.length, x1, y1, x2 + 1, y2 + 1]);
    for (let y = y1; y <= y2; y++) for (let x = x1; x <= x2; x++) { const v = f[y * cell + x]; pixels.push(v < 0 ? 0 : sprIndex.get(v)); }
  }
  while (pixels.length % 4) pixels.push(0);                     // the game's remap works on whole dwords
  let head = 12 + 3 * used.length + 12;
  head += (4 - head % 4) % 4;
  const size = head + 12 * metas.length + pixels.length;
  const buf = new ArrayBuffer(size), v = new DataView(buf), b = new Uint8Array(buf);
  b.set([0x53, 0x50, 0x52, 0x1a]);                              // "SPR\x1a"
  v.setUint32(4, size, true);
  b[8] = 0x08; b[9] = 0x80;                                     // flags: flat sprite
  v.setUint16(10, used.length, true);
  let p = 12;
  for (const i of used) { b.set(hat.palette[i], p); p += 3; }
  v.setUint32(p, 0, true); v.setUint16(p + 4, 0, true);         // animation values: 0 for hats
  v.setUint16(p + 6, cell, true); v.setUint16(p + 8, cell, true); v.setUint16(p + 10, metas.length, true);
  p = head;
  for (const m of metas) {
    v.setUint32(p, m[0], true);
    for (let i = 1; i < 5; i++) v.setUint16(p + 2 + 2 * i, m[i], true);
    p += 12;
  }
  b.set(pixels, p);
  return b;
}

// ---------------------------------------------------------------- Worms Reloaded hats (user's own copy)
// Bundles/WormAddons.bdl is a XOM container. Each texture is a "CTNR" chunk: CTNR, 3 zero bytes, a
// packed id (7 bits per byte, high bit = more), then a header starting with width 64, height 64,
// 7 mipmap levels … – 61 bytes after that header the 64×64 RGBA pixels, stored upside down. The 144
// hats are the only textures with exactly this header; numbered in file order (same as
// tools/setup.py --reloaded, so the numbers match the project's notes).
function reloadedHats(bytes) {
  const HEAD = [0x40, 0, 0x40, 0, 7, 0, 2, 0, 7, 0, 1, 0], hats = [];
  for (let i = 0; i + 7 < bytes.length; i++) {
    if (bytes[i] !== 0x43 || bytes[i + 1] !== 0x54 || bytes[i + 2] !== 0x4E || bytes[i + 3] !== 0x52 ||
        bytes[i + 4] || bytes[i + 5] || bytes[i + 6]) continue;          // "CTNR\0\0\0"
    let j = i + 7;
    while (j < bytes.length && bytes[j] & 0x80) j++;
    j++;
    if (!HEAD.every((b, k) => bytes[j + k] === b)) continue;
    const s = j + HEAD.length + 61;
    if (s + 64 * 64 * 4 > bytes.length) break;
    const data = new Uint8ClampedArray(64 * 64 * 4);
    for (let y = 0; y < 64; y++) data.set(bytes.subarray(s + (63 - y) * 256, s + (64 - y) * 256), y * 256);
    hats.push({ w: 64, h: 64, data });
  }
  return hats;
}

if (typeof module !== "undefined") module.exports = { makeHat, writeSpr, cropAlpha, reloadedHats };
