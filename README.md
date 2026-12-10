# wkHatFun – hats for Worms Armageddon

> [!WARNING]
> **Alpha – not finished.** This is a work-in-progress snapshot, published early so others can
> look, try and help. Expect hats in the wrong place on some animations, hats drawn in front of
> things they should be behind, rough edges in the tools, and breaking changes in the file formats.
> What works and what doesn't: **[STATUS.md](STATUS.md)**.

A WormKit module for **Worms Armageddon 3.8.1** that puts hats on worms, like Worms Reloaded did,
but in W:A's own pixel style. It is purely cosmetic and only draws locally, so it can't desync
games and also works in replays. Other players see your hats if they run wkHatFun too: the **hat
sync** sends your team hats – including hats you made yourself – to everyone in the game room.

![The eleven hats that ship with wkHatFun](docs/hat.png)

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
├── wkHatFun.ini                      from config\ – settings, hat catalogue, who wears which hat
├── wkHatFun\
│   ├── anchors.txt
│   ├── masks.txt
│   └── hats\<hat>\<hat>.spr          one folder per hat (only the .spr files are needed)
```

Nothing goes anywhere else in the game folder. Who wears which hat is set at the end of
`wkHatFun.ini`, one section per team (name exactly as in the game):

```ini
[Team:My Team]
Hat=bobble-hat
Worm.Boggy B=black-top-hat     ; exception for one worm

[Team:Team 17 @ SomeNick]      ; only SomeNick's "Team 17" (online games)
Hat=crown
```

Without any `[Team:…]` section no worm wears a hat (`[Default] Hat=none`) – or set a default hat
for everyone there. After a game, `wkHatFun\log\known-teams.txt` lists the exact team and worm
names as ready-to-copy sections (online with `@ <nick>`). Up to 0.2.0 the assignments lived in
`User\Teams\wkHatFun-hats.ini`; that file is still read (see [CHANGELOG](CHANGELOG.md)).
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

**In the browser: [kai.dj/worms/hateditor](https://kai.dj/worms/hateditor/)** (alpha – it reads the worm
graphics from your own `Gfx.dir`, nothing is uploaded). Contributions welcome: see
[CONTRIBUTING.md](CONTRIBUTING.md). It also runs locally: `tools/setup.py --editor`, then open
`editor/index.html` through a local web server.

The *hat line* is a short line along the worm's brow; the hat sits on it, turns with it and is
mirrored with the worm.

> [!NOTE]
> **Hats can jitter**, even on animations whose lines were placed by hand with care. Placing a line
> on thousands of frames, pixel by pixel, is slow and tedious work, and even the most worked-on
> animations are still a bit rough in places. Partly that is a matter of taste: worm animations are
> hand-drawn, heads squash and wobble, and where a hat "should" sit is often ambiguous. Corrections are welcome. Lines are set per **animation family** (sprites that share their frames'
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

That's it: every folder in `wkHatFun\hats\` with a sprite is a hat, named like the folder (since
0.4.0 – no `[Hat:…]` section needed). Usage and options are in each tool's header comment.

### The hat folder

```
wkHatFun\hats\my-hat\
    my-hat.spr        the sprite (32 rotation steps)
    hat.ini           optional – every key in it is optional
    anything else     previews, the source picture … – ignored
```

`hat.ini` (the web hat maker writes one):

```ini
[Hat]
Format=1                  ; layout version
Name=my-hat               ; display name
Author=you
License=CC-BY-4.0
Description=what it is
Share=1                   ; 0 = keep it to yourself, the hat sync never sends it
OffsetX=0                 ; nudge in game pixels: forward (the way the worm looks) …
OffsetY=0                 ; … and up – both turn with the head; decimals are fine
;LabelLift=8              ; move the worm's name/health labels up 8 px (default: automatic)
;Sprite=other-name.spr    ; if the sprite isn't called like the folder
;BaseFrame=0              ; upright frame / turning direction: the hat maker's defaults
;Direction=-1

