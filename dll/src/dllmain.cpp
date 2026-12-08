// wkHatFun – WormKit module for Worms Armageddon 3.8.1 that puts hats on worms.
// Entry point: Windows calls DllMain when WormKit loads the DLL into the game (DLL_PROCESS_ATTACH).
// Everything here runs once at game start: read the configuration and data, then install the hooks.
// Keep DllMain short and simple: it runs while Windows holds its loader lock, so e.g. loading
// other DLLs or waiting for threads here can deadlock.
#include <windows.h>
#include <string>

#include "config.h"
#include "hooks.h"
#include "log.h"
#include "MinHook.h"
#include "version.h"

using namespace wkhat;

static std::string moduleDir(HINSTANCE self) {
    char path[MAX_PATH] = "";
    GetModuleFileNameA(self, path, sizeof path);
    std::string p(path);
    size_t slash = p.find_last_of("\\/");
    return slash == std::string::npos ? "." : p.substr(0, slash);
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        loadConfig(moduleDir(self));            // wkHatFun.ini next to the DLL
        logOpen(g_paths.dataDir.c_str());
        logf("wkHatFun " WKHATFUN_VERSION " loaded\n");
        logConfig();
        loadTeamHats(g_paths.teamHats);
        loadBlocked();                          // wkHatFun\blocked.txt (/hats block)
        loadAnchors(g_paths.dataDir);
        loadMasks(g_paths.dataDir);
        if (MH_Initialize() == MH_OK)
            installHooks();
        else
            logf("MinHook initialisation failed – no hooks installed\n");
    } else if (reason == DLL_PROCESS_DETACH) {
        logClose();
    }
    return TRUE;
}
