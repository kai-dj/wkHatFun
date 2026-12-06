# How wkHatFun works

All addresses are for **W:A 3.8.1** (CD and Steam builds are identical there). The DLL finds its hook
targets by byte patterns, so it isn't tied to these exact addresses, but it has only been tested on 3.8.1.

## Hooks

| function | found via | purpose |
|---|---|---|
| `LoadSpriteFromVFS` (0x523400) | pattern from wkTerrainSync | sprite id ↔ file name (`wwalk.spr` …), frame limit / load flags |
| `ProcessSprite` (0x4FAB80) | pattern from wkJellyWorm | sprite object after load (anim flags, frame count); `HideHeadwear` patches pixels here |
| `LoadSprite_OpenVfsReader` (0x4FAAF0) | pattern from wkJellyWorm | loads own hat sprites (`wkhatfun:<path>`) from the data folder |
| `DrawSpriteGlobal` + 0x80 = `DrawSpriteLocal` | pattern from wkRealTime | after each worm sprite, queue the hat sprite |
| `CTaskWorm::HandleMessage` (vtable[2]) | constructor pattern from wkJellyWorm | during `RenderScene` (message 3): which worm, and so which team, is drawn |

- `DrawSpriteLocal(layer, x, sprite, frame)`: y in EAX, scene in ECX, rest stdcall. `sprite` = id |
  flags (`0x40000` = mirrored, facing right), `frame` = animation progress 0..0xFFFF, x/y in 16.16 world
  coordinates.
- Drawing is queued per layer; equal layers come out in unstable order (flicker). A *smaller* layer is
  drawn later, so `LayerDelta=-1` puts the hat in front of the worm.
- Team of a worm: `*(int *)(worm->parent + 0x38)`. The worm's parent (class type 18) is its `CTaskTeam`
  (class type 10). Team and worm names are read from the team object and converted from W:A's
  character table to UTF-8.

## Frame choice

The hat must use the same frame as the worm. The game (0x4FAD30) turns progress `p` into a frame:

- anim flag 1 (loops): `p &= 0xFFFF`, otherwise clamp to 0..0xFFFF (backflip, aiming)
- anim flag 2 (ping-pong): `p = (p & 0xFFFF)·2`, from 0x10000 on `0x1FFFE − p` (breathing, blinking)
- frame = `n·p >> 16`, with rounding (`+0x8000`) when the sprite was loaded with that flag

The flags are the u16 in the `.spr` header before width/height; `export_anchors.py` writes them into
`anchors.txt`.

## Hat lines

Per worm sprite frame, a line along the brow: two points L (face side) and R. Position, tilt and
head width all come from it; the hat's own anchor (cell centre of the hat sheet) is put on the line's
centre and rotated by the line's angle.

- **Families**: sprites whose worm body moves identically frame by frame (only the weapon differs)
  share one line per frame. A member may play the family backwards ("put away" = "draw" reversed).
  `tools/families.py` groups them; 574 sprites → 297 families.
- **Resolution**: sprite-frame exception → family frame (hand-placed) → automatic suggestion.
- **Automatic suggestion** (`tools/brows.py`): top of the head (skin) + 4 px, calibrated against
  hand-marked frames; rotating animations (rope, roll, backflip) use measured rotation per frame
  (`tools/spin.py`).
- **Sub-pixel**: worm positions are 16.16 but frames are whole pixels. With a fractional hat offset
  the hat and the worm round differently and the hat wobbles 1 px; `SnapToPixel=1` rounds the offset.

### `anchors.json` (editor file, format `wkhatfun-anchors` v4)

```
families[id].lines[k] = {line: [lx, ly, rx, ry], confirmed: true}   family frame k, cell pixels
familyMembers[id]     = [[sprite, ±1], …]                           +1 forwards, −1 backwards
sprites / frames      = per-sprite / per-frame exceptions (pose: visibility, view)
```

### `anchors.txt` (read by the DLL)

```
<sprite.spr> <frames> <cell width> <cell height> <anim flags>
<mx> <my> <angle> <visible> <view>        one line per frame
```
`mx/my` = line centre in cell pixels, `angle` in degrees counter-clockwise, `visible` 0 hidden /
1 front / 2 behind, `view` 0 side / 1 front / 2 back (pose values are not set anywhere yet).

## Palette

W:A renders into an 8-bit buffer. Sprite colours are sorted into a shared palette on load. In every
replay measured, the sprite palette had 105 colours used and 5 free, and that never changed during
a game. If a sprite brings a colour that is neither present nor has a free slot, it comes out white.

So hats are built from the game's colours: `tools/hat2spr.py` maps each hat colour to the nearest
palette colour (CIELAB ΔE76; weighted RGB turned olive into mauve). `--extra N` keeps up to N colours
that reduce the visible error most, and these are shared by all hats (`hats/palette-hat-extra.txt`).
In game the DLL takes at most `HatColourSlots` free slots for all hats together.

## Own sprites

`.spr` has two variants (flags at 0x08): block-compressed (decompressed lazily at draw time, *not*
palette-remapped when loaded from outside an archive, so hats came out white), and flat (raw pixels,
remapped in place on load). `hat2spr.py` writes the flat variant. Hats are loaded when `wbrth1.spr`
loads and get sprite ids 1000+.

## File formats

- **DIR** (`Gfx.dir`): `"DIR\x1a"`, u32 size, u32 TOC offset; TOC: u32, 1024 hash bucket heads, entries
  (u32 next, u32 offset, u32 length, name\0, 4-byte aligned). → `tools/wadir.py`
- **SPR**: `"SPR\x1a"`, u32 size, u8 8, u8 flags; u16 n + n×RGB palette (index 0 = transparent);
  u16 k blocks, align 4, k×(u32 compressed offset, u32 ?, u32 size) + u32; u16 anim flags, u16 width,
  u16 height, u16 frames; frames×(u32 offset|block<<24, u16 x1,y1,x2,y2); pixel data Team17 LZ:
  byte < 0x80 literal, else len = (cmd>>3)&15, dist = ((cmd<<8)|b2)&0x7FF; len 0 → long copy
  (b3+18 bytes, dist; dist 0 = end), else len+2 bytes at dist+1. → `tools/waspr.py` (read + write,
  round trip over all 770 game sprites)
- Worm sprites: `wwalk`, `wbrth1/2`, `wblink1/2`, `wjump`, `wfly1-3`, `wbackflp`, `wbatrope`, `wroll`,
  weapons `w<weapon>lnk/bak` …; suffix `u`/`d` = standing on a slope up/down.
