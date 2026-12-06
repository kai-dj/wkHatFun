# wkHatFun – hats for Worms Armageddon

> [!WARNING]
> **Alpha – not finished.** This is a work-in-progress snapshot, published early so others can
> look, try and help. Expect hats in the wrong place on some animations, hats drawn in front of
> things they should be behind, rough edges in the tools, and breaking changes in the file formats.
> What works and what doesn't: **[STATUS.md](STATUS.md)**.

A WormKit module for **Worms Armageddon 3.8.1** that puts hats on worms, like Worms Reloaded did,
but in W:A's own pixel style. It is purely cosmetic and only draws locally, so it can't desync
games and also works in replays. Other players see your hats only if they run the module with the
same hat assignment.

![The ten hats of the alpha](docs/hats.png)

The game's own sprites work as hats too – here the helmeted sheep from the Sheep Launcher in a replay:

![Sheep hats in a replay](docs/sheep-hat.gif)

**Make your own hat in the browser:** **[kai.dj/worms/hatmaker](https://kai.dj/worms/hatmaker/)** –
drop in a picture, get a hat sprite (`.spr`) plus the lines for the ini files. Alpha as well; it runs
completely in your browser, nothing is uploaded. Its source is in [`hatmaker/`](hatmaker/).

*Why?* In Worms Reloaded my worms wore the olive "Tommy" helmet and looked exactly like little
mushrooms, and the team names only made sense with them. W:A never had hats. Now it does.

## What's in here

| path | content |
|---|---|
| `dll/` | the WormKit module (C++, mingw-w64 + MinHook) |
| `anchors.txt` | **hat lines** for every worm sprite frame, read by the DLL (generated from `anchors.json`) |
| `anchors.json` | editor file: hand-placed hat lines per animation family |
| `masks.txt` | pixel masks of the game's own headwear (experimental `HideHeadwear`) |
| `hatmaker/` | the web hat maker (plain HTML + JavaScript, same steps as `hatgen.py` + `hat2spr.py`) |
| `config/` | `wkHatFun.ini` (settings + hat catalogue), example team assignment |
| `hats/` | the hats that ship (mushroom helmet, top hats, bobble hats, pirate hat, crown, wizard hat, calibration hat), hat palettes |
| `editor/` | browser-based hat-line editor (needs a one-time export from your game files, see below) |
| `tools/` | Python tools: W:A `.dir`/`.spr` readers and writer, hat generator, editor export, anchor export |
| `docs/` | [concepts explained](docs/concepts.md) · [how it works](docs/how-it-works.md) (hooks, formats, palette findings) |

**No game files are included.** The DLL reads the game's own sprites at runtime (sheep and missile
hats); for the tools, `tools/setup.py` copies what they need from your installation into the
git-ignored `game/` folder, the usual way for mod and decompilation projects.

## Installing (Windows or Wine/Proton)

Requires W:A **3.8.1** (CD or Steam) with WormKit support (*Options → Advanced → Load WormKit modules*).

```
Worms Armageddon\
├── wkHatFun.dll
├── wkHatFun.ini                      from config\ – settings + hat catalogue
├── wkHatFun\
│   ├── anchors.txt
│   ├── masks.txt
│   └── hats\<hat>\<hat>.spr          one folder per hat (only the .spr files are needed)
└── User\Teams\wkHatFun-hats.ini      who wears which hat (see config\wkHatFun-hats.example.ini)
```

Without `wkHatFun-hats.ini` no worm wears a hat (`[Default] Hat=none`); assign hats per team or
worm there, or set a default hat for everyone in `wkHatFun.ini`. After a game,
`wkHatFun\log\known-teams.txt` lists the exact team and worm names for the assignment file.
Hats on/off while playing: **Ctrl+H** (change it with `ToggleKey=` in `wkHatFun.ini`; `HatsEnabled=0` starts with hats off).

A prebuilt `wkHatFun.dll` is attached to the GitHub releases.

## Building

Needs `i686-w64-mingw32-g++` (mingw-w64) and MinHook:

```sh
git clone https://github.com/TsudaKageyu/minhook third_party/minhook
dll/build.sh                 # → dll/build/wkHatFun.dll
```

`MINHOOK_DIR=/path/to/minhook dll/build.sh` uses another checkout.

## Editing hat lines

The *hat line* is a short line along the worm's brow; the hat sits on it, turns with it and is
mirrored with the worm.

