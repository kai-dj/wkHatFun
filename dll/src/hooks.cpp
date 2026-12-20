// wkHatFun – game hooks
//
//  LoadSpriteFromVFS         → map sprite ids to file names (worm sprites, hat sprites)
//  CTaskWorm::HandleMessage  → remember which worm is rendering; read worm/team names → hat
//  DrawSpriteLocal           → after each worm sprite, queue the team's hat at the hat line
//  ProcessSprite             → right after a sprite is parsed: clear headwear pixels (masks.txt)
//  LoadSprite_OpenVfsReader  → own hat sprites: file names "wkhatfun:<path>" are read from the data
//                              dir; loaded under free ids (CUSTOM_ID_BASE…) whenever the game
//                              (re)loads the worm sprites (trigger: wbrth1.spr)
//
//  Findings (W:A 3.8.1, details: docs/how-it-works.md):
//  - DrawSpriteLocal(layer, x, sprite, frame): y in EAX, scene in ECX, rest stdcall.
//    sprite = id | flags (0x40000 = mirrored, worm faces right),
//    frame  = animation progress 0..0xFFFF, x/y = world coordinates, 16.16 fixed point.
//  - Drawing is queued; for equal layers the order is unstable (hat flickers),
//    a smaller layer is drawn later → layerDelta = -1 keeps the hat in front.
//  - CTask: +0x04 parent, +0x20 classtype. A worm (classtype 18) is a child of its
//    CTaskTeam (classtype 10), which holds the 1-based team number at +0x38.
//  - Worm object: worm name at +0x113 and +0x2F0, team name at +0x301 (17 bytes each,
//    W:A charset; +0x2F0.. looks like the name label: worm, team, health text).
//
//  Byte patterns taken from wkTerrainSync, wkRealTime and wkJellyWorm by rm-rf-worms (WTFPL).
//
//  How to read this file
//  ---------------------
//  A *hook* replaces a game function by our own function (the *detour*). MinHook patches the start
//  of the game function with a jump to the detour and gives us a pointer to the *original* (a small
//  "trampoline" that runs the overwritten instructions and jumps back), so a detour usually looks like
//      result = original(args…);   then do our own thing;   return result;
//  The game has no API for any of this: all addresses come from byte patterns (installHooks, at the
//  end of this file), all object layouts ("+0x38 = team number") from reverse engineering in Ghidra.
//  Such offsets are facts about one game version (3.8.1) – they are named constants or explained
//  where they are used. Background for the terms used here: docs/concepts.md.
//
//  Sections, in the order the game uses them:
//    sprite loading → worm render context → sprite drawing → own hat sprites → headwear masks →
//    installation (finding the functions and switching the hooks on)
#include "hooks.h"
#include "config.h"
#include "sync.h"
#include "wk/hook.h"
#include "wk/log.h"
#include "wk/mem.h"
#include "wk/scan.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "MinHook.h"

