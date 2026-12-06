// wkHatFun – byte pattern scanning in the WA.exe image
#include "scan.h"
#include "log.h"

#include <cstring>

namespace wkhat {

DWORD scanPattern(const char *name, const char *pattern, const char *mask) {
    HMODULE mod = GetModuleHandleA(nullptr);
    auto dos = (PIMAGE_DOS_HEADER)mod;
    auto nt = (PIMAGE_NT_HEADERS)((BYTE *)mod + dos->e_lfanew);
    BYTE *base = (BYTE *)mod;
    DWORD size = nt->OptionalHeader.SizeOfImage;
    size_t n = strlen(mask);

    // The PE headers of the loaded WA.exe tell us how big its image is in memory; then a plain
    // byte-by-byte comparison over the whole image (a few MB – fast enough to do once at start).
    for (DWORD i = 0; i + n < size; i++) {
        size_t k = 0;
        while (k < n && (mask[k] == '?' || base[i + k] == (BYTE)pattern[k])) k++;
        if (k == n) {
            logf("pattern %-22s found at 0x%08lX\n", name, (DWORD)(base + i));
            return (DWORD)(base + i);
        }
    }
    logf("pattern %-22s NOT FOUND\n", name);
    return 0;
}

}  // namespace wkhat
