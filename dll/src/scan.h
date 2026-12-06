// wkHatFun – byte pattern scanning in the WA.exe image
#pragma once
#include <windows.h>

namespace wkhat {

// Searches the main module for `pattern`; mask: 'x' = must match, '?' = wildcard.
// Returns the address of the first match or 0 (logged either way).
DWORD scanPattern(const char *name, const char *pattern, const char *mask);

}  // namespace wkhat