namespace wkhat {

using wk::logf;
using wk::scanPattern;

// ================================================================ sprite loading
// __thiscall(display, palette, id, a4, vfs, fileName) – modelled as __fastcall with dummy EDX
//
// Why the dummy: LoadSprite is a C++ member function (__thiscall: `this` in ECX, the rest on the
// stack, callee cleans up). GCC can't declare a free function as __thiscall, but __fastcall passes
// the first two arguments in ECX and EDX and the rest on the stack – so a __fastcall function whose
// second parameter (EDX) we simply ignore has exactly the same machine-level layout. The same trick
// is used for HandleMessage below.
typedef DWORD(__fastcall *LoadSprite_t)(DWORD, DWORD, int, int, int, int, const char *);
static LoadSprite_t origLoadSprite = nullptr;

static std::map<int, std::string> g_spriteNames;               // sprite id → file name
static std::vector<const SpriteAnchors *> g_anchorsById;       // sprite id → anchors (worm sprites)

static const char *g_loadingFile = nullptr;   // sprite file being loaded (for ProcessSprite)
// Sprite ids for our own hats: LoadSprite accepts 1..1023; the game's own end at 619 (3.8.1, logged), wkTerrainSync
// takes 698/699, wkJellyWorm 700+. 900..1023 = 124 hats per game – enough for 8 teams × 8 worms
// with a hat each, plus other players' teams. Ids someone else loaded a sprite into are skipped.
constexpr int CUSTOM_ID_BASE = 900, CUSTOM_ID_LAST = 1023;
static const char CUSTOM_PREFIX[] = "wkhatfun:";
static void loadCustomHats(DWORD display, DWORD edx, int palette, int a4, int vfs);
static DWORD g_display = 0;                   // DD_Display (from LoadSprite) – palettes at +0x311C
static void logPalettes(const char *when);
static void dumpSpritePalette();

// Detour: the game asks to load sprite file `fileName` under number `id`. We let the game do it,
// then note "id → file name", so the draw hook can later recognise worm sprites by their id.
static DWORD __fastcall hookLoadSprite(DWORD display, DWORD edx, int palette, int id, int a4, int vfs,
                                       const char *fileName) {
    // Save and restore instead of just setting: loads can nest (our own hats are loaded from inside
    // this function), and the inner call must not leave the outer file name overwritten.
    const char *prevLoading = g_loadingFile;
    g_loadingFile = fileName;
    g_display = display;
    DWORD ok = origLoadSprite(display, edx, palette, id, a4, vfs, fileName);
    g_loadingFile = prevLoading;
    if (!fileName || !ok) return ok;

    g_spriteNames[id] = fileName;
    for (auto &[name, hat] : g_config.hats)
        if (hat.sprite == fileName) hat.spriteId = id;

    auto it = g_anchors.find(fileName);
    // An id that held a worm sprite before and now gets another file (other modules load sprites at run
    // time under ids of their own) must stop counting as a worm sprite.
    if (it == g_anchors.end() && id >= 0 && id < (int)g_anchorsById.size()) g_anchorsById[id] = nullptr;
    if (it != g_anchors.end() && id >= 0 && id < 0x10000) {
        if ((int)g_anchorsById.size() <= id) g_anchorsById.resize(id + 1, nullptr);
        g_anchorsById[id] = &it->second;
        // a4: low word = frame limit (sprite object +0x16), high word = flags (+0x18; bit 0 = the
        // frame choice at 0x4FAD30 rounds to the nearest frame) – both set at the end of LoadSprite
        SpriteAnchors &sa = it->second;
        int n = (int)sa.frames.size(), lim = a4 & 0xFFFF;
        sa.count = lim && lim < n ? lim : n;
        sa.roundNearest = (a4 >> 16) & 1;
        if (a4) logf("sprite %s: load flags 0x%08X → %d of %d frames%s\n", fileName, (unsigned)a4,
                     sa.count, n, sa.roundNearest ? ", nearest frame" : "");
    }
    // wbrth1.spr (breathing) is loaded whenever the game (re)loads the worm sprites, i.e. at the
    // start of every game – a convenient moment to load our own hat sprites into the same palette.
    if (!strcmp(fileName, "wbrth1.spr")) {
        logPalettes("before custom hats (wbrth1.spr loaded)");
        loadCustomHats(display, edx, palette, a4, vfs);
        logPalettes("after custom hats");
    }
    return ok;
}

// ================================================================ worm render context
// The draw hook only sees "draw sprite 123 at x, y" – not which worm it belongs to. But W:A draws a
// worm from inside that worm's message handler (message RenderScene). So we hook the handler,
// remember "worm W is drawing now" in a global for the duration of the call, and the draw hook
// reads it. This *context* pattern is common when hooking: one hook provides the "who", another
// the "what".
constexpr int MSG_RENDER_SCENE = 3;   // Constants::TaskMessage_RenderScene (wkJellyWorm)
constexpr int CLASS_WORM = 18, CLASS_TEAM = 10;
constexpr int MAX_TEAMS = 16;

// __thiscall(this, sender, messageType, size, data) – modelled as __fastcall with dummy EDX
typedef int(__fastcall *HandleMessage_t)(BYTE *, DWORD, void *, int, int, void *);
static HandleMessage_t origWormHandleMessage = nullptr;
static BYTE *g_renderingWorm = nullptr;   // worm whose RenderScene is in progress
static std::set<BYTE *> g_loggedWorms;

// Team number of a worm, read straight from game memory. `worm` points at a CTaskWorm object; at
// offset 0x04 it holds a pointer to its parent task (the team), whose class type (+0x20) and team
// number (+0x38) we read. Checking the class type first guards against wrong assumptions.
static int teamOf(BYTE *worm) {
    if (!worm) return -1;
    BYTE *team = *(BYTE **)(worm + 0x04);
    if (!team || *(int *)(team + 0x20) != CLASS_TEAM) return -1;
    int number = *(int *)(team + 0x38);
    return (number >= 0 && number < MAX_TEAMS) ? number : -1;
}

// ---------------------------------------------------------------- debug: find names in memory
static bool printable(BYTE c) { return c >= 0x20 && c < 0x7F; }

// Logs printable strings (≥ 3 chars) inside [base, base+limit) and strings reached through
// pointers stored there (one level deep) – used to locate team and worm names.
static void dumpStrings(const char *label, const BYTE *base, size_t limit) {
    size_t n = wk::readable(base, limit);
    logf("dump %s %p (%u readable bytes)\n", label, base, (unsigned)n);
    for (size_t i = 0; i < n;) {
        size_t j = i;
        while (j < n && printable(base[j])) j++;
        if (j - i >= 3 && (j == n || base[j] == 0))
            logf("  +0x%03X \"%.*s\"\n", (unsigned)i, (int)(j - i), (const char *)base + i);
        i = (j > i) ? j : i + 1;
    }
    for (size_t off = 0; off + 4 <= n; off += 4) {
        const BYTE *p = *(const BYTE *const *)(base + off);
        if ((DWORD)p < 0x10000) continue;
        size_t m = wk::readable(p, 64);
        size_t k = 0;
        while (k < m && printable(p[k])) k++;
        if (k >= 3 && k < m && p[k] == 0)
            logf("  +0x%03X -> \"%.*s\"\n", (unsigned)off, (int)k, (const char *)p);
    }
}

// Names are stored in the worm object as fixed 17-byte fields (16 chars + NUL, Windows-1252).
constexpr int OFS_WORM_NAME_2 = 0x113;   // second copy of the worm name, not part of the label
constexpr int OFS_WORM_NAME = 0x2F0, OFS_TEAM_NAME = 0x301, NAME_LEN = 17;

static std::string fixedString(const BYTE *p, size_t max) {
    size_t n = 0;
    while (n < max && p[n]) n++;
    return std::string((const char *)p, n);
}

static std::string hexBytes(const std::string &s) {
    std::string out;
    char b[4];
    for (unsigned char c : s) { snprintf(b, sizeof b, "%02X ", c); out += b; }
    return out;
}

// Per-worm cache. The name fields may belong to the worm's name label – cache them once they
// have been read, so hiding labels in game (Del key) cannot break the hat assignment.
struct WormInfo {
    std::string rawWorm, rawTeam;    // names as stored by the game (W:A charset)
    std::string worm, team;          // UTF-8
    std::string owner;               // nickname of the player who owns the team (online only)
    const Hat *hat = nullptr;
    bool named = false;
    int generation = -1;             // g_hatGeneration when the hat was looked up
};
static std::map<BYTE *, WormInfo> g_worms;
std::set<std::pair<std::string, std::string>> g_matchTeams;
static const Hat *g_renderingHat = nullptr;          // hat of the worm being rendered
static std::map<std::string, std::set<std::string>> g_knownTeams;   // "team" or "team @ owner" → worms

// Writes <dataDir>\log\known-teams.txt: exact team/worm names as ready-to-copy [Team:…] sections.
static void writeKnownTeams() {
    std::string path = g_paths.dataDir + "\\log\\known-teams.txt";
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) return;
    fprintf(f, "; Teams and worms seen in game (exact names). Copy sections into wkHatFun.ini.\n"
               "; \"@ <nick>\" = only this player's team of that name (online); without it: any team of that name.\n\n");
    for (auto &[team, worms] : g_knownTeams) {
        fprintf(f, "[Team:%s]\n;Hat=\n", team.c_str());
        for (auto &w : worms) fprintf(f, ";Worm.%s=\n", w.c_str());
        fprintf(f, "\n");
    }
    fclose(f);
}

// Owner of a worm's team in a network game: the team object keeps the owner's machine slot at +0x40
// (0 = host, 1.. = clients, negative = computer team; WormForge, crates/game/src/offsets.rs, MIT),
// and the lobby's player table (CPlayers) has the nickname of every slot.
static std::string ownerOf(BYTE *worm) {
    DWORD players = playersTable();
    if (!worm || !players || !syncNetGame()) return "";
    BYTE *team = *(BYTE **)(worm + 0x04);
    if (!team || *(int *)(team + 0x20) != CLASS_TEAM) return "";
    int slot = *(int *)(team + 0x40);
    if (slot < 0 || slot >= 13) return "";
    std::string nick = fixedString((const BYTE *)players + slot * 0x78 + 0xC, 32);
    for (unsigned char ch : nick)
        if (ch <= 0x20 || ch >= 0x7F || ch == '@') return "";   // not a WormNET nickname
    return nick;
}

static void updateWormInfo(BYTE *self, WormInfo &info) {
    // worm name: +0x113 (independent copy), fallback +0x2F0 (label); team name: +0x301 (label)
    std::string w = fixedString(self + OFS_WORM_NAME_2, NAME_LEN);
    if (w.empty()) w = fixedString(self + OFS_WORM_NAME, NAME_LEN);
    std::string t = fixedString(self + OFS_TEAM_NAME, NAME_LEN);
    if (w.empty() || t.empty()) {
        if (!info.named && !info.hat) info.hat = hatFor("", "");   // not readable (yet): default hat
        return;
    }
    std::string o = ownerOf(self);
    if (info.named && w == info.rawWorm && t == info.rawTeam && o == info.owner && info.generation == g_hatGeneration)
        return;   // unchanged
    info.rawWorm = w;
    info.rawTeam = t;
    info.worm = toUtf8(w);
    info.team = toUtf8(t);
    info.owner = o;
    info.hat = hatFor(info.team, info.worm, info.owner);
    info.named = true;
    info.generation = g_hatGeneration;
    if (!info.owner.empty()) {
        std::string o = info.owner;
        for (char &ch : o) ch = (char)tolower((unsigned char)ch);
        g_matchTeams.insert({info.team, o});
    }
    logf("worm %p \"%s\" of team %d \"%s\" [%s] owner \"%s\" → hat %s\n", self, info.worm.c_str(), teamOf(self),
         info.team.c_str(), hexBytes(t).c_str(), info.owner.c_str(), info.hat ? info.hat->name.c_str() : "(none)");
    std::string known = info.owner.empty() ? info.team : info.team + " @ " + info.owner;
    if (g_knownTeams[known].insert(info.worm).second) writeKnownTeams();
}

