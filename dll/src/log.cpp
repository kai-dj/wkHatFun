// wkHatFun – logging
#include "log.h"

#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <string>

namespace wkhat {

static FILE *g_log = nullptr;

void logOpen(const char *dataDir) {
    std::string dir = std::string(dataDir) + "\\log";
    CreateDirectoryA(dir.c_str(), nullptr);   // ok if it already exists
    g_log = fopen((dir + "\\wkHatFun.log").c_str(), "w");
    if (!g_log) g_log = fopen("wkHatFun.log", "w");
}

void logClose() {
    if (g_log) fclose(g_log);
    g_log = nullptr;
}

void logf(const char *fmt, ...) {
    if (!g_log) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fflush(g_log);   // keep the log useful even if the game crashes
}

}  // namespace wkhat
