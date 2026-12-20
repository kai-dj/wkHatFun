# Status – alpha (0.5.3-alpha)

Short version: hats are drawn on worms in game, follow the worm through most animations, and can be
assigned per team and per worm; other wkHatFun players in the lobby see your hats (hat sync). The hat *positions* are hand-placed for every worm animation (since 0.5.0: all 9,425 frames).
Eleven hats ship. Layering and masks are still missing.

Tested only with W:A **3.8.1 (CD and Steam) under Wine/Proton on Linux**. Native Windows has not been
tested yet; feedback there is very welcome.

## Works

- Hats on all 574 worm sprites (9,425 frames), rotated and mirrored with the worm, including spinning
  animations (backflip, roll, flying).
- Frame selection like the game (loop / hold last frame / ping-pong) – the hat stays in step.
- Hats per team and per worm name (`[Team:…]` in `wkHatFun.ini`, optionally per player: `@ <nick>`),
  default hat for everyone else.
- Any game sprite with rotation frames can be a hat (sheep, homing missile …).
- Own hat sprites: `.png` → rotation sheet → `.spr` in the game palette. Since 0.4.0 every folder in
  `wkHatFun\hats\` is a hat (optional `hat.ini`: author, description, offsets …).
- Hat-line editor with animation families, interpolation, smoothing, copy between slope variants.
- Purely local and cosmetic: no desync, works online and in replays.
- **Hat sync** in the lobby (since 0.2.0): team hats and hat files go to the other wkHatFun players;
  tested with two games on one machine (Direct IP), not yet over the internet. Version notice when
  someone has a newer wkHatFun. Since 0.5.2 it starts right after joining (also for spectators),
  shows a progress bar over the player's name and was tested over a deliberately bad connection.
- **Web hat maker** ([kai.dj/worms/hatmaker](https://kai.dj/worms/hatmaker/), source in `hatmaker/`): picture → hat folder (zip).

## Still open

**Before the beta**

- [x] **Per-player rules and a block list** (0.4.0): `[Player:<nick>]`, lobby command `/hat block`
      (hat file or player), in the game room and during a match. Block file tested; the commands not yet in a real network game.
- [ ] Wildcards in team names.

- [x] **Hat lines for all sprites** (0.5.0): the last 129 sprites (axes, bows, cow, bungee, fire punch,
      kamikaze, …) were set by hand too.
- [ ] **Hats jitter in places** – even where the lines were placed by hand with care. It is tedious
      pixel work over thousands of frames, and even the most worked-on animations are still rough in
      places. To do: sub-pixel points, smoothing, a second pass, `SnapToPixel=0/1` compared in game.
- [ ] **Pose flags are not set anywhere**: visibility (in front / behind / hidden) and view (side /
      front / back) are all at their defaults. So the hat is drawn *over* the parachute canopy, worms
      turning away still show the hat from the side, etc. This is expected for now.
- [ ] **Masks** for things that should cover the hat: hand, petrol bomb, white flag, welding mask, sheep
      launcher … (first proof of concept planned only for the most visible cases).
- [x] **Hotkey** to toggle hats in game: Ctrl+H (`ToggleKey=` in the ini).
- [x] **Labels above hats** (0.5.1): name, team, health and jetpack-fuel labels move up by a fixed
      amount per hat (capped at 12 px, `LabelLift=` per hat in `hat.ini`). Very tall hats still
      touch them a little – on purpose, so labels don't float far above the worm.
- [ ] **More hats.** Eleven ship (mushroom helmet, black / purple / party top hat, red and green bobble
      hat, pirate hat, crown, wizard hat, tin foil hat, calibration). Contributions welcome.
- [ ] **Hat sync over the internet**: only tested between two games on one machine so far.
- [ ] Same team name for two players: the sync can't tell their teams apart in game yet (it warns
      in the lobby). Idea: find which machine owns which team.
- [ ] Tidy up the tools and document the editor properly.
- [ ] Native Windows test, prebuilt release zip with install notes.

**Open question: the 5 free palette slots**

W:A's sprite palette has 110 slots. In every game we measured (87 replays, all kinds of schemes and
maps) 105 were used and the same 5 stayed free from loading until the end. wkHatFun currently takes
2 of them for the purple top hats (`HatColourSlots=2`); every other hat colour is mapped to the
nearest colour the game already has.

- Are these 5 slots really never needed by the game (some sprite loaded later, special effects,
  missions, other WormKits)? If not, a sprite that needs them would come out white.
- If they are safe to use, hats could fill the palette's gaps: purple (only 4 shades), cyan
  (3 shades), mid olive (none).

If you know W:A's renderer: answers in the TUS thread or an issue are very welcome.

**Known special cases**

- `wdrill` / `wdrlbak*`: the line follows the wobbling yellow hard hat on purpose, not the brow.
- `wicelook` / `wiceglnt` (frozen): the hat sits on top of the ice block.
- `wtwang` (worm stuck in the ground): the first part needs a hat independent of the head, or none.
- Teleport (`wteldsv` …): the worm shrinks and gets a rainbow; the hat should at least shrink with it.
- `wbghead` (head inflates), `wtache` (brows taken off as a moustache), `wscrtch` (scratching the
  head): candidates for hat scaling and hand masks.
- Animations where the worm already wears something (Robin Hood hat on `wbow`, bandana, welding mask,
  hard hat): `HideHeadwear` (experimental) can remove some of it, but only for the hard hat so far.

**After the beta (ideas, no promises)**

- More reference lines (eyes, mouth) so glasses and the like don't hang on the brow line.
- Several items per worm, body items, reskins.
- Hats made from Worms Reloaded: the web hat maker marks them `Share=0` (0.4.0), so the sync doesn't
  send them. Idea: send only "Reloaded #30 + settings" and let the other side build it from its
  own copy.
- Soundbank sync and a voice per worm (side quest, being considered).
- Hats on weapons as an easter egg.
- Editor previews from any hat you have (e.g. synced ones), with a choice of which hats to preview.

## Who made what

This project was built with heavy AI assistance (Claude). Here is what has actually been done or
checked by a human (aik):

| mark | meaning |
|---|---|
| ✋ | **handmade**: done by aik |
| ✅ | **reviewed**: AI-written, then read and checked line by line by aik |
| 👀 | **checked**: AI-made, then checked by aik by use, in game or in the editor (not a line-by-line code review) |
| 🤖 | **AI, unreviewed**: works as far as it's used, but nobody has looked at it closely ("vibe-coded") |

| part | | notes |
|---|---|---|
| Concept and design (hat line, families, per-team/worm assignment, palette approach, file formats) | ✋ | aik's decisions; implemented with AI |
| Hat lines in `anchors.json` – all 574 sprites / 9,425 frames | ✋ | placed by aik in the editor; copy/interpolation helped, every family was looked at (aik's wrists can confirm). "Confirmed" means *good enough for the beta*, not pixel-perfect – hats can still jitter |
| Automatic hat-line suggestions (starting point in the editor) | 🤖 | automatic brow detection (calibrated against 48 frames aik marked by hand, median error 0.6 px) |
| Animation families | 👀 | grouped automatically (`tools/families.py`), reviewed and corrected by aik while editing |
| DLL (`dll/src/`) | ✅ | written with AI to aik's design; every line read and checked by aik (the alpha code first, everything added since – hotkey, hat sync, hat folders, `/hat`, bungee, label lift, knock, progress bar – in one full review for 0.5.2). Two spots stay marked `TODO` on purpose: the CPlayers row → slot offset (research, worth a second look) and the join-kick-relevant first-lobby-packet check. Behaviour also tested in game: assignment per team/worm, rotations (aiming, backflip, roll), breathing loop, own hat sprites and palette, the "hat flips when aiming up" fix |
| `HideHeadwear` + `masks.txt` / `tools/masks.py` | 🤖 | experimental, off by default; aik had a quick look |
| Editor (`editor/`) | 🤖 | vibe-coded to aik's spec; used by aik for many hours of hat-line work, bugs found that way were fixed. Code not reviewed |
| `tools/wadir.py`, `tools/waspr.py` | ✅ | read by aik, who had worked out Team17's sprite compression years ago, before LLMs; automatic round trip over all 770 game sprites (`tools/test_waspr.py`) |
| `tools/hatgen.py`, `hat2spr.py` | ✅ | read by aik; outputs checked in game and in previews |
| `tools/export_editor.py`, `export_anchors.py`, `brows.py`, `families.py`, `motion.py`, `spin.py` | 👀 | AI-written, but calibrated against and adapted to aik's manual work (hand-marked frames, family corrections); outputs checked in the editor and in game |
| Hat `mushroom-helmet`, `purple-top-hat`, `party-top-hat` | 👀 | shapes from aik's Worms Reloaded favourites, shrunk to game size and recoloured to the W:A palette (colours chosen by aik) |
| Hats `black-top-hat`, `bobble-hat(-green)`, `pirate-hat`, `crown`, `wizard-hat` | 👀 | aik's picks (pirate captain, second bobble hat …), drawn from scratch by script (`hats/source/*.py`), checked by aik in game |
| Hat sync (`dll/src/sync.cpp`, sprite id handling in `hooks.cpp`) | ✅ | AI-written to aik's spec, tested by aik with two games (transfer, own and web-made hats, several rounds, leaving and rejoining) and over a deliberately bad connection (`netsim`); code reviewed by aik (0.5.2); the 0.5.3 change (host only talks to players that knocked) not yet read by aik, tested with two games |
| Web hat maker (`hatmaker/`) | 👀 | vibe-coded; output compared with `hatgen.py` + `hat2spr.py`, used by aik to make the tin foil hat, checked in game. 0.4.0 pivot sliders + zip download (`zip.js`): checked by aik before release, not used for a real hat yet |
| Hat `tinfoil-hat` | 👀 | idea by FoxHound (TUS); drawn by script (`hats/source/tinfoil-hat.py`), made into a sprite by aik with the web hat maker, checked in game |
| `tools/pixelhat.py` | 🤖 | pixel-exact variant of hatgen; used once for a test; aik had a quick look |
| Hat `calibration` | 🤖 | test hat: grey dome, red brim line, green = face side; aik had a quick look |
| Docs | ✅ / ✋ | AI-drafted from aik's development notes and sources aik had read; parts written by aik; all read by aik |