static int __fastcall hookWormHandleMessage(BYTE *self, DWORD edx, void *sender, int type, int size, void *data) {
    if (type != MSG_RENDER_SCENE) return origWormHandleMessage(self, edx, sender, type, size, data);

    WormInfo &info = g_worms[self];
    updateWormInfo(self, info);
    if (g_config.debugDump && g_loggedWorms.size() < 32 && g_loggedWorms.insert(self).second) {
        dumpStrings("worm", self, 0x800);
        BYTE *parent = *(BYTE **)(self + 0x04);
        static std::set<BYTE *> dumpedTeams;
        if (parent && dumpedTeams.insert(parent).second) dumpStrings("team", parent, 0x800);
    }

    BYTE *prevWorm = g_renderingWorm;
    const Hat *prevHat = g_renderingHat;
    g_renderingWorm = self;
    g_renderingHat = info.hat;
    int r = origWormHandleMessage(self, edx, sender, type, size, data);
    g_renderingWorm = prevWorm;
    g_renderingHat = prevHat;
    return r;
}

// ================================================================ sprite drawing
extern "C" DWORD __cdecl callOrigDraw(DWORD scene, DWORD y, DWORD layer, DWORD x, DWORD sprite, DWORD frame);
extern "C" DWORD __cdecl onDrawSprite(DWORD scene, DWORD y, DWORD layer, DWORD x, DWORD sprite, DWORD frame);
extern "C" void hookDrawSprite();
extern "C" void *g_origDrawSprite;
void *g_origDrawSprite = nullptr;

// Thunks bridging the game's convention (y in EAX, scene in ECX, callee pops 16 bytes) and cdecl.
//
// DrawSpriteLocal uses a calling convention no compiler offers by name: two arguments in registers
// (EAX = y, ECX = scene), four on the stack, and the function removes those four itself ("ret 16").
// So we write two tiny assembly functions:
//   hookDrawSprite  – the detour MinHook jumps to: copies EAX/ECX and the stack arguments into a
//                     normal C call of onDrawSprite(), then returns with "ret 16" like the original.
//   callOrigDraw    – the other direction: a normal C function that loads EAX/ECX and pushes the
//                     stack arguments, then calls the original through the trampoline.
// Stack layout after "push ebp; mov ebp, esp" (each slot 4 bytes):
//   [ebp+0] saved ebp   [ebp+4] return address   [ebp+8] first stack argument   [ebp+12] second …
// Arguments are pushed in reverse order, so the last push is the first C parameter.
asm(R"(
.intel_syntax noprefix
.globl _callOrigDraw
_callOrigDraw:                      # cdecl(scene, y, layer, x, sprite, frame) → original
    push ebp
    mov  ebp, esp
    push dword ptr [ebp+28]         # frame
    push dword ptr [ebp+24]         # sprite
    push dword ptr [ebp+20]         # x
    push dword ptr [ebp+16]         # layer
    mov  eax, [ebp+12]              # y
    mov  ecx, [ebp+8]               # scene
    call dword ptr [_g_origDrawSprite]
    pop  ebp
    ret
.globl _hookDrawSprite
_hookDrawSprite:                    # called by the game → cdecl onDrawSprite(scene, y, ...)
    push ebp
    mov  ebp, esp
    push dword ptr [ebp+20]         # frame
    push dword ptr [ebp+16]         # sprite
    push dword ptr [ebp+12]         # x
    push dword ptr [ebp+8]          # layer
    push eax                        # y
    push ecx                        # scene
    call _onDrawSprite
    add  esp, 24
    pop  ebp
    ret  16
.att_syntax
)");

static int g_hatsLogged = 0;

// In-game hotkey (ToggleKey, default Ctrl+H): switches hats on/off while playing.
// W:A has no "key pressed" event we hook, so we simply ask Windows for the key state now and then
// (GetAsyncKeyState = is the key down at this moment?). This runs inside the draw hook, i.e. many
// thousand times per frame, so we only look every 30 ms. "Edge detection": we act when the key goes
// from up to down, not while it is held – otherwise one press would toggle back and forth.
// Only when the game window is in front: keys typed into other programs must not switch hats.
// Purely local drawing, so toggling can never desync an online game or a replay.
static void pollToggleKey() {
    if (!g_config.toggleVk) return;
    static DWORD lastPoll = 0;
    static bool wasDown = false;
    DWORD now = GetTickCount();
    if (now - lastPoll < 30) return;
    lastPoll = now;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (pid != GetCurrentProcessId()) { wasDown = false; return; }
    auto held = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };   // high bit = down now
    bool down = held(g_config.toggleVk) &&
                held(VK_CONTROL) == g_config.toggleCtrl &&
                held(VK_MENU) == g_config.toggleAlt &&         // VK_MENU = Alt
                held(VK_SHIFT) == g_config.toggleShift;
    if (down && !wasDown) {
        g_config.hatsEnabled = !g_config.hatsEnabled;
        logf("hotkey: hats %s\n", g_config.hatsEnabled ? "on" : "off");
    }
    wasDown = down;
}


