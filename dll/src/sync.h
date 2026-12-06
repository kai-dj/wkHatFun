// wkHatFun – hat sync over the game lobby (see sync.cpp)
#pragma once
#include <windows.h>

namespace wkhat {

// Finds the lobby functions and installs the hooks. Without them (other game version) the sync
// simply stays off – hats still work locally.
void installSync();

// A match starts (the game loads the worm sprites): stop sending until the next lobby screen.
void syncGameStarted();

// True while this machine is in a network game (host or client): only then does a team's owner
// slot name a real player. Offline games and replays: false.
bool syncNetGame();

// Finds the lobby's player table (CPlayers). Called by installSync, also when the sync is off.
DWORD playersTable();

}  // namespace wkhat
