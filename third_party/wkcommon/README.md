# wkcommon

Shared C++ helpers for native WormKit modules (32-bit DLLs) for **Worms Armageddon 3.8.x**. Small on purpose:
read it, copy it, change it. Used by wkHatFun, wkMinimal, wkBallisticHistory and wkKeyboardFun.

| header | what |
|---|---|
| `wk/mem.h` | `readable(ptr, limit)` – is this memory committed and readable (VirtualQuery) |
| `wk/log.h` | `logOpenPath`, `logOpenInSubdir`, `logf` (flushed after every line), `logClose` |
| `wk/scan.h` | `peImageRange`, `scanPatternPtr` / `scanPattern` / `scanPatternUnique` – byte patterns with `?` masks, logged |
| `wk/ini.h` | `dllDir`, `fileExists`, `trim`, `readSection` |
| `wk/hook.h` | `createEnableHook` – MinHook create + enable with one log line |
| `wk/announce.h` | **fairness announcement**: a greentext line in every lobby and a chat line at the start of every match |

## The announcement

```cpp
MH_Initialize();
wk::AnnounceConfig ac{};
ac.moduleName  = "wkMyModule";
ac.lobbySuffix = "is using wkMyModule: <what it does>.";   // "<nick> " goes in front
ac.gameText    = "[wkMyModule] I'm using <what it does>.";
if (!wk::installAnnounce(ac)) { /* stay off */ }
```

- Lobby: on entering a lobby or end lobby, and as host whenever a new player arrives.
- Match: from frame 50 via ProcessInput (runs only on the machine whose turn it is). Call
  `wk::announceRenderTick()` from a worm render hook if you have one, so the other machines announce too.
- Offline with the chat box closed W:A never empties its chat queue – wkcommon does it the way the game does.
- Replays don't send anything (the line recorded in the match is already in the replay).
- Texts can also come from callbacks (`formatLobby`, `formatGame`); lifecycle callbacks (`onLobbyEntered`,
  `onGameStart`, `onGameTick` …) are optional.

## Building

Compile `src/*.cpp` with your module (C++20, mingw-w64 i686), include path `include/`, and MinHook. See
`examples/wkHelloAnnounce/build.sh` in [wkToolbox](https://github.com/kai-dj/wkToolbox).

## Licence and credits

MIT. Lobby patterns from wkTerrainSync / wkRealTime (rm-rf-worms, WTFPL); ProcessInput / match chat from WormForge
(MIT). Each module repository keeps a copy in `third_party/wkcommon/`; the source of truth is wkToolbox.