// Called for every sprite the game draws (thousands per frame). First draw the original sprite,
// then – if it is a worm sprite and the worm has a hat – queue the hat sprite right after it.
// x, y are 16.16 fixed point world coordinates: 0x00018000 = 1.5 px (see docs/concepts.md).
extern "C" DWORD __cdecl onDrawSprite(DWORD scene, DWORD y, DWORD layer, DWORD x, DWORD sprite, DWORD frame) {
    DWORD ret = callOrigDraw(scene, y, layer, x, sprite, frame);
    static unsigned drawCalls = 0;
    if (++drawCalls == 1) { logPalettes("at the first sprite draw"); dumpSpritePalette(); }
    else if (drawCalls == 20000) logPalettes("after 20000 sprite draws");
    pollToggleKey();
    if (!g_config.hatsEnabled) return ret;

    int id = (int)(sprite & 0xFFFF);              // low 16 bits: sprite id, higher bits: flags
    if (id >= (int)g_anchorsById.size() || !g_anchorsById[id]) return ret;   // not a worm sprite
    const SpriteAnchors &sa = *g_anchorsById[id];
    int n = (int)sa.frames.size();
    if (!n) return ret;
    // Frame choice as in the game (0x4FAD30): progress 0..0xFFFF; looping sprites (header flag 1: walk,
    // slide …) wrap, all others clamp – aim animations get exactly 0x10000 at straight up (last frame),
    // the backflip runs on past 1.0 while the worm is still in the air (stays on the last frame).
    // Ping-pong sprites (flag 2: breathing, blinking …) play forwards and back within one cycle.
    long p = (long)frame;
    // Before that, BlitSprite (0x56B080, 3.8.1) looks at flag bits of the sprite id:
    //  0x0800000 "reverse": play backwards, p → 0x10000 − p (a worm putting a weapon away; WormForge
    //            SPRITE_REVERSE). Sprites 0x1D5–0x1D7 also scale by 8/9 – not worm sprites, left out here.
    //  0x1000000 "quarter turns": p is an angle (0x10000 = a full turn). t = 4·p + 0x8000 → quarter
    //            q = (t >> 16) mod 4, new progress t & 0xFFFF. Quarter 2 is drawn as it is, the others
    //            turned by 90°/180°/270° (blit modes 0xC/0x8/0x4). Used by wbungee: the sprite's frames
    //            cover ±45° around hanging upside down, bigger swings are the same frames turned.
    //            Example: p = 0x18000 (1.5 turns, straight down) → t = 0x68000 → q = 2, p = 0x8000 → frame 8.
    DWORD spriteFlags = sprite & 0xFFFF0000;
    if (spriteFlags & 0x800000) p = 0x10000 - p;
    int quarter = 0;                                  // extra turn of the drawn sprite, in quarters ccw
    if (spriteFlags & 0x1000000) {
        long t = p * 4 + 0x8000;
        quarter = (int)(((t >> 16) % 4 + 4) % 4) - 2;   // −2 = 180°, −1 / +1 = ∓90°
        p = t & 0xFFFF;
    }
    if (sa.animFlags & 1) p &= 0xFFFF;
    else if (p < 0) p = 0;
    else if (p >= 0x10000) p = 0xFFFF;
    if (sa.animFlags & 2) { p = (p & 0xFFFF) * 2; if (p >= 0x10000) p = 0x1FFFE - p; }
    if (sa.count > 0 && sa.count < n) n = sa.count;
    // progress × frame count, then drop the 16 fraction bits: e.g. p = 0x8000 (half way), n = 10 → 5.
    // (p < 2^16 and n is small, so 32 bits would do – the 64-bit intermediate is just headroom.)
    int f = (int)(((unsigned long long)p * n) >> 16);
    if (sa.roundNearest) { f = (int)(((unsigned long long)p * n + 0x8000) >> 16); if (f == n) f = 0; }
    if (f >= n) f = n - 1;
    const Anchor &a = sa.frames[f];
    if (a.visible == 0) return ret;
    static int turnsLogged = 0;   // log the turned quarters seen (the mirror order at ±90° is not verified yet)
    if (quarter && turnsLogged < 40) {
        turnsLogged++;
        logf("turned sprite %s: flags 0x%08lX frame 0x%05lX → quarter %+d, frame %d/%d\n",
             g_spriteNames[id].c_str(), spriteFlags, frame, quarter, f, n);
    }

    if (!g_renderingHat || g_renderingHat->spriteId < 0) return ret;   // no hat / sprite not loaded
    const Hat &hat = *g_renderingHat;

    // Hat centre = hat-line centre + the hat's offset in head coordinates, relative to the sprite
    // centre. The game positions a sprite by its centre, so we measure from the cell centre.
    // The head's axes for a line tilted by `angle` (counter-clockwise, screen y pointing down):
    //   up      = (-sin, -cos): at 0° straight up (0, -1), at 90° to the left (-1, 0)
    //   forward = (-cos, +sin): at 0° to the left (-1, 0) – worm sprites look left – at 90° down
    // (both are the 0° vectors turned by `angle`). Mirroring the worm flips x below, which turns
    // "forward" to the right with it.
    bool mirrored = (sprite & 0x40000) != 0;
    // Line centre relative to the sprite centre; a turned sprite (quarter ≠ 0) turns it around the centre.
    // Turning (x, y) by θ counter-clockwise on screen (y down): (x·cosθ + y·sinθ, −x·sinθ + y·cosθ).
    double cx = a.mx - sa.width / 2.0, cy = a.my - sa.height / 2.0, angle = a.angle + 90.0 * quarter;
    if (quarter) {
        double qr = 90.0 * quarter * 3.14159265358979 / 180.0, qs = std::sin(qr), qc = std::cos(qr);
        double tx = cx * qc + cy * qs, ty = -cx * qs + cy * qc;
        cx = tx; cy = ty;
    }
    double rad = angle * 3.14159265358979 / 180.0, s = std::sin(rad), c = std::cos(rad);
    double dx = cx - s * hat.offsetY - c * hat.offsetX;
    double dy = cy - c * hat.offsetY + s * hat.offsetX;
    if (mirrored) dx = -dx;
    // The worm's position has 16 fractional bits; the game rounds worm and hat separately. With a
    // fractional offset (x.5 – typical for brow-line centres) the hat would jump 1 px against the worm
    // depending on the worm's sub-pixel position (walking, sliding) → keep the offset whole.
    if (g_config.snapToPixel) { dx = std::round(dx); dy = std::round(dy); }
    // pixels → 16.16: multiply by 65536 (= 1 << 16) and add to the worm's own position
    long hx = (long)x + std::lround(dx * 65536.0);
    long hy = (long)y + std::lround(dy * 65536.0);

    // Rotation frame: base frame at 0°; a counter-clockwise angle steps against `direction`.
    // Example: 32 frames → 11.25° per frame; angle 30° → 3 steps; own hats (Direction=-1, frames
    // counter-clockwise) → frame 0 + 3. The second line keeps the result in 0 … frames−1 (C's %
    // can return negative numbers). The hat sprite is not animated, so we ask for the *middle* of
    // frame `step` as animation progress: (step + 0.5) / frames in 16.16.
    int step = hat.baseFrame - hat.direction * (int)std::lround(angle / (360.0 / hat.frames));
    step = ((step % hat.frames) + hat.frames) % hat.frames;
    DWORD hatFrame = (DWORD)((step * 65536 + 32768) / hat.frames);
    DWORD hatSprite = (DWORD)hat.spriteId | (sprite & 0x40000);   // mirror like the worm

    if (g_hatsLogged < g_config.logHats) {
        g_hatsLogged++;
        logf("hat %s on %s frame %d/%d angle %.1f mirrored %d step %d\n", hat.name.c_str(),
             g_spriteNames[id].c_str(), f, n, angle, mirrored, step);
    }
    // queue the hat: same scene, layer shifted so it is drawn after (in front of) the worm
    callOrigDraw(scene, (DWORD)hy, layer + g_config.layerDelta, (DWORD)hx, hatSprite, hatFrame);
    return ret;
}

// ================================================================ own hat sprites
extern "C" void *g_origOpenVfs;
void *g_origOpenVfs = nullptr;
static void *(__cdecl *g_gameMalloc)(size_t) = nullptr;   // the game's allocator (sprite data is freed by the game)
static BYTE *g_processSprite = nullptr;                    // ProcessSprite entry (through all hooks)
extern "C" DWORD __cdecl onOpenVfs(const char *fileName, BYTE *sprite, DWORD palette);
extern "C" DWORD __cdecl callProcessSprite(BYTE *sprite, DWORD palette, void *data, void *fn);
extern "C" void hookOpenVfs();