> [!NOTE]
> **Hats can jitter**, even on animations whose lines were placed by hand with care. Placing a line
> on thousands of frames, pixel by pixel, is slow and tedious work, and even the most worked-on
> animations are still a bit rough in places. A smoothing pass is planned; corrections are welcome. Lines are set per **animation family** (sprites that share their frames'
head positions, e.g. all "get weapon" animations), with interpolation and copy tools in the editor.

```sh
pip install pillow numpy
# one-time setup: copy Gfx.dir from your W:A folder into game/ and export the worm sprites
# as editor sheets (~15 min, head tracking). Nothing of it is committed (.gitignore).
python3 tools/setup.py "/path/to/Worms Armageddon" --editor
# open editor/index.html in a browser, load anchors.json, edit, save
python3 tools/export_anchors.py editor/data.js anchors.json anchors.txt
```

The editor is keyboard-driven; the key list is shown in the editor itself.

## Making hats

The easy way: the **[web hat maker](https://kai.dj/worms/hatmaker/)** (or open `hatmaker/index.html`
from a local web server). The command-line tools below do the same with more options:

```sh
# image (PNG with alpha, any size) → 32 rotation frames at W:A pixel size, with outline
python3 tools/hatgen.py my-hat.png hats/my-hat --outline --width 20
# pixel art drawn on a worm frame instead (no smoothing): tools/pixelhat.py
# sheet → W:A sprite using only the game's palette (--extra N: up to N extra colours)
python3 tools/hat2spr.py hats/my-hat        # → hats/my-hat/my-hat.spr + my-hat_ingame.png preview
```

Then add a `[Hat:my-hat]` section to `wkHatFun.ini` (copy `calibration`). Usage and options are
in each tool's header comment.

W:A draws in 8-bit with one shared palette, and only about 5 sprite colour slots are free, so hats are
mapped to the game's own colours (`hats/palette-sprites-3.8.1.txt`). Pixel art drawn with that
palette looks best.

The scripts in `hats/source/` (bobble hat, black top hat, pirate hat, crown, wizard hat) show the whole path from scratch: plain shapes
drawn large in palette colours, then `hatgen.py` and `hat2spr.py`.

### Hats from Worms Reloaded (if you own it)

Worms Reloaded has 144 hats. If it's installed, `setup.py` can extract them from *your* copy:

```sh
python3 tools/setup.py --reloaded ["/path/to/Worms Reloaded"]   # → game/reloaded-hats/hat_000.png … + _all_hats.png
python3 tools/hatgen.py game/reloaded-hats/hat_030.png hats/my-helmet --outline --width 26 --name my-helmet
python3 tools/hat2spr.py hats/my-helmet
```

`_all_hats.png` shows all of them with their numbers. These are Team17's graphics: fine for your own
game, but please don't commit, share or upload them (or hats made from them).

### Not only the shipped hats

The ten hats in the alpha are a starter set, not the limit: any hat you make (your own art, or one
from your own Reloaded copy) works the same way. A network sync is planned for later, so other
players see your hats without installing them – see STATUS.md.

**Wanted: hat art.** More hats are very welcome. Please contribute only your own work, under
CC BY 4.0.

## Learning from this project

wkHatFun is meant to be fun, and also something to learn from: how a game is extended without its
source code (hooking, byte patterns, calling conventions), how 8-bit palettes and sprite formats
work, how hand-made data and automatic tools work together. [docs/concepts.md](docs/concepts.md)
explains the terms; the tools' header comments explain their approach. If something is unclear,
open an issue: that's a documentation bug.

## Fair play

Hats are cosmetic, but a big hat can hide a mine or the health label sitting on a worm's head.
Use them in fun games, not in league or high-score games.

## Licence & credits

- Code: [MIT](LICENSE). Hat graphics in `hats/`: [CC BY 4.0](hats/LICENSE.md).
- Byte patterns for some hooked game functions come from **wkTerrainSync**, **wkRealTime** and
  **wkJellyWorm** by rm-rf-worms (nizikawa), WTFPL. Thank you!
- [MinHook](https://github.com/TsudaKageyu/minhook) © Tsuda Kageyu, BSD-2-Clause, see [THIRD_PARTY.md](THIRD_PARTY.md).
- Worms Armageddon © Team17. This is an unofficial fan project and is not affiliated with Team17.
- Written with AI assistance (Claude). [STATUS.md](STATUS.md#who-made-what) lists which parts are
  handmade, which were checked by hand, and which are AI output that hasn't been reviewed in detail yet.
