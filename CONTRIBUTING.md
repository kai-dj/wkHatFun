# Contributing

Thanks for helping! wkHatFun is an **alpha**: formats and tools may still change. Small, focused
contributions are easiest to take in.

## Hat lines (where a hat sits)

**Editor: [kai.dj/worms/hateditor](https://kai.dj/worms/hateditor/)** – runs in your browser. On
the first start it asks for `DATA\Gfx\Gfx.dir` from your own Worms Armageddon folder: the worm
graphics are Team17's, so they are read from your copy and never uploaded.

1. **Claim a family first**: comment on [issue #1 "Claim a family"](https://github.com/kai-dj/wkHatFun/issues/1)
   with the family name (e.g. `wbanbakd`), so two people don't do the same work. Green families can
   be claimed too, to *improve* them – green only means "good enough for the beta".
2. Families are sorted by how often they appear in real games – red rows still use automatic
   lines. The keys are listed on the right; hover over things for hints. The editor starts in
   **easy** mode (move points, copy from the neighbour frames, confirm); **full** (switch at the
   top) adds keyframes + interpolation, smoothing and per-sprite exceptions.
3. **Judge in motion, not frame by frame.** Worm animations are hand-drawn: heads squash, stretch
   and wobble. A hat that follows every pixel of that looks jittery; one that ignores it looks
   glued on. Watch the preview with a few different hats and go by feel. Sometimes the line
   deliberately does *not* follow the head (the drill's wobbling hard hat, for example).
4. Mark a frame green (Enter) only when it looks good to you in the animation.
5. **"export my changes"** writes a small file with only the families you changed. Attach it to a
   GitHub issue ("Hat lines: wbanbakd, wbanlnkd") or a pull request. Your name goes into the
   family's `by` list.

Your work is kept in your browser only – use **save anchors.json** now and then as a backup.

Conflicts (two people changed the same family) are never merged automatically: both versions get
compared in the editor and the one that feels better wins.

## Hats

Easiest: the **[hat maker](https://kai.dj/worms/hatmaker/)**, or the tools in `tools/` (README →
Making hats). For the standard set: your own work only (no traced or ripped graphics), under
CC BY 4.0 – add yourself to `hats/LICENSE.md`.

## Code

Issues and pull requests on GitHub. Please keep changes small and explain *why*. The DLL hooks
W:A 3.8.1; addresses and patterns are documented in the code.

I answer at my own pace – this is a hobby project.