// OpenVfsReader: file name in EAX, archive in ECX, stack: sprite object, palette; callee pops 8.
// The thunk asks onOpenVfs() first; if it returns non-zero the sprite was ours and is done,
// otherwise the original runs with the untouched registers and arguments (game sprites).
// "1f" means "the next label 1 forward" – a local label of the GNU assembler.
asm(R"(
.intel_syntax noprefix
.globl _hookOpenVfs
_hookOpenVfs:
    push ebp
    mov  ebp, esp
    push ecx                        # [ebp-4] archive
    push eax                        # [ebp-8] file name
    push dword ptr [ebp+12]         # palette
    push dword ptr [ebp+8]          # sprite
    push eax
    call _onOpenVfs
    add  esp, 12
    test eax, eax
    jnz  1f
    mov  eax, [ebp-8]
    mov  ecx, [ebp-4]
    push dword ptr [ebp+12]
    push dword ptr [ebp+8]
    call dword ptr [_g_origOpenVfs]
1:  mov  esp, ebp
    pop  ebp
    ret  8
.globl _callProcessSprite
_callProcessSprite:                 # cdecl(sprite, palette, data, fn) → ProcessSprite(EAX, ECX, push data)
    push ebp
    mov  ebp, esp
    mov  eax, [ebp+8]
    mov  ecx, [ebp+12]
    push dword ptr [ebp+16]
    call dword ptr [ebp+20]
    mov  esp, ebp
    pop  ebp
    ret
.att_syntax
)");

// Palette object (0x5412B0, "colour → slot"): +0x4 + 4*slot colour (R | G<<8 | B<<16), +0x504 WORD
// free slots, +0x506 free list, +0x606 WORD used count, +0x608 used slot list. A sprite colour
// must match a used colour exactly or take a free slot – when the palette is full the result is
// slot -1 (255, drawn white). So: replace colours that would not fit by the nearest used colour.
// free slots taken by hats so far in this game – HatColourSlots is a budget for *all* hats together
// (a colour another hat already brought in matches exactly and costs nothing)
static int g_hatSlotsTaken = 0;
static void fitPalette(BYTE *spr, long size, BYTE *pal) {
    if (size < 12 || !pal || wk::readable(pal, 0x710) < 0x710) return;
    int n = *(WORD *)(spr + 10);
    if (12 + 3 * n > size) return;
    int used = *(short *)(pal + 0x606), freeSlots = *(WORD *)(pal + 0x504);
    if (used < 0 || used > 256) return;
    int exact = 0, fresh = 0, replaced = 0;
    for (int i = 0; i < n; i++) {
        BYTE *c = spr + 12 + 3 * i;
        DWORD rgb = c[0] | c[1] << 8 | c[2] << 16;
        int best = -1;
        long bestD = 0x7FFFFFFF;
        // nearest used colour by weighted RGB distance (cheap; the offline tool hat2spr.py does it
        // properly in CIELAB – this is only the in-game safety net)
        for (int k = 0; k < used; k++) {
            DWORD q = *(DWORD *)(pal + 4 + 4 * pal[0x608 + k]) & 0xFFFFFF;
            if (q == rgb) { best = -2; break; }
            int dr = (int)(q & 0xFF) - c[0], dg = (int)(q >> 8 & 0xFF) - c[1], db = (int)(q >> 16 & 0xFF) - c[2];
            long d = 3L * dr * dr + 4L * dg * dg + 2L * db * db;      // rough perceptual weights
            if (d < bestD) { bestD = d; best = pal[0x608 + k]; }
        }
        if (best == -2) { exact++; continue; }
        // free slots stay for the game's own sprites loaded later (they have no fallback → white)
        if (g_config.hatColourSlots > g_hatSlotsTaken && freeSlots > 0) { freeSlots--; fresh++; g_hatSlotsTaken++; continue; }
        if (best >= 0) {
            DWORD q = *(DWORD *)(pal + 4 + 4 * best);
            c[0] = q & 0xFF; c[1] = q >> 8 & 0xFF; c[2] = q >> 16 & 0xFF;
            replaced++;
        }
    }
    logf("  palette: %d colours exact, %d new slots, %d replaced by the nearest game colour (%d used, %d free)\n",
         exact, fresh, replaced, used, *(WORD *)(pal + 0x504));
}

// Loads a hat sprite from our data folder instead of a game archive. Returns 0 for every name that
// is not ours ("wkhatfun:" prefix), so the game's own loader takes over. The file buffer must come
// from the game's own malloc, because the game frees it later with its own free().
extern "C" DWORD __cdecl onOpenVfs(const char *fileName, BYTE *sprite, DWORD palette) {
    if (!fileName || strncmp(fileName, CUSTOM_PREFIX, sizeof CUSTOM_PREFIX - 1)) return 0;
    std::string path = g_paths.dataDir + "\\" + (fileName + sizeof CUSTOM_PREFIX - 1);
    if (!g_gameMalloc || !g_processSprite) { logf("custom sprite %s: loader incomplete\n", fileName); return 0; }
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) { logf("custom sprite %s: file %s not found\n", fileName, path.c_str()); return 0; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    size_t alloc = ((size + 3) & ~3) + 0x20;        // as the game does
    BYTE *buf = (BYTE *)g_gameMalloc(alloc);
    if (!buf) { fclose(f); return 0; }
    memset(buf, 0, alloc);
    size_t got = fread(buf, 1, size, f);
    fclose(f);
    if ((long)got != size || size < 16 || memcmp(buf, "SPR\x1a", 4)) {
        logf("custom sprite %s: not a sprite file\n", fileName);
        return 0;                                   // (buffer leaks – only on broken files)
    }
    *(BYTE **)(sprite + 0x6C) = buf;
    fitPalette(buf, size, (BYTE *)palette);
    const char *prevLoading = g_loadingFile;
    g_loadingFile = fileName;
    DWORD r = callProcessSprite(sprite, palette, buf, g_processSprite);
    g_loadingFile = prevLoading;
    logf("custom sprite %s: %ld bytes → ProcessSprite %lu\n", fileName, size, r);
    {   // research: palette remap – which global indices did our colours get?
        BYTE *table = *(BYTE **)(sprite + 0x28), *data = *(BYTE **)(sprite + 0x64);
        if (table && data) {
            int w = *(WORD *)(table + 8) - *(WORD *)(table + 4), h = *(WORD *)(table + 10) - *(WORD *)(table + 6);
            int hist[256] = {0};
            for (int k = 0; k < w * h; k++) hist[data[*(DWORD *)table + k]]++;
            std::string line;
            char b[24];
            for (int c = 0; c < 256; c++) if (hist[c]) { snprintf(b, sizeof b, " %d:%d", c, hist[c]); line += b; }
            logf("  frame 0 %dx%d, index:count%s\n", w, h, line.c_str());
            BYTE *pal = *(BYTE **)(sprite + 0x68);
            logf("  +0x68 %p, +0x14 %u, +0x10 %u\n", pal, *(WORD *)(sprite + 0x14), *(WORD *)(sprite + 0x10));
        }
    }
    return r;
}

// research: fill level of the palette objects 1..3 (see fitPalette for the layout)
static void logPalettes(const char *when) {
    if (!g_display) return;
    std::string line;
    for (int i = 1; i <= 3; i++) {
        BYTE *pal = *(BYTE **)(g_display + 0x311C + 4 * i);
        char b[64];
        if (!pal || wk::readable(pal, 0x710) < 0x710) snprintf(b, sizeof b, "  #%d -", i);
        else snprintf(b, sizeof b, "  #%d %p used %d free %d", i, pal, *(short *)(pal + 0x606), *(WORD *)(pal + 0x504));
        line += b;
    }
    logf("palettes %s:%s\n", when, line.c_str());
}

