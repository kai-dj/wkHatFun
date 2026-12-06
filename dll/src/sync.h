// wkHatFun – hat sync over the game lobby (see sync.cpp)
#pragma once

namespace wkhat {

// Finds the lobby functions and installs the hooks. Without them (other game version) the sync
// simply stays off – hats still work locally.
void installSync();

// A match starts (the game loads the worm sprites): stop sending until the next lobby screen.
void syncGameStarted();

}  // namespace wkhat
