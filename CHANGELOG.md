# Changelog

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