// research: write the used colours of palette #1 (sprites) to log\palette1.txt (one "r g b" per line,
// sorted by slot) – the colour set hats must be built from
static void dumpSpritePalette() {
    if (!g_display) return;
    BYTE *pal = *(BYTE **)(g_display + 0x311C + 4);
    if (!pal || wk::readable(pal, 0x710) < 0x710) return;
    FILE *f = fopen((g_paths.dataDir + "\\log\\palette1.txt").c_str(), "w");
    if (!f) return;
    int used = *(short *)(pal + 0x606);
    fprintf(f, "; palette #1 (sprites): %d used, %d free – slot r g b\n", used, *(WORD *)(pal + 0x504));
    for (int k = 0; k < used; k++) {
        int slot = pal[0x608 + k];
        DWORD c = *(DWORD *)(pal + 4 + 4 * slot);
        fprintf(f, "%d %d %d %d\n", slot, (int)(c & 0xFF), (int)(c >> 8 & 0xFF), (int)(c >> 16 & 0xFF));
    }
    fclose(f);
}

static void loadCustomHats(DWORD display, DWORD edx, int palette, int a4, int vfs) {
    logf("custom hats into palette #%d\n", palette);
    syncGameStarted();
    g_matchTeams.clear();
    // Worm objects of the last game are gone; a new worm may get the same address again. With the old entry
    // (same names) updateWormInfo would return early – the team would be missing in g_matchTeams (/hat in a
    // match) and an unnamed worm would keep the old hat for a few frames. (Per-match lesson from wkBallisticHistory.)
    g_worms.clear();
    g_hatSlotsTaken = 0;
    if (!g_origOpenVfs) return;
    // Only hats somebody actually wears (our team list, what other players sent, the default and the
    // easter egg), most important first: if the ids run out, worm-specific hats go before team hats.
    // Hats that share a sprite file share its id.
    std::vector<std::string> order = {g_config.defaultHat, g_config.easterEggHat};
    for (auto &[team, t] : g_config.teams) order.push_back(t.hat);
    for (auto &[team, byNick] : g_remoteTeams)
        for (auto &[nick, t] : byNick) order.push_back(t.hat);
    for (auto &[team, t] : g_config.teams)
        for (auto &[worm, hat] : t.worms) order.push_back(hat);
    for (auto &[team, byNick] : g_remoteTeams)
        for (auto &[nick, t] : byNick)
            for (auto &[worm, hat] : t.worms) order.push_back(hat);
    // last: hats hidden by /hat block or a [Player:] rule whose files are here – loaded but not shown,
    // so unblocking during the match works at once
    std::set<std::string> extra;
    for (auto &[team, byNick] : g_remoteAll)
        for (auto &[nick, t] : byNick) {
            extra.insert(t.hat);
            for (auto &[worm, hat] : t.worms) extra.insert(hat);
        }
    for (const std::string &name : extra) {
        auto it = g_config.hats.find(name);
        if (it == g_config.hats.end() || it->second.sprite.compare(0, sizeof CUSTOM_PREFIX - 1, CUSTOM_PREFIX)) continue;
        std::string path = g_paths.dataDir + "\\" + it->second.sprite.substr(sizeof CUSTOM_PREFIX - 1);
        if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES) order.push_back(name);
    }
    static std::set<int> ourIds;                    // ids we used (in this or an earlier game)
    int highestForeign = 0;                         // highest id loaded by the game or other modules
    for (auto &[i, file] : g_spriteNames)
        if (!ourIds.count(i)) highestForeign = std::max(highestForeign, i);
    logf("highest sprite id of the game/other modules: %d\n", highestForeign);
    std::map<std::string, int> idOfSprite;
    for (auto &[name, hat] : g_config.hats)        // ids of the last game are void now
        if (!hat.sprite.compare(0, sizeof CUSTOM_PREFIX - 1, CUSTOM_PREFIX)) hat.spriteId = -1;
    int id = CUSTOM_ID_BASE;
    std::set<std::string> done;
    for (const std::string &name : order) {
        auto it = g_config.hats.find(name);
        if (it == g_config.hats.end() || !done.insert(name).second) continue;
        Hat &hat = it->second;
        if (hat.sprite.compare(0, sizeof CUSTOM_PREFIX - 1, CUSTOM_PREFIX)) continue;
        auto known = idOfSprite.find(hat.sprite);
        if (known != idOfSprite.end()) { hat.spriteId = known->second; continue; }
        while (id <= CUSTOM_ID_LAST && g_spriteNames.count(id) && !ourIds.count(id)) id++;   // taken by someone else
        if (id > CUSTOM_ID_LAST) { logf("too many custom hats – %s not loaded\n", name.c_str()); continue; }
        DWORD ok = origLoadSprite(display, edx, palette, id, a4, vfs, hat.sprite.c_str());
        logf("custom hat %s → id %d: %s\n", name.c_str(), id, ok ? "loaded" : "FAILED");
        if (ok) {
            idOfSprite[hat.sprite] = id;
            hat.spriteId = id;
            g_spriteNames[id] = hat.sprite;
            ourIds.insert(id);
        }
        id++;
    }
}

// ================================================================ labels above the worm
// Name, team name, health and the jetpack fuel number are all drawn by one function of the game
// (DrawWormLabels, 0x50FDC0 in 3.8.1; found via rUNaW4y's wkRGBA, which watches its three draw calls).
// It takes the worm in ESI, reads the worm's position (+0x84 x, +0x88 y, 16.16) once at the start and
// places every label relative to that y: the lowest label sits centred 25 px above the worm, the
// others one text row (17 px, 25 px with the bigger font) higher each. A big hat reaches into them.
//
// The fix: just before the game draws the labels we move the worm's y up by the hat's height, let
// the game do its usual work, and put the exact old value back right after. The labels move as a
// whole, the game's own layout logic (which labels are on, fuel shown or not, font size) stays.
// Writing to the worm object sounds risky, but it is only for the duration of a drawing call on the
// same thread, nothing in between reads it, and the restored value is bit for bit the old one –
// the simulation never sees it, so no desync and replays stay the same.
//
// How far up? Fixed per hat (from the upright hat frame on the standing worm), not per animation
// frame – otherwise the labels would bob with the worm's breathing.

// Per sprite file: how far each frame's visible pixels reach above the sprite's centre (px).
// ProcessSprite leaves a table of the frames' bounding boxes in the sprite object: +0x0E WORD cell
// height, +0x16 WORD frame count, +0x28 frame table (12 bytes each: DWORD bitmap offset, WORD x1, y1,
// x2, y2 – the box of the non-transparent pixels inside the cell).
static std::map<std::string, std::vector<int>> g_frameTops;
static void noteFrameTops(const char *file, BYTE *sprite) {
    if (wk::readable(sprite, 0x70) < 0x70) return;
    int cellH = *(WORD *)(sprite + 0x0E), n = *(WORD *)(sprite + 0x16);
    BYTE *table = *(BYTE **)(sprite + 0x28);
    if (!table || n <= 0 || n > 4096 || wk::readable(table, 12 * n) < (size_t)(12 * n)) return;
    std::vector<int> tops(n);
    for (int i = 0; i < n; i++) tops[i] = cellH / 2 - *(WORD *)(table + 12 * i + 6);
    g_frameTops[file] = std::move(tops);
}

static DWORD g_labelRowTable = 0;   // the game's text row heights: [1] normal font, [2] big font