[Build]                   ; how the sprite was made – ignored by wkHatFun
```

The point the hat turns around (the pivot) is part of the sprite: the hat maker's *Up / down* and
*Forward / back* sliders set it. `OffsetX`/`OffsetY` shift the whole hat on top of that – handy for
fine-tuning without making the sprite again, and for hats made from the game's own sprites.

Labels: worms with a hat get their name, team, health and jetpack-fuel labels moved up so the hat
doesn't cover them – once per hat, from its height on the standing worm (the labels don't follow the
worm's animation, so they don't bob either). Very tall hats are capped (`MaxLabelLift=` in
`[General]`, default 12 px) – a plunger would otherwise push the labels far away. `LabelLift=` in
the hat's `hat.ini` sets the distance by hand (0 = leave the labels where they are).

A `[Hat:my-hat]` section in `wkHatFun.ini` overrides single keys on your screen only (e.g.
`OffsetY=2`). The game-sprite hats (`sheep`, `missile`) are such sections, with `Sprite=` naming
the game's file.

W:A draws in 8-bit with one shared palette, and only about 5 sprite colour slots are free, so hats are
mapped to the game's own colours (`hats/palette-sprites-3.8.1.txt`). Pixel art drawn with that
palette looks best.

The scripts in `hats/source/` (bobble hat, black top hat, pirate hat, crown, wizard hat) show the whole path from scratch: plain shapes
drawn large in palette colours, then `hatgen.py` and `hat2spr.py`.

### Hats from Worms Reloaded (if you own it)

Worms Reloaded has 144 hats. If it's installed, the **web hat maker** reads them from *your* copy
(*Load its 144 hats* → pick `Bundles\WormAddons.bdl`, nothing is uploaded) – click one, adjust, download.
Its `hat.ini` gets `Share=0`, so the hat sync doesn't send Team17's graphics to others.
On the command line, `setup.py` does the same:

```sh
python3 tools/setup.py --reloaded ["/path/to/Worms Reloaded"]   # → game/reloaded-hats/hat_000.png … + _all_hats.png
python3 tools/hatgen.py game/reloaded-hats/hat_030.png hats/my-helmet --outline --width 26 --name my-helmet
python3 tools/hat2spr.py hats/my-helmet
```

`_all_hats.png` shows all of them with their numbers. These are Team17's graphics: fine for your own
game, but please don't commit, share or upload them (or hats made from them).

### Not only the shipped hats

The eleven shipped hats are a starter set, not the limit: any hat you make (your own art, or one
from your own Reloaded copy) works the same way, and the hat sync shows it to the other players.

## Hat sync

When you play online (WormNET or Direct IP) and the others run wkHatFun too, everybody sees
everybody's hats – nothing to set up:

- In the game room, the host's wkHatFun greets every player a few seconds after they join. Each side
  tells the others which of their teams wear which hat, and sends the hat files the others don't
  have yet. You'll see **"hats synced with …"** in the lobby chat.
- Received hat files are checked (size, checksum, sprite header) and kept in `wkHatFun\sync\`, named
  by their checksum. A hat both sides have already is recognised and not sent again.
- **Your own `[Team:…]` sections always win** on your screen: what others send only fills teams
  you haven't listed yourself.
- `Share=0` in a hat's `hat.ini` (or its `[Hat:…]` section) keeps it private; `[Sync] Enabled=0` turns the sync off.
- **Hats you don't want to see**: chat commands, only you see them and nothing is sent.
  `/hat` during a match lists the hats of the teams that are really in the game, numbered; in the
  game room (and with `/hats [page]` anywhere) everything the others sent for their teams.
  `/hat block 3` hides that hat file for good, whoever sends it (it isn't even downloaded);
  `/hat block @3` hides every hat of the player in line 3 (`@nick` works too). `/hat blocked` and `/hat unblock <number>|@3|@nick|all` undo it. The list is kept in
  `wkHatFun\blocked.txt`. In `wkHatFun.ini`, `[Player:<nick>]` with `Hat=<hat>` (or `none`) sets
  what all teams of one player wear on your screen.
- If someone in the room has a **newer wkHatFun**, the lobby chat tells you, with a link to the
  [changes](CHANGELOG.md).
- Nothing is sent during a match, and players without wkHatFun never get a packet from it.

Two players with a team of the same name: since 0.3.0 wkHatFun reads in the game which player owns
which team, so each one gets its owner's hats (*new, not yet tested over the internet*). For your
own choice per player use `[Team:<team> @ <nick>]`.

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
- [MinHook](https://github.com/TsudaKageyu/minhook) © Tsuda Kageyu, BSD-2-Clause, and
  [JSON for Modern C++](https://github.com/nlohmann/json) © Niels Lohmann, MIT – see [THIRD_PARTY.md](THIRD_PARTY.md).
- The hat sync waits a few seconds before greeting a new player because **WormForge** found out that
  W:A drops players who get unknown packets while they are still joining. Thanks!
- Worms Armageddon © Team17. This is an unofficial fan project and is not affiliated with Team17.
- Written with AI assistance (Claude). [STATUS.md](STATUS.md#who-made-what) lists which parts are
  handmade, which were checked by hand, and which are AI output that hasn't been reviewed in detail yet.
