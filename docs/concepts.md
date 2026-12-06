# Concepts – the ideas behind wkHatFun

This page explains the terms and ideas used in the code and the other docs, for people who want to
understand how a 1999 game can get new features without its source code. Each section names the
files where the idea is used, so you can read the real thing next.

## The big picture

```
your Gfx.dir ──► tools/export_editor.py ──► editor/ (sprite sheets + automatic lines)
                                               │  you place hat lines by hand
                                               ▼
                                          anchors.json ──► tools/export_anchors.py ──► anchors.txt ─┐
hat image ──► tools/hatgen.py ──► sheet ──► tools/hat2spr.py ──► hats/<hat>/<hat>.spr ─────────────┤
                                                                                                    ▼
                                         WA.exe + wkHatFun.dll: whenever a worm is drawn, draw its hat
```

Everything slow or fiddly (image processing, colour matching, finding the hat position) happens
*offline* in Python. The DLL that runs inside the game only looks things up in prepared tables.

## WormKit modules

W:A 3.8 loads every `wk*.dll` next to `WA.exe` at startup if *Load WormKit modules* is on. A DLL is
a Windows library; once loaded it runs inside the game's process and can read and change the game's
memory. That's the whole "modding API": there is none, so a module has to find the game's
functions itself and change how they behave. → `dll/src/dllmain.cpp`

## Hooking

A *hook* redirects a game function to your own code. [MinHook](https://github.com/TsudaKageyu/minhook)
overwrites the first bytes of the game function with a jump to your *detour*, and builds a
*trampoline*: the overwritten bytes plus a jump back, so your detour can still call the original.
Typical detour: do something before, call the original, do something after. wkHatFun hooks the
sprite drawing function: after the game queues a worm sprite, the detour queues the hat sprite.
→ `dll/src/hooks.cpp` (`installHooks`)

## Byte patterns (signatures)

Where is the drawing function? Its address can change between game versions, so modules search for
it instead: a *byte pattern* is a piece of the function's machine code that occurs only once in
`WA.exe`, with wildcards (`?`) for bytes that change (addresses, offsets). Scanning the loaded
`WA.exe` image for that pattern gives the address. Other WormKit authors published patterns for the
functions wkHatFun needs; that saves a lot of reverse engineering. → `dll/src/scan.cpp`

To find such functions in the first place you use a disassembler/decompiler like Ghidra: it turns
machine code back into readable (if nameless) pseudo-C, and you work out what each function does.

## Calling conventions

Machine code doesn't know about "parameters". A *calling convention* is the agreement where
arguments go (stack or registers) and who cleans up the stack. Compilers generate this
automatically for the standard conventions (`__stdcall`, `__thiscall` …). W:A's own code, though,
was compiled with optimisations that pass some arguments in registers no standard convention uses
(e.g. `DrawSpriteLocal` gets `y` in `EAX`). To hook such functions you need a few lines of
assembly (*thunks*) that move the registers into normal parameters and back.
→ the `asm(...)` blocks in `dll/src/hooks.cpp`

## Objects and vtables

W:A is written in C++. A C++ object with virtual functions starts with a pointer to its class's
*vtable*, a table of function addresses. Every worm is a `CTaskWorm` object; its vtable entry 2 is
its message handler. Hooking that entry tells wkHatFun which worm is being drawn right now and,
through the worm's parent object (its team), which team it belongs to.

## Fixed point (16.16)

W:A's game logic runs almost entirely on integers: floating point can give slightly different
results on different CPUs and compilers, and online games must compute exactly the same thing on
every PC. (A few spots do use the FPU, e.g. a square root in the physics, under carefully fixed FPU
settings; a module must never change those.) Positions are
32-bit integers where the upper 16 bits are whole pixels and the lower 16 bits the fraction:
`0x00018000` = 1.5 px. Animation progress uses the same idea (0 … 0xFFFF = start … end).

## Why hats can't desync a game

W:A's online play and replays are *deterministic lockstep*: every PC runs the same simulation from
the same inputs; only inputs are sent. If one PC's simulation differs, the game *desyncs*. Drawing is
separate from the simulation, and wkHatFun only adds to the drawing. It never changes game state,
so it can't cause a desync, and others don't need it.

## Sprites, frames, animations

A *sprite* (`.spr`) is a set of equally sized *frames*; an animation plays them in order. W:A has
574 worm sprites, one for every action and weapon, most of them in three slope variants (flat,
`u` up, `d` down). Which frame is shown comes from the animation progress, and each sprite says whether it
loops, holds its last frame, or plays forward and back (ping-pong). The hat has to use exactly the
same frame choice, or it drifts out of step. → `tools/waspr.py`, docs/how-it-works.md

## 8-bit palettes

W:A draws into an 8-bit screen: each pixel is an index into a palette of 256 colours, shared by
everything on screen. The sprite part of that palette has 110 slots and 105 are taken by the game,
so a hat can't bring its own colours freely. `hat2spr.py` therefore maps every hat colour to the
nearest *existing* palette colour. "Nearest" is measured in **CIELAB**, a colour space built so
that equal distances look roughly equally different to the eye (ΔE). Plain RGB distance turned an
olive helmet purple. → `tools/hat2spr.py`, `hats/palette-sprites-3.8.1.txt`

## Quantisation and posterisation

*Quantisation* reduces an image to a few colours; *posterisation* is the visible result: flat colour
areas instead of smooth gradients. W:A's sprites are drawn that way (cel style with a dark outline),
so hats generated large and then quantised to a handful of palette colours fit the look.
→ `tools/hatgen.py`

## Hat lines

The *hat line* (or brow line) is a short line on each worm frame where the hat brim rests: two
points, L on the face side and R on the back. Its centre gives the position, its angle the hat's
rotation, its length the head width. The hat sheet holds the hat pre-rotated in 32 steps, and the
DLL picks the step closest to the line's angle. A worm sprite faces left; when the game mirrors it,
the hat is mirrored too.

## Animation families

Many sprites move the worm's body identically and differ only in the weapon it holds. They form an
*animation family* and share one set of hat lines, so a line is placed once instead of up to 22
times. Some members play the family backwards ("put weapon away" = "take it out" reversed).
`tools/families.py` finds families by comparing the worm's own pixels frame by frame.

## Hand-made data and automatic suggestions

Automatic detection (`tools/brows.py`: find the top of the head, go down 4 px) is right for most
upright frames and wrong for many others. The editor shows the suggestion; a human corrects it;
interpolation fills the frames between two corrected ones. The automatic method was *calibrated*
against frames marked by hand (median error 0.6 px), and its weak spots are where the hand work
went. That split, a tool for the boring 80 % and a person for the rest, runs through the whole project.