// Pixels to move the labels of a worm with this hat up (0 = leave them).
static int labelLift(BYTE *worm, const Hat *hat) {
    if (!g_config.liftLabels || !g_config.hatsEnabled || !hat || hat->spriteId < 0) return 0;
    if (hat->labelLift >= 0) return hat->labelLift;   // set by hand in hat.ini
    // where the hat line sits on the standing worm: highest line of the breathing animation
    static double lineAbove = -1;
    if (lineAbove < 0) {
        auto it = g_anchors.find("wbrth1.spr");
        if (it == g_anchors.end() || it->second.frames.empty()) return 0;
        double best = 0;
        for (const Anchor &a : it->second.frames)
            if (a.visible) best = std::max(best, it->second.height / 2.0 - a.my);
        lineAbove = best;
        logf("labels: hat line of the standing worm %.1f px above its centre\n", lineAbove);
    }
    auto tops = g_frameTops.find(hat->sprite);
    if (tops == g_frameTops.end() || tops->second.empty()) return 0;
    int frame = std::clamp(hat->baseFrame, 0, (int)tops->second.size() - 1);
    double hatTop = lineAbove + hat->offsetY + tops->second[frame];   // px above the worm's centre
    // bottom edge of the lowest label: centred 25 px up, half a text row tall
    // (font flag: the same pointer chain the game's function reads, [[[worm+0x2C]+0x24]+0xF380])
    int row = 17;
    if (g_labelRowTable) {
        BYTE *world = *(BYTE **)(worm + 0x2C), *game = world ? *(BYTE **)(world + 0x24) : nullptr;
        bool bigFont = game && wk::readable(game + 0xF380, 4) == 4 && *(DWORD *)(game + 0xF380);
        row = ((int *)g_labelRowTable)[bigFont ? 2 : 1];
    }
    double labelBottom = 25 - row / 2.0;
    int lift = (int)std::ceil(hatTop + g_config.labelGap - labelBottom);
    lift = std::clamp(lift, 0, g_config.maxLabelLift);
    static std::set<std::pair<const Hat *, int>> logged;
    if (logged.insert({hat, lift}).second)
        logf("labels: hat %s reaches %.1f px above the worm, labels %.1f px → up %d px (max %d)\n",
             hat->name.c_str(), hatTop, labelBottom, lift, g_config.maxLabelLift);
    return lift;
}

// Called by the thunk with the worm; returns how far to move it up for the labels (16.16).
extern "C" DWORD __cdecl onWormLabels(BYTE *worm) {
    auto it = g_worms.find(worm);
    if (it == g_worms.end()) return 0;
    return (DWORD)labelLift(worm, it->second.hat) << 16;
}

extern "C" void hookWormLabels();
extern "C" void *g_origWormLabels;
void *g_origWormLabels = nullptr;

// DrawWormLabels: worm in ESI, no stack arguments, plain "ret"; keeps EBX, ESI, EDI, EBP.
// EBX holds the original y while the game draws (the game's function saves and restores EBX).
asm(R"(
.intel_syntax noprefix
.globl _hookWormLabels
_hookWormLabels:
    push esi
    call _onWormLabels              # cdecl: EAX = lift (16.16); ESI survives (callee-saved)
    add  esp, 4
    test eax, eax
    jz   1f
    push ebx
    mov  ebx, [esi+0x88]            # worm y
    sub  [esi+0x88], eax            # up = smaller y
    call dword ptr [_g_origWormLabels]
    mov  [esi+0x88], ebx            # exact old value back
    pop  ebx
    ret
1:  jmp  dword ptr [_g_origWormLabels]
.att_syntax
)");

// ================================================================ sprite pixels (headwear masks)
// Sprite object (wkJellyWorm/wkTerrainSync Sprites.h): +0x16 WORD frame count, +0x28 frame table
// (12 bytes: DWORD bitmap offset, WORD x1, y1, x2, y2), +0x64 pixel data (8 bit, index 0 =
// transparent). Finding 2026-11-25: after ProcessSprite the bitmap is decompressed, but its palette
// indices are remapped → every frame is checked against the CRC32 of its *shape* before it is touched.
extern "C" void __cdecl onSpriteProcessed(BYTE *sprite);
extern "C" void hookProcessSprite();
extern "C" void *g_origProcessSprite;
void *g_origProcessSprite = nullptr;

// ProcessSprite: sprite in EAX, palette in ECX, file data on the stack, callee pops 4 bytes.
asm(R"(
.intel_syntax noprefix
.globl _hookProcessSprite
_hookProcessSprite:
    push ebp
    mov  ebp, esp
    push eax                        # [ebp-4] sprite
    push dword ptr [ebp+8]          # file data
    call dword ptr [_g_origProcessSprite]   # EAX/ECX unchanged → original arguments
    push eax                        # return value
    push dword ptr [ebp-4]
    call _onSpriteProcessed
    add  esp, 4
    pop  eax
    mov  esp, ebp
    pop  ebp
    ret  4
.att_syntax
)");

// CRC32 of the frame's shape (1 = opaque, 0 = transparent): ProcessSprite remaps the palette
// indices into the game's global palette, only index 0 (transparent) stays as in the file.
static unsigned shapeCrc(const BYTE *p, size_t n) {
    unsigned c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i] ? 1 : 0;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return ~c;
}

extern "C" void __cdecl onSpriteProcessed(BYTE *sprite) {
    if (g_loadingFile && sprite) noteFrameTops(g_loadingFile, sprite);
    if (!g_config.hideHeadwear || !g_loadingFile || !sprite) return;
    auto it = g_masks.find(g_loadingFile);
    if (it == g_masks.end()) return;
    if (wk::readable(sprite, 0x70) < 0x70) { logf("mask %s: sprite object %p not readable\n", g_loadingFile, sprite); return; }
    int nframes = *(WORD *)(sprite + 0x16);
    BYTE *table = *(BYTE **)(sprite + 0x28), *data = *(BYTE **)(sprite + 0x64);
    logf("mask %s: sprite %p, %d frames, table %p, data %p (+0x60 %p, +0x68 %p)\n", g_loadingFile, sprite,
         nframes, table, data, *(void **)(sprite + 0x60), *(void **)(sprite + 0x68));
    if (!table || !data || wk::readable(table, 12 * nframes) < (size_t)(12 * nframes)) return;
    int patched = 0;
    for (const FrameMask &m : it->second) {
        if (m.frame >= nframes) continue;
        BYTE *e = table + 12 * m.frame;
        DWORD off = *(DWORD *)e;
        int w = *(WORD *)(e + 8) - *(WORD *)(e + 4), h = *(WORD *)(e + 10) - *(WORD *)(e + 6);
        BYTE *px = data + off;
        size_t size = (size_t)m.w * m.h;
        bool readable = w == m.w && h == m.h && wk::readable(px, size) == size;
        unsigned crc = readable ? shapeCrc(px, size) : 0;
        if (!readable || crc != m.crc) {
            logf("  frame %d: offset 0x%lX size %dx%d (expected %dx%d), crc %08X (expected %08X) – NOT patched; "
                 "first bytes %02X %02X %02X %02X %02X %02X %02X %02X\n", m.frame, off, w, h, m.w, m.h, crc, m.crc,
                 readable ? px[0] : 0, readable ? px[1] : 0, readable ? px[2] : 0, readable ? px[3] : 0,
                 readable ? px[4] : 0, readable ? px[5] : 0, readable ? px[6] : 0, readable ? px[7] : 0);
            continue;
        }
        for (int k : m.pixels)
            if (k >= 0 && (size_t)k < size) px[k] = 0;
        patched++;
    }
    logf("  %d of %u frames patched\n", patched, (unsigned)it->second.size());
}

