// wkHatFun – logging
#pragma once

namespace wkhat {

// Opens <dataDir>\log\wkHatFun.log (falls back to wkHatFun.log next to the game).
void logOpen(const char *dataDir);
void logClose();
void logf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

}  // namespace wkhat
