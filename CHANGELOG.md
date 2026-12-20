# Changelog

## 0.5.3-alpha – 2026-12-20

- **Safer towards players without wkHatFun**: a player without the module kept being dropped from a
  wkHatFun host's room (FoxHound's report). I couldn't reproduce it here, but the host used to send
  a greeting to every player after 3 s and the hat table to everybody. Now it only ever sends to
  players that knocked first, one by one – a player without wkHatFun gets nothing from it.
  Clients ≤ 0.5.1 don't knock, so they get no hats from a 0.5.3 host: please update.
- `/hat` during a match could miss a team when the same teams played again after the lobby
  (the per-worm cache outlived the match; worms can get the same memory address again). The cache
  is now cleared at every match start. Lesson from wkBallisticHistory.
- A sprite id that another module reuses at run time no longer counts as a worm sprite.

Tested: a host with wkHatFun and clients *without* any WormKit (W:A 3.8.1 and 3.8, also over a
deliberately bad connection) – nobody dropped; hat sync between two wkHatFun players still works.
Thanks to FoxHound for the report.

## 0.5.2-alpha – 2026-12-10

- **Hat sync starts right after joining**: a client with wkHatFun now knocks ~2 s after its lobby
  screen is up (and after the first normal lobby packet from the host), and the host greets it at
  once. Before, the host only noticed a quiet client when it added a team or chatted – a spectator
  never got hats. Hosts without wkHatFun ignore the knock; older clients are greeted as before.
  Tested over a simulated bad connection (up to 400 ms delay, 6 KB/s, stalls) and against a host
  without the module.
- **Progress bar for hat syncs**: while hats come in from a player, their row in the lobby's player
  list shows W:A's own progress bar (the one it uses for big maps) in yellow – counting what has
  *arrived*, not what was sent. W:A's map bar always wins. `[Sync] ProgressBar=0` turns it off,
  `BarColour=` picks another palette colour; try colours with `/sync bar <number>` (5 s demo bar).
- Clearer lobby lines: "hats: connected with X – fetching 6 hat files" / "– all hats already here",
  then "hats from X: 6 files received (126 KB)". Rejoining players get the line again.

Both were tested with a small proxy that makes the connection between two local games slow and
laggy on purpose (6 KB/s, 400 ms delay, stalls) – the internet test with real players is still open.

## 0.5.1-alpha – 2026-12-10

- **Labels above hats**: name, team, health and jetpack-fuel labels move up for worms with a hat,
  so the hat no longer covers them. Fixed per hat (from its height), capped at 12 px
  (`MaxLabelLift=`); `LabelLift=` in a hat's `hat.ini` sets it by hand, `LiftLabels=0` turns it off.
  The hat sync passes `LabelLift=` on.

thx: rUNaW4y (wkRGBA – showed where W:A draws the worm labels).

## 0.5.0-alpha – 2026-12-10

- **Every worm sprite has hand-set hat lines now**: all 574 sprites / 9,425 frames, 297 animation
  families – 92 of them new since 0.4.1 (axes, bows, baseball bat, cow, sheep, holy hand grenade,
  fire punch, kamikaze, jetpack bits, selection/landing animations …). No more automatic guesses.
  "Confirmed" still means *good enough for the beta*: hats can jitter here and there.
- **Bungee fix**: depending on the swing direction the hat sat mirrored. The game draws the bungee
  worm by *angle* (the frames cover ±45° around hanging upside down, bigger swings are the same frames
  turned by 90°/180°) – the DLL now picks the frame and the turn like the game does.
- Sprites the game plays backwards (e.g. putting a weapon away) now get the hat line of the frame
  that is really shown.

thx: WormForge (sprite flag "reverse", MIT) – the rest of the bungee riddle came out of WA.exe itself.

## 0.4.1-alpha – 2026-12-09

Hat lines only – nothing else changed in the module, 0.4.0 keeps working (just with a shakier prod).

- **New hat lines**: prod (`wprod`, `wprodd`, `wprodu` – made in the web editor as an example, see
  the how-to video in the TUS thread / issue #1) and the bungee jump (`wbungee` – the automatic lines
  were far off there).
- **Hat-line editor**: "easy" / "full" mode (easy = the basic tools, default on the web; full adds
  keyframes, interpolation, smoothing, sprite exceptions), save/export buttons at the top, compact
  key list, works at 1280×720. Keys renamed after English words and common graphics-app keys:
  Shift+arrows nudge the line (was IJKL), K keyframe (was D), I interpolate (was G), S / Shift+S
  smoothing (was O), Del reset to automatic (was A), Space play/pause (Enter alone confirms),
  new: redo (Ctrl+Y / Ctrl+Shift+Z). The pose panel is hidden until the pose step. Web only:
  "start over …" (like a first visit: asks for Gfx.dir again, discards your own changes).

## 0.4.0-alpha – 2026-12-08