// ================================================================ installation
static void hook(const char *name, DWORD target, void *detour, void **original) {
    wk::createEnableHook(name, target, detour, original);
}

// Patterns: the bytes at the start of each game function; mask 'x' = this byte must match, '?' = any
// byte (addresses and offsets inside instructions, which differ between builds). See scan.cpp.
void installHooks() {
    DWORD addrLoadSprite = scanPattern("LoadSpriteFromVFS",
        "\x55\x8B\x6C\x24\x0C\xF7\xC5\x00\x00\x00\x00\x56\x8B\xF1\x74\x0A\x5E\xB8\x00\x00\x00\x00\x5D\xC2\x14\x00\x53\x8B\x5C\x24\x10\x8D\x43\xFF\x83\xF8\x02\x0F\x87\x00\x00\x00\x00\x83\xBC\x9E\x00\x00\x00\x00\x00\x0F\x84\x00\x00\x00\x00",
        "??????x????xxxxxxx????xxxxxxxxxxxxxxxxx????xxx?????xx????");
    // DrawSpriteGlobal and DrawSpriteLocal share their first bytes; Local follows Global at +0x80.
    DWORD addrDrawGlobal = scanPattern("DrawSpriteGlobal",
        "\x8B\x91\x00\x00\x00\x00\x81\xFA\x00\x00\x00\x00\x56\x57\x8B\x7C\x24\x10\x8B\xF0\x7D\x5B\x8B\x01\x83\xC0\xE8\x78\x54\x89\x01\x8D\x44\x08\x04\x89\x84\x91\x00\x00\x00\x00\x8B\x91\x00\x00\x00\x00",
        "??????xx????xxxxxxxxxxxxxxxxxxxxxxxxxx????xx????");
    DWORD addrWormCtor = scanPattern("ConstructCTaskWorm",
        "\x6A\xFF\x68\x00\x00\x00\x00\x64\xA1\x00\x00\x00\x00\x50\x64\x89\x25\x00\x00\x00\x00\x83\xEC\x14\x8B\x44\x24\x28\x53\x55\x8B\x6C\x24\x2C\x56\x57\x6A\x03\x6A\x02\x50\x55\xE8\x00\x00\x00\x00\x8B\x54\x24\x3C\x8B\x74\x24\x44\x69\xD2\x00\x00\x00\x00",
        "???????xx????xxxx????xxxxxxxxxxxxxxxxxxxxxx????xxxxxxxxxx????");

    DWORD addrProcessSprite = scanPattern("ProcessSprite",   // pattern from wkJellyWorm
        "\x51\x8B\x54\x24\x08\x53\x55\x8B\x2D\x00\x00\x00\x00\x56\x8D\x72\x04\x83\xC6\x04\x57\x8B\xF8\x8B\x46\xFC\x01\x05\x00\x00\x00\x00\x89\x77\x60\x0F\xB7\x1E\x83\xC6\x02\x89\x77\x68\x66\x89\x5F\x14",
        "??????xxx????xxxxxxxxxxxxxxx????xxxxxxxxxxxxxxxx");

    hook("LoadSpriteFromVFS", addrLoadSprite, (void *)&hookLoadSprite, (void **)&origLoadSprite);
    hook("ProcessSprite", addrProcessSprite, (void *)&hookProcessSprite, &g_origProcessSprite);
    g_processSprite = (BYTE *)addrProcessSprite;
    DWORD addrOpenVfs = scanPattern("LoadSprite_OpenVfsReader",   // pattern from wkJellyWorm
        "\x55\x8B\x6C\x24\x08\x56\x57\x8B\xF1\x56\x8B\xF8\xE8\x00\x00\x00\x00\x85\xC0\x74\x11\x8B\x16\x8B\x40\x04\x8B\x52\x08\x50\x8B\xCE\xFF\xD2\x85\xC0\x75\x57",
        "??????xxxxxxx????xxxxxxxxxxxxxxxxxxxxx");
    // the game's malloc: "add eax, 0x20; push eax; call malloc" inside OpenVfsReader (+0x4A)
    // "call" is E8 followed by a 32-bit offset *relative to the next instruction*: target =
    // address of the call + 5 (length of the instruction) + offset. We check the expected bytes
    // first, so a different game build is detected instead of jumping somewhere random.
    if (addrOpenVfs && !memcmp((BYTE *)addrOpenVfs + 0x4A, "\x83\xC0\x20\x50\xE8", 5)) {
        BYTE *call = (BYTE *)addrOpenVfs + 0x4E;
        g_gameMalloc = (void *(__cdecl *)(size_t))(call + 5 + *(int32_t *)(call + 1));
        logf("game malloc at %p\n", (void *)g_gameMalloc);
        hook("LoadSprite_OpenVfsReader", addrOpenVfs, (void *)&hookOpenVfs, &g_origOpenVfs);
    } else if (addrOpenVfs) logf("OpenVfsReader: unexpected code – no custom sprites\n");
    if (addrDrawGlobal)
        hook("DrawSpriteLocal", addrDrawGlobal + 0x80, (void *)&hookDrawSprite, &g_origDrawSprite);
    if (addrWormCtor) {
        // The constructor writes the class's vtable address into every new worm object
        // ("mov [ebp], <vtable>"); the 4 bytes at +0x49 are that address. Entry 2 of the vtable
        // is the message handler (virtual functions are called through this table).
        DWORD *vtable = *(DWORD **)(addrWormCtor + 0x49);   // "mov [ebp], vtable" inside the constructor
        logf("CTaskWorm vtable at %p, HandleMessage at 0x%08lX\n", vtable, vtable[2]);
        hook("CTaskWorm::HandleMessage", vtable[2], (void *)&hookWormHandleMessage, (void **)&origWormHandleMessage);
    }
    // DrawWormLabels: first bytes may be hooked by others → skipped; the row table address is a wildcard
    DWORD addrWormLabels = scanPattern("DrawWormLabels",
        "\x81\xEC\x28\x01\x00\x00\x8B\x86\x0C\x01\x00\x00\x8B\x4E\x2C\x33\xD2\x89\x44\x24\x14\x8B\x41\x24\x89\x44\x24\x04\x39\x90\x80\xF3\x00\x00\x53\x0F\x95\xC2\x55\x57\x83\xC2\x01\x80\xB8\x9D\xD9\x00\x00\x01\x8B\x14\x95\x00\x00\x00\x00",
        "??????xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx????");
    if (addrWormLabels) {
        // "mov edx, [edx*4 + table]" at +0x32: the 4 bytes at +0x35 are the address of the row heights
        DWORD table = *(DWORD *)(addrWormLabels + 0x35);
        if (wk::readable((BYTE *)table, 12) == 12) {
            g_labelRowTable = table;
            logf("label row heights at 0x%08lX: %d / %d px\n", table, ((int *)table)[1], ((int *)table)[2]);
        }
        hook("DrawWormLabels", addrWormLabels, (void *)&hookWormLabels, &g_origWormLabels);
    }
    installSync();   // hat sync in the game lobby (sync.cpp)
}

}  // namespace wkhat
