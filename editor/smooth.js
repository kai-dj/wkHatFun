// wkHatFun editor – smoothing of a family's hat lines and copying lines from sibling families.
//
// A line is described by four parameters per frame: centre x/y, angle t (ccw, degrees), width w.
// Smoothing solves per parameter a small least-squares problem:
//   Σ a_k (x_k − v_k)²                      stay close to the given line (aik's lines weigh most)
// + Σ β_k (x_{k+1} − x_k − d_k)²            follow the tracked head motion d_k from frame k to k+1
// + γ Σ (x_{k+1} − 2 x_k + x_{k−1})²        no kinks
// Head tracking (tools/motion.py) is reliable for shifts and for "this is the same drawing"
// (score ≥ SAME), not for the angle of redrawn, turning heads – so the angle only follows the
// tracking where the drawing is (nearly) identical, otherwise it is just smoothed.
"use strict";
(function (root) {
  const SAME = 0.9, USABLE = 0.7;
  const WEIGHT = { aik: 1, auto: 0.5, doubtful: 0.1 };
  const PARAMS = {
    //       β (usable motion) β (same drawing)  β (no motion)   γ
    mx: { move: 4, same: 8, none: 0.3, curve: 0 },
    my: { move: 4, same: 8, none: 0.3, curve: 0 },
    t:  { move: 0, same: 8, none: 0,   curve: 2 },
    w:  { move: 1, same: 4, none: 1,   curve: 2 },
  };

  function toParams(l) {
    return { mx: (l[0] + l[2]) / 2, my: (l[1] + l[3]) / 2,
             t: Math.atan2(-(l[3] - l[1]), l[2] - l[0]) * 180 / Math.PI, w: Math.hypot(l[2] - l[0], l[3] - l[1]) };
  }
  function fromParams(p) {
    const r = p.t * Math.PI / 180, h = p.w / 2, vx = Math.cos(r), vy = -Math.sin(r);
    return [p.mx - h * vx, p.my - h * vy, p.mx + h * vx, p.my + h * vy].map(v => Math.round(v * 10) / 10);
  }
  // dense solve of the (small, symmetric positive definite) normal equations
  function solve(A, b) {
    const n = b.length;
    for (let i = 0; i < n; i++) {
      let p = i;
      for (let r = i + 1; r < n; r++) if (Math.abs(A[r][i]) > Math.abs(A[p][i])) p = r;
      [A[i], A[p]] = [A[p], A[i]]; [b[i], b[p]] = [b[p], b[i]];
      for (let r = i + 1; r < n; r++) {
        const f = A[r][i] / A[i][i];
        if (!f) continue;
        for (let c = i; c < n; c++) A[r][c] -= f * A[i][c];
        b[r] -= f * b[i];
      }
    }
    const x = new Array(n).fill(0);
    for (let i = n - 1; i >= 0; i--) {
      let s = b[i];
      for (let c = i + 1; c < n; c++) s -= A[i][c] * x[c];
      x[i] = s / A[i][i];
    }
    return x;
  }
  function smooth1(v, a, beta, d, gamma) {
    const n = v.length, A = Array.from({ length: n }, () => new Array(n).fill(0)), b = v.map((x, k) => a[k] * x);
    for (let k = 0; k < n; k++) A[k][k] += a[k];
    for (let k = 0; k + 1 < n; k++) {            // β (x_{k+1} − x_k − d)²
      const w = beta[k];
      A[k][k] += w; A[k + 1][k + 1] += w; A[k][k + 1] -= w; A[k + 1][k] -= w;
      b[k] -= w * d[k]; b[k + 1] += w * d[k];
    }
    for (let k = 1; k + 1 < n; k++) {            // γ (x_{k−1} − 2x_k + x_{k+1})²
      const c = [k - 1, k, k + 1], f = [1, -2, 1];
      for (let i = 0; i < 3; i++) for (let j = 0; j < 3; j++) A[c[i]][c[j]] += gamma * f[i] * f[j];
    }
    return solve(A, b);
  }
  // lines: [{line, kind: "aik" | "auto" | "doubtful"}] per family frame; motion: [[dx, dy, dt, score]] per step
  function smoothFamily(lines, motion) {
    const n = lines.length;
    if (n < 3) return lines.map(e => e.line.slice());
    const P = lines.map(e => toParams(e.line));
    for (let k = 1; k < n; k++) {                // unwrap angles
      while (P[k].t - P[k - 1].t > 180) P[k].t -= 360;
      while (P[k].t - P[k - 1].t < -180) P[k].t += 360;
    }
    const a = lines.map(e => WEIGHT[e.kind]);
    const out = P.map(() => ({}));
    for (const [key, cfg] of Object.entries(PARAMS)) {
      const beta = [], d = [];
      for (let k = 0; k + 1 < n; k++) {
        const [dx, dy, dt, score] = (motion && motion[k]) || [0, 0, 0, 0];
        const step = { mx: dx, my: dy, t: dt, w: 0 }[key];
        if (score >= SAME) { beta.push(cfg.same); d.push(step); }
        else if (score >= USABLE && cfg.move) { beta.push(cfg.move * score); d.push(step); }
        else { beta.push(cfg.none); d.push(0); }
      }
      const x = smooth1(P.map(p => p[key]), a, beta, d, cfg.curve);
      x.forEach((v, k) => { out[k][key] = v; });
    }
    return out.map(fromParams);
  }
  // line of sibling frame k moved onto this family's frame (m = [k, dx, dy, dt, score])
  function fromSibling(line, m) {
    const p = toParams(line);
    if (m[4] >= USABLE) { p.mx += m[1]; p.my += m[2]; p.t += m[3]; }
    return fromParams(p);
  }
  const maxShift = (a, b) => Math.max(...a.map((v, i) => Math.abs(v - b[i])));
  const api = { smoothFamily, fromSibling, maxShift, toParams, fromParams, SAME, USABLE };
  if (typeof module !== "undefined") module.exports = api; else root.WKSmooth = api;
})(this);