- **Hats are folders**: every folder in `wkHatFun\hats\` with a sprite is a hat, named like the
  folder – no `[Hat:…]` section needed any more. Dropping a hat in is the whole install.
- **`hat.ini` in the hat folder** (optional, every key optional): name, author, licence,
  description, `Share=`, and `OffsetX=`/`OffsetY=` to nudge the hat forward/up (they turn with the
  head; decimals allowed). Frame count is read from the sprite. See README → The hat folder.
- `Height=` is now `OffsetY=` (the old name still works). New: `OffsetX=` (forward).
- `[Hat:<name>]` in `wkHatFun.ini` is now for the game-sprite hats (sheep, missile) and for local
  overrides of a folder hat (only the keys you write change).
- **Hat maker**: download is a zip with the finished folder (unzip into the W:A folder, done);
  free pivot with *Up / down* (also floating above the head) and *Forward / back*; author and
  description fields.
- **Hat maker reads Worms Reloaded's 144 hats** from your own copy (`Bundles\WormAddons.bdl`, in the
  browser only). Hats made from them get `Share=0`: the sync doesn't pass Team17's graphics around.
- Hat sync sends the offsets as well (older versions get the rounded `height` as before).
- **Hats you don't want to see**: `/hat` lists the hats of the teams really in the match (in the
  game room: everything the others sent, like `/hats [page]`);
  `/hat block <number>` hides that hat file for good (not even downloaded), `/hat block @3` all
  hats of the player in line 3 (or `@nick`), `/hat unblock …` undoes it (kept in
  `wkHatFun\blocked.txt`). Only you see the
  commands and their effect. *New – not yet tested over the internet.*
- `[Player:<nick>]` sections: `Hat=` for every team of that player (online), `Hat=none` = none.
- `/hat` works in the game room *and during a match* (typed in the game chat; only you see the answer).

Thanks: FoxHound (hats that didn't show without an ini section → hat folders), rm-rf-worms /
nizikawa (wkRealTime: lobby command and game chat hooks, WTFPL).

**Updating from 0.3.0-alpha:** replace `wkHatFun.dll` and the `wkHatFun\hats\` folder. Your
`wkHatFun.ini` keeps working unchanged – its `[Hat:…]` sections for the shipped hats are now
redundant (they just repeat the defaults) and can be deleted; keep the ones for `sheep`/`missile`
and for your own hat files elsewhere. Hats you made yourself: a folder `wkHatFun\hats\<name>\`
with `<name>.spr` needs no section any more.

## 0.3.0-alpha – 2026-12-06

- **Everything in one place**: who wears which hat now goes at the end of `wkHatFun.ini`, as
  `[Team:<team name>]` sections – no more file in `User\Teams\`. Only `wkHatFun.dll`,
  `wkHatFun.ini` and the `wkHatFun\` folder live in your game folder.
- **Team owners**: in online games wkHatFun reads which player owns which team. Two players with a
  team of the same name each get their own hats now, and `[Team:<team> @ <nick>]` gives a hat to one
  player's team only. *New – not yet tested over the internet.*
- `known-teams.txt` writes ready-to-copy `[Team:…]` sections (online with `@ <nick>`).
- Hat maker: install steps updated.

**Updating from 0.2.0-alpha:** replace `wkHatFun.dll`. Your old `User\Teams\wkHatFun-hats.ini` keeps
working (the log reminds you to move it). To move it: copy its sections to the end of
`wkHatFun.ini` and write `Team:` in front of each team name – `[Spanky]` becomes `[Team:Spanky]` –
then delete the old file.

## 0.2.0-alpha – 2026-12-06

- **Hat sync**: other wkHatFun players in the game room see the hats your teams wear – including
  hats you made yourself – and you see theirs. Received hat files are checked and kept in
  `wkHatFun\sync\`. Your own `wkHatFun-hats.ini` always wins. `Share=0` keeps a hat private,
  `[Sync] Enabled=0` turns the sync off. See README → Hat sync.
- **Version notice**: the lobby chat tells you when someone in the room has a newer wkHatFun.
- **Web hat maker**: [kai.dj/worms/hatmaker](https://kai.dj/worms/hatmaker/) turns a picture into a
  hat sprite in your browser (source in `hatmaker/`).
- New hat: **tin foil hat** (idea: FoxHound).
- Up to 124 own hats per game (was 24); only hats someone actually wears are loaded.
- Clearer example `wkHatFun-hats.example.ini`.

**Updating from 0.1.0-alpha:** replace `wkHatFun.dll`, add the `wkHatFun\hats\tinfoil-hat\` folder,
and copy the `[Sync]` and `[Hat:tinfoil-hat]` sections from the new `wkHatFun.ini` into yours (or
take the new file and re-apply your own changes). Your `wkHatFun-hats.ini` and your own hats keep
working unchanged.

## 0.1.0-alpha – 2026-12-06

- First public alpha: hats on worms, per team and per worm; ten hats; hat-line editor and tools.
- Ctrl+H toggles hats in game (added the same day).
