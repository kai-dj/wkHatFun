// wkHatFun – hat sync over the game lobby.
//
// Goal: everybody in a game room who runs wkHatFun sees the hats the *others* chose for their
// teams – including hats the others drew themselves – and learns when someone has a newer version.
//
// How a W:A lobby talks
// ---------------------
// The game room is a star: every client is connected to the host only. Clients send packets to the
// host, the host sends packets to one client ("unicast") or to all ("broadcast"). Each packet starts
// with a 16-bit packet type. The game's packet handlers ignore types they don't know (checked in
// 3.8.1: every type above 0x32 takes the same "ignore" branch), so modules can send their own.
// wkTerrainSync and wkRealTime use type 0x6666 with a JSON text after it. We use our own type 0x6868,
// because those modules swallow every 0x6666 packet and don't pass it on to later hooks.
// The payload is JSON as well (`{"type": "...", "module": "wkHatFun", ...}`), so anybody reading
// our packets with their own tools sees what they contain.
//
// The conversation (host H, client C)
// -----------------------------------
//   C joins          C → H  Knock  {version}               (2 s after C is admitted, see g_knocked)
//                   H → C  Hello  {version, protocol}
//                   C → H  Info   {nick, version, teams, hats}
//   H stores Info   H → C  Get    {hash}                   (for each hat file H doesn't have yet)
//                   C → H  Data   {hash, part, parts, b64} (the .spr file in pieces)
//                   H → all Table {players: [Info, …]}     (all players incl. the host itself)
//   C reads Table   C → H  Get    {hash}                   (hat files C doesn't have)
//                   H → C  Data   …                        (from its own files or its cache)
// The host only ever talks to a client that knocked – so a player without wkHatFun never receives
// anything unknown from us (0.5.3: before, the host also greeted every quiet slot after 3 s, for
// clients ≤ 0.5.1 that don't knock – a W:A without wkHatFun dropped out of the room on that Hello,
// FoxHound's report 2026-12-18; WormForge saw the same: an unknown packet type drops the peer).
// A client without a Hello from the host stays quiet apart from its one knock. Received hat files are checked (size, hash, "SPR" header) and
// stored by hash only (wkHatFun\sync\<hash>.spr), never under a name another player chose.
//
// Whose hat wins? Your own wkHatFun-hats.ini always wins. Assignments from other players only fill
// teams you didn't list yourself (so everybody can still overrule what they see on their screen).
//
// Function patterns: wkTerrainSync / wkRealTime (rm-rf-worms, WTFPL); addresses for 3.8.1.
#include "sync.h"

#include <windows.h>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "config.h"
#include "json.hpp"
#include "MinHook.h"
#include "version.h"
#include "wk/hook.h"
#include "wk/log.h"
#include "wk/scan.h"

using json = nlohmann::json;

namespace wkhat {

using wk::logf;
using wk::scanPattern;

static const unsigned short PACKET_TYPE = 0x6868;     // our lobby packet type ("hh")
static const size_t MAX_HAT_FILE = 256 * 1024;        // a hat .spr is ~5–30 KB
static const size_t CHUNK = 3000;                     // file bytes per Data packet (4 KB as base64)
static const char *MODULE = "wkHatFun";

// ================================================================ game functions
// Host/client "slot" objects: the game's network state for this machine (addresses read from code).
static DWORD g_hostSlot = 0, g_clientSlot = 0;
static void *g_hostUnicast = nullptr, *g_hostBroadcast = nullptr;
static const char *g_myNick = nullptr;                 // own nickname (from the greentext function)
typedef int(__stdcall *Display_t)(int chat, const char *msg);
static Display_t g_display = nullptr;                  // prints a line into a lobby chat
static DWORD g_lobbyScreen = 0;                        // current lobby window (host or client)

// HostUnicast: hostSlot on the stack (callee pops 4), ECX = slot, ESI = data, EDX = size.
// HostBroadcast: EAX = hostSlot, stack: data, size (callee pops 8).
// C can't put values into chosen registers, so two small assembler functions do it.
extern "C" int __cdecl callHostUnicast(void *fn, DWORD hostSlot, int slot, const void *data, size_t size);
extern "C" int __cdecl callHostBroadcast(void *fn, DWORD hostSlot, const void *data, size_t size);
asm(R"(
.intel_syntax noprefix
.globl _callHostUnicast
_callHostUnicast:
    push ebp
    mov  ebp, esp
    push esi
    push dword ptr [ebp+12]         # hostSlot – the function pops it (ret 4)
    mov  ecx, [ebp+16]              # slot
    mov  esi, [ebp+20]              # data
    mov  edx, [ebp+24]              # size
    call dword ptr [ebp+8]
    pop  esi
    pop  ebp
    ret
.globl _callHostBroadcast
_callHostBroadcast:
    push ebp
    mov  ebp, esp
    push dword ptr [ebp+20]         # size
    push dword ptr [ebp+16]         # data – both popped by the function (ret 8)
    mov  eax, [ebp+12]              # hostSlot
    call dword ptr [ebp+8]
    pop  ebp
    ret
.att_syntax
)");

static bool isHost() { return g_hostSlot && *(int *)(g_hostSlot + 12) != 0; }
static bool isClient() { return g_clientSlot && *(int *)(g_clientSlot + 0xB8) == 3; }

static std::string packet(const json &j) {
    std::string body = j.dump(-1, ' ', false, json::error_handler_t::replace);   // bad UTF-8 → U+FFFD
    std::string p(2, '\0');
    memcpy(&p[0], &PACKET_TYPE, 2);
    return p + body;
}
static void sendToHost(const json &j) {
    if (!isClient()) return;
    std::string p = packet(j);
    // the client slot's vtable entry +0x34 sends a packet to the host (__thiscall(slot, data, size))
    typedef int(__thiscall *Send_t)(DWORD self, const char *data, size_t size);
    Send_t send = *(Send_t *)(*(DWORD *)g_clientSlot + 0x34);
    send(g_clientSlot, p.data(), p.size());
}
static void sendToSlot(int slot, const json &j) {
    if (!isHost()) return;
    std::string p = packet(j);
    callHostUnicast(g_hostUnicast, g_hostSlot, slot, p.data(), p.size());
}
// W:A's broadcast reaches *every* client – also players without wkHatFun, whom our packet type drops
// from the room (0.5.3). Not used any more: the host sends to each slot that knocked instead.
[[maybe_unused]] static void sendToAll(const json &j) {
    if (!isHost()) return;
    std::string p = packet(j);
    callHostBroadcast(g_hostBroadcast, g_hostSlot, p.data(), p.size());
}

// A line in the lobby chat, only on this machine (same format wkRealTime uses for its notes).
static void lobbyPrint(const std::string &msg) {
    logf("lobby: %s\n", msg.c_str());
    if (!g_display || !g_lobbyScreen) return;
    std::string line = std::string("SYS:") + MODULE + ":ALL:" + MODULE + ": " + fromUtf8(msg);
    g_display((int)g_lobbyScreen + 0x10318, line.c_str());
}

// ================================================================ small helpers
static std::string fnv64(const std::string &data) {   // file hash: FNV-1a, 64 bit, as 16 hex digits
    unsigned long long h = 1469598103934665603ULL;
    for (unsigned char c : data) { h ^= c; h *= 1099511628211ULL; }
    char buf[17];
    snprintf(buf, sizeof buf, "%016llx", h);
    return buf;
}
static bool isHash(const std::string &s) {
    if (s.size() != 16) return false;
    for (char c : s) if (!isxdigit((unsigned char)c)) return false;
    return true;
}
static bool readFile(const std::string &path, std::string &out) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    char buf[4096];
    size_t n;
    out.clear();
    while ((n = fread(buf, 1, sizeof buf, f)) > 0 && out.size() <= MAX_HAT_FILE) out.append(buf, n);
    fclose(f);
    return out.size() <= MAX_HAT_FILE;
}
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static std::string base64(const std::string &in) {
    std::string out;
    unsigned v = 0;
    int bits = 0;
    for (unsigned char c : in) {
        v = v << 8 | c; bits += 8;
        while (bits >= 6) { bits -= 6; out += B64[v >> bits & 63]; }
    }
    if (bits) out += B64[v << (6 - bits) & 63];
    while (out.size() % 4) out += '=';
    return out;
}
static bool unbase64(const std::string &in, std::string &out) {
    unsigned v = 0;
    int bits = 0;
    out.clear();
    for (char c : in) {
        if (c == '=') break;
        const char *p = strchr(B64, c);
        if (!p || !c) return false;
        v = v << 6 | (unsigned)(p - B64); bits += 6;
        if (bits >= 8) { bits -= 8; out += (char)(v >> bits & 0xFF); }
    }
    return true;
}
// "0.2.0-alpha" → {0, 2, 0}; compares the numbers only
static std::vector<int> versionNumbers(const std::string &v) {
    std::vector<int> n;
    int cur = -1;
    for (char c : v) {
        if (isdigit((unsigned char)c)) cur = (cur < 0 ? 0 : cur * 10) + (c - '0');
        else if (c == '.') { n.push_back(cur < 0 ? 0 : cur); cur = -1; }
        else break;
    }
    if (cur >= 0) n.push_back(cur);
    return n;
}

// ================================================================ hats: ours and theirs
static std::string syncDir() { return g_paths.dataDir + "\\sync"; }
static std::string syncFile(const std::string &hash) { return syncDir() + "\\" + hash + ".spr"; }

// Our own hat files by hash (filled when we build our Info) → so we can answer Get requests.
static std::map<std::string, std::string> g_ownFiles;   // hash → path

// Info about this machine: version, the teams in our wkHatFun-hats.ini and the hats they use.
static json ownInfo() {
    json teams = json::object(), hats = json::object();
    std::set<std::string> used;
    for (auto &[team, t] : g_config.teams) {
        json jt = json::object();
        if (!t.hat.empty()) { jt["hat"] = t.hat; used.insert(t.hat); }
        if (!t.worms.empty()) {
            jt["worms"] = json::object();
            for (auto &[worm, hat] : t.worms) { jt["worms"][worm] = hat; used.insert(hat); }
        }
        teams[team] = jt;
    }
    for (const std::string &name : used) {
        auto it = g_config.hats.find(name);
        if (it == g_config.hats.end()) continue;
        const Hat &h = it->second;
        if (!h.share) continue;                         // Share=0 in [Hat:…]: stays on this machine
        // "height" (whole pixels) is what 0.2.0/0.3.0 read; "offsetX"/"offsetY" (decimals) since 0.4.0
        json jh = {{"frames", h.frames}, {"baseFrame", h.baseFrame}, {"direction", h.direction},
                   {"height", (int)std::lround(h.offsetY)}, {"offsetX", h.offsetX}, {"offsetY", h.offsetY},
                   {"labelLift", h.labelLift}};   // labelLift since 0.6.0 (older versions ignore it)
        const std::string prefix = "wkhatfun:";
        if (h.sprite.compare(0, prefix.size(), prefix) == 0) {
            std::string path = g_paths.dataDir + "\\" + h.sprite.substr(prefix.size()), data;
            if (!readFile(path, data) || data.size() < 16) continue;
            std::string hash = fnv64(data);
            g_ownFiles[hash] = path;
            jh["hash"] = hash;
            jh["size"] = data.size();
        } else {
            jh["game"] = h.sprite;                      // one of the game's own sprites
        }
        hats[name] = jh;
    }
    return {{"type", "Info"}, {"module", MODULE}, {"version", WKHATFUN_VERSION},
            {"protocol", WKHATFUN_PROTOCOL}, {"nick", g_myNick ? g_myNick : ""}, {"teams", teams}, {"hats", hats}};
}

static bool validGameSprite(const std::string &s) {   // "sheeplau.spr": letters, digits, _ – no paths
    if (s.size() < 5 || s.size() > 40 || s.compare(s.size() - 4, 4, ".spr")) return false;
    for (size_t i = 0; i + 4 < s.size(); i++) if (!isalnum((unsigned char)s[i]) && s[i] != '_') return false;
    return true;
}
static double clampDouble(const json &j, const char *key, double def, double lo, double hi) {
    double v = j.contains(key) && j[key].is_number() ? j[key].get<double>() : def;
    return v < lo ? lo : v > hi ? hi : v;    // (NaN can't come out of the JSON parser)
}
static int clampInt(const json &j, const char *key, int def, int lo, int hi) {
    int v = j.contains(key) && j[key].is_number_integer() ? j[key].get<int>() : def;
    return v < lo ? lo : v > hi ? hi : v;
}

// Hash → name of one of *our* catalogue hats with exactly this file. A hat another player sends that
// we have ourselves (the shipped ones, usually) is then used as ours: nothing to download, and the
// sprite is loaded only once (there are only 24 sprite ids for own hats, see hooks.cpp).
static std::map<std::string, std::string> g_localByHash;
static bool g_localIndexed = false;
static void indexLocalHats() {
    if (g_localIndexed) return;
    g_localIndexed = true;
    const std::string prefix = "wkhatfun:";
    for (auto &[name, h] : g_config.hats) {
        if (name.compare(0, 5, "sync:") == 0 || h.sprite.compare(0, prefix.size(), prefix)) continue;
        std::string data;
        if (readFile(g_paths.dataDir + "\\" + h.sprite.substr(prefix.size()), data) && data.size() >= 16)
            g_localByHash.emplace(fnv64(data), name);
    }
}

static std::set<std::string> g_noticed;               // nicks we already printed a note for
static std::set<std::string> g_wanted;                // hat hashes we asked for (not yet received)

// Last Info of every other player in this lobby, and who to ask for their files (host: their slot,
// client: -1 = the host). Kept so /hats can list them and /hats block can apply them again.
struct PlayerInfo { json info; int slot = -1; };
static std::map<std::string, PlayerInfo> g_infos;

// Another player's Info → their hats into our catalogue ("sync:<nick>:<hat>"), their teams into the
// remote team list. Returns the hashes of hat files we don't have yet.
// The block list (/hats block) and [Player:<nick>] rules apply here: a blocked hat file is neither
// downloaded nor shown, and a player with a rule gets that hat on all their teams (blocked: none).
static std::vector<std::string> applyPlayer(const json &info, int slot) {
    std::vector<std::string> missing;
    std::string nick = info.value("nick", "");
    if (nick.empty() || (g_myNick && nick == g_myNick)) return missing;
    g_infos[nick] = {info, slot};
    g_hatGeneration++;
    std::string rule;
    bool ruled = playerRule(nick, rule);
    std::string version = info.value("version", "?");
    bool firstNotice = !g_noticed.count(nick);         // "connected" line comes at the end, with the file count
    if (firstNotice) {
        g_noticed.insert(nick);
        if (versionNumbers(version) > versionNumbers(WKHATFUN_VERSION))
            lobbyPrint(nick + " has a newer wkHatFun (" + version + ", yours: " WKHATFUN_VERSION
                       "). Update: " WKHATFUN_URL "/releases – changes: " WKHATFUN_URL "/blob/main/CHANGELOG.md");
        if (info.value("protocol", 0) > WKHATFUN_PROTOCOL)
            lobbyPrint(nick + " uses a newer hat sync – some of their hats may not show until you update.");
    }
    std::map<std::string, std::string> keyOf;          // their hat name → our catalogue key
    indexLocalHats();
    // Catalogue entries are made for every hat, also blocked ones and those of a blocked player: if the
    // file is already here, the match loads it, so /hat unblock shows it at once (nothing can be fetched
    // during a match). Blocked files are never downloaded; hatFor hides blocked hashes.
    if (info.contains("hats") && info["hats"].is_object())
        for (auto &[name, jh] : info["hats"].items()) {
            if (!jh.is_object() || name.size() > 64) continue;
            Hat h;
            h.name = "sync:" + nick + ":" + name;
            h.frames = clampInt(jh, "frames", 32, 1, 256);
            h.baseFrame = clampInt(jh, "baseFrame", 0, 0, 255);
            h.direction = clampInt(jh, "direction", 1, -1, 1) < 0 ? -1 : 1;
            h.offsetY = clampInt(jh, "height", 0, -32, 32);   // 0.2.0/0.3.0 senders
            h.offsetX = clampDouble(jh, "offsetX", 0, -64, 64);
            h.offsetY = clampDouble(jh, "offsetY", h.offsetY, -64, 64);
            h.labelLift = clampInt(jh, "labelLift", -1, -1, 80);
            h.from = "sync";
            h.share = false;                            // never pass other people's hats on as our own
            std::string hash = jh.value("hash", ""), game = jh.value("game", "");
            bool blockedHash = isHash(hash) && g_blocked.hats.count(hash);
            if (isHash(hash)) h.hash = hash;
            auto local = isHash(hash) ? g_localByHash.find(hash) : g_localByHash.end();
            if (local != g_localByHash.end()) {          // same file as one of ours → use ours (blocked: an
                // own entry with the hash, so the block hides it on their teams but not on ours)
                const Hat &mine = g_config.hats[local->second];
                if (mine.frames == h.frames && mine.baseFrame == h.baseFrame && mine.direction == h.direction &&
                    mine.offsetX == h.offsetX && mine.offsetY == h.offsetY &&
                    mine.labelLift == h.labelLift && !blockedHash) { keyOf[name] = local->second; continue; }
                h.sprite = mine.sprite;                  // same picture, other settings: own entry, same file
            } else if (isHash(hash)) {
                h.sprite = "wkhatfun:sync\\" + hash + ".spr";
                if (GetFileAttributesA(syncFile(hash).c_str()) == INVALID_FILE_ATTRIBUTES && !blockedHash && !ruled)
                    missing.push_back(hash);
            } else if (validGameSprite(game)) {
                h.sprite = game;
            } else continue;
            auto old = g_config.hats.find(h.name);       // replaces an older entry of the same player –
            if (old != g_config.hats.end() && old->second.sprite == h.sprite)
                h.spriteId = old->second.spriteId;      // keeping its loaded sprite (re-applied in a match)
            g_config.hats[h.name] = h;
            keyOf[name] = h.name;
        }
    auto mapHat = [&](const std::string &hat) { return hat == "none" ? hat : keyOf.count(hat) ? keyOf[hat] : ""; };
    if (info.contains("teams") && info["teams"].is_object())
        for (auto &[team, jt] : info["teams"].items()) {
            if (!jt.is_object() || g_config.teams.count(team)) continue;   // our own ini wins
            TeamHats all;                               // what they sent (for preloading)
            all.hat = mapHat(jt.value("hat", ""));
            if (jt.contains("worms") && jt["worms"].is_object())
                for (auto &[worm, hat] : jt["worms"].items())
                    if (hat.is_string()) all.worms[worm] = mapHat(hat.get<std::string>());
            g_remoteAll[team][nick] = all;
            TeamHats t = all;                           // what we show
            if (ruled) { t.hat = rule; t.worms.clear(); }
            auto &byNick = g_remoteTeams[team];
            byNick[nick] = t;
            if (byNick.size() == 2)                      // in game each team's owner decides (hooks.cpp ownerOf)
                logf("sync: two players have a team called \"%s\"\n", team.c_str());
        }
    if (firstNotice)
        lobbyPrint("hats: connected with " + nick + " (wkHatFun " + version + ") – " +
                   (missing.empty() ? std::string("all hats already here")
                                    : "fetching " + std::to_string(missing.size()) + (missing.size() == 1 ? " hat file" : " hat files")));
    logf("sync: %s (wkHatFun %s): %u hats, %u missing files\n", nick.c_str(), version.c_str(),
         (unsigned)keyOf.size(), (unsigned)missing.size());
    return missing;
}

// ---------------------------------------------------------------- file transfer
struct Incoming { int parts = 0; std::vector<std::string> chunks; int got = 0; };
static std::map<std::string, Incoming> g_incoming;    // hash → pieces received so far
static std::map<std::string, int> g_wantFrom;         // hash → where we asked for it (host: slot, client: -1 = host)
// One "load" per source: files asked for until all of them are here → progress bar + summary line.
struct Batch { int files = 0, done = 0; size_t bytes = 0; std::set<std::string> nicks; };
static std::map<int, Batch> g_batch;                  // source (slot, -1 = host) → current load
static void lobbyPrint(const std::string &line);
static void refreshLobby();                           // redraw the player list (progress bars), below
static DWORD g_barDemoUntil = 0;                      // "/sync bar <colour>": demo bar on every row until then
static std::map<std::string, std::set<int>> g_pending; // host: hash → slots waiting for it

// Where is the file for this hash? Our own hats, else the sync cache. Empty = we don't have it.
static std::string fileFor(const std::string &hash) {
    auto it = g_ownFiles.find(hash);
    if (it != g_ownFiles.end()) return it->second;
    std::string p = syncFile(hash);
    return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES ? p : "";
}

// Send a file in pieces: to one slot (host) or to the host (slot < 0).
static void sendFile(const std::string &hash, int slot) {
    std::string data;
    if (!readFile(fileFor(hash), data) || fnv64(data) != hash) return;
    int parts = (int)((data.size() + CHUNK - 1) / CHUNK);
    for (int i = 0; i < parts; i++) {
        json j = {{"type", "Data"}, {"module", MODULE}, {"hash", hash}, {"part", i}, {"parts", parts},
                  {"b64", base64(data.substr(i * CHUNK, CHUNK))}};
        if (slot < 0) sendToHost(j); else sendToSlot(slot, j);
    }
    logf("sync: sent %s (%u bytes) to %s\n", hash.c_str(), (unsigned)data.size(), slot < 0 ? "host" : "a client");
}

static void receiveChunk(const json &j) {
    std::string hash = j.value("hash", ""), piece;
    int part = j.value("part", -1), parts = j.value("parts", 0);
    if (!isHash(hash) || parts < 1 || parts > (int)(MAX_HAT_FILE / CHUNK + 1) || part < 0 || part >= parts) return;
    if (!g_wanted.count(hash) || !unbase64(j.value("b64", ""), piece)) return;   // only what we asked for
    Incoming &in = g_incoming[hash];
    if (in.parts != parts) in = Incoming{parts, std::vector<std::string>(parts), 0};
    if (in.chunks[part].empty() && !piece.empty()) { in.chunks[part] = piece; in.got++; refreshLobby(); }
    if (in.got < in.parts) return;
    std::string data;
    for (auto &c : in.chunks) data += c;
    g_incoming.erase(hash);
    g_wanted.erase(hash);
    auto from = g_wantFrom.find(hash);
    if (from != g_wantFrom.end()) {
        auto bi = g_batch.find(from->second);
        if (bi != g_batch.end()) {
            Batch &b = bi->second;
            b.done++; b.bytes += data.size();
            if (b.done >= b.files) {                      // load complete: one line, bar ends
                std::string who;
                for (auto &n : b.nicks) who += (who.empty() ? "" : ", ") + n;
                lobbyPrint("hats" + (who.empty() ? std::string() : " from " + who) + ": " + std::to_string(b.files) +
                           (b.files == 1 ? " file" : " files") + " received (" + std::to_string((b.bytes + 512) / 1024) + " KB)");
                g_batch.erase(bi);
            }
        }
        g_wantFrom.erase(from);
    }
    refreshLobby();
    if (fnv64(data) != hash || data.size() < 16 || memcmp(data.data(), "SPR\x1a", 4)) {
        logf("sync: file %s rejected (hash or header wrong)\n", hash.c_str());
        return;
    }
    CreateDirectoryA(syncDir().c_str(), nullptr);
    FILE *f = fopen(syncFile(hash).c_str(), "wb");
    if (!f) return;
    fwrite(data.data(), 1, data.size(), f);
    fclose(f);
    logf("sync: received %s (%u bytes)\n", hash.c_str(), (unsigned)data.size());
    if (isHost())                                         // clients that waited for it
        for (int slot : g_pending[hash]) sendFile(hash, slot);
    g_pending.erase(hash);
}

static void want(const std::string &hash, int fromSlot, const std::string &nick = "") {   // ask the owner (host: slot) or the host
    if (g_wanted.count(hash)) return;
    g_wanted.insert(hash);
    g_wantFrom[hash] = fromSlot;
    Batch &b = g_batch[fromSlot];
    b.files++;
    if (!nick.empty()) b.nicks.insert(nick);
    refreshLobby();
    json j = {{"type", "Get"}, {"module", MODULE}, {"hash", hash}};
    if (fromSlot >= 0) sendToSlot(fromSlot, j); else sendToHost(j);
}

// ================================================================ the conversation
// Host: the client slots (W:A has 6). A slot is greeted 3 s after its first packet, not at once:
// while W:A is still admitting a machine, a packet type it doesn't know counts as a protocol
// error and drops the player (found by WormForge, crates/engine/src/transfer.rs, MIT).
static const int HOST_SLOTS = 6, SLOT_STRIDE = 0x19118, SLOT_STATE = 0x25C, CONNECTED = 3;
struct Peer { DWORD seen = 0; bool greeted = false; };
static Peer g_peers[HOST_SLOTS];
static bool g_inLobby = false;                      // never send anything during a match
static bool g_infoSent = false;                     // client: Info sent to this host
// Client: "Knock" – without it the host only notices a quiet client when it adds a team or chats
// (the join handshake doesn't pass the lobby handler). The client knocks KNOCK_MS after its lobby
// screen is up *and* a normal W:A lobby packet from the host has arrived: the host only sends those
// to a machine it has admitted, so the knock can't fall into the admission phase (where an unknown
// packet type drops the player). A host without wkHatFun ignores the knock (unknown type after
// admission = ignored, WormForge proto.rs). A host with it greets at once.
static const DWORD KNOCK_MS = 2000;
static DWORD g_clientScreenAt = 0, g_clientLobbyPacketAt = 0;
static bool g_knocked = false;
static std::map<int, json> g_players;               // host: slot → Info of that client

static bool slotConnected(int slot) {
    return isHost() && *(int *)(g_hostSlot + slot * SLOT_STRIDE + SLOT_STATE) == CONNECTED;
}

static void newLobby() {
    for (Peer &p : g_peers) p = Peer();
    g_infoSent = false; g_players.clear(); g_noticed.clear();
    g_clientScreenAt = 0; g_knocked = false;            // g_clientLobbyPacketAt: reset when the connection goes
    g_wanted.clear(); g_incoming.clear(); g_pending.clear(); g_wantFrom.clear(); g_batch.clear();
    g_remoteTeams.clear();
    g_remoteAll.clear();
    g_infos.clear();
    g_hatGeneration++;
}

static void broadcastTable() {
    json players = json::array();
    players.push_back(ownInfo());
    for (auto &[slot, info] : g_players) players.push_back(info);
    json table = {{"type", "Table"}, {"module", MODULE}, {"players", players}};
    for (auto &[slot, info] : g_players) sendToSlot(slot, table);   // only slots that knocked + sent Info
}

static void greet(int slot, const char *why) {
    Peer &p = g_peers[slot];
    if (!p.seen) p.seen = GetTickCount() | 1;
    p.greeted = true;
    sendToSlot(slot, {{"type", "Hello"}, {"module", MODULE}, {"version", WKHATFUN_VERSION},
                      {"protocol", WKHATFUN_PROTOCOL}});
    logf("sync: greeted slot %d (%s)\n", slot, why);
}

static void onHostMessage(int slot, const json &j) {
    std::string type = j.value("type", "");
    if (type == "Knock") {
        if (slot >= 0 && slot < HOST_SLOTS && !g_peers[slot].greeted) greet(slot, "knock");
    } else if (type == "Info") {
        g_players[slot] = j;
        for (const std::string &hash : applyPlayer(j, slot)) want(hash, slot, j.value("nick", ""));
        broadcastTable();
    } else if (type == "Get") {
        std::string hash = j.value("hash", "");
        if (!isHash(hash)) return;
        if (!fileFor(hash).empty()) sendFile(hash, slot);
        else g_pending[hash].insert(slot);              // the owner was asked already – send it later
    } else if (type == "Data") {
        receiveChunk(j);
    }
}

static void onClientMessage(const json &j) {
    std::string type = j.value("type", "");
    if (type == "Hello") {
        if (!g_infoSent) { g_infoSent = true; sendToHost(ownInfo()); }
    } else if (type == "Table") {
        if (!j.contains("players") || !j["players"].is_array()) return;
        for (auto &info : j["players"])
            if (info.is_object())
                for (const std::string &hash : applyPlayer(info, -1)) want(hash, -1, info.value("nick", ""));
    } else if (type == "Get") {
        std::string hash = j.value("hash", "");
        if (isHash(hash) && g_ownFiles.count(hash)) sendFile(hash, -1);
    } else if (type == "Data") {
        receiveChunk(j);
    }
}

// ================================================================ lobby command /hats
// Typed in the game room's chat, seen only by you (nothing is sent):
//   /hat                      match: the hats of the teams that really are in the game, numbered;
//                             game room: like /hats (which teams come is decided later)
//   /hats [page]              everything the others sent (all their [Team:…] sections), 15 per page
//   /hat block <number>       never show this hat file again – whoever sends it (also: not downloaded)
//   /hat block @<number>      no hats at all on the teams of the player in that line (or @<nick>)
//   /hat blocked              your block list, numbered
//   /hat unblock <number> | @<number> | @<nick> | all
// The other verbs work with /hats as well.
// The block list is wkHatFun\blocked.txt; it takes effect at once, also for hats already received.
struct Listed { std::string nick, team, hat, hash; };

// Where /hats answers: the game room's chat, or – typed during a match – the game's chat, shown only
// on this machine (ShowChatMessage 0x52ACB0 in 3.8.1: __stdcall(runtime, colour, text, flag), the
// function the game uses for its own "unknown command" lines; colour = runtime+0x298 like there).
typedef void(__stdcall *ShowChat_t)(DWORD runtime, int colour, const char *text, int flag);
static ShowChat_t g_showChat = nullptr;
static DWORD g_chatRuntime = 0;                        // set while a /hats typed in a match runs
static void say(const std::string &msg) {
    if (!g_chatRuntime || !g_showChat) return lobbyPrint(msg);
    logf("game chat: %s\n", msg.c_str());
    std::string line = std::string(MODULE) + ": " + fromUtf8(msg);
    g_showChat(g_chatRuntime, *(int *)(g_chatRuntime + 0x298), line.c_str(), 0);
}
static std::vector<Listed> g_listed;                   // numbering of the last /hats list

static std::string lower(std::string s) { for (char &c : s) c = (char)tolower((unsigned char)c); return s; }
static std::string printable(const std::string &s) { return s; }   // UTF-8 – say() converts to W:A text
static void reapplyAll() {                             // block list changed: read every Info again
    std::map<std::string, PlayerInfo> infos = g_infos;
    g_remoteTeams.clear();
    g_remoteAll.clear();
    for (auto &[nick, pi] : infos)
        for (const std::string &hash : applyPlayer(pi.info, pi.slot))
            if (g_inLobby) want(hash, pi.slot, nick);          // in a match: nothing is sent – fetched in the next room
    g_hatGeneration++;
}
// The other players' team hats as numbered lines. onlyMatch: just the teams that really are in the
// running match, with the owner wkHatFun read from the game (what /hat shows during a match); else
// everything they sent (their whole [Team:…] list – /hats, page by page).
static const int PAGE = 15;
static void listHats(bool onlyMatch, int page) {
    g_listed.clear();
    std::vector<std::string> lines;
    for (auto &[nick, pi] : g_infos) {
        const json &info = pi.info;
        std::string rule;
        bool ruled = playerRule(nick, rule);
        if (!info.contains("teams") || !info["teams"].is_object()) continue;
        for (auto &[team, jt] : info["teams"].items()) {
            if (!jt.is_object()) continue;
            if (onlyMatch && !g_matchTeams.count({team, lower(nick)})) continue;
            std::set<std::string> names;                // team hat + per-worm hats
            if (jt.value("hat", "") != "") names.insert(jt.value("hat", ""));
            if (jt.contains("worms") && jt["worms"].is_object())
                for (auto &[w, h] : jt["worms"].items()) if (h.is_string()) names.insert(h.get<std::string>());
            for (const std::string &name : names) {
                if (name == "none") continue;
                std::string hash;
                if (info.contains("hats") && info["hats"].is_object() && info["hats"].contains(name) &&
                    info["hats"][name].is_object())
                    hash = info["hats"][name].value("hash", "");
                g_listed.push_back({nick, team, name, isHash(hash) ? hash : ""});
                std::string state = ruled ? (rule == "none" ? "  (player blocked)" : "  (your [Player:] rule)")
                                  : g_blocked.hats.count(hash) ? "  (blocked)"
                                  : g_config.teams.count(team) ? "  (your [Team:] section wins)" : "";
                lines.push_back(std::to_string(g_listed.size()) + ": " + printable(team) + " (" + nick + ") – " +
                                printable(name) + state);
            }
        }
    }
    if (lines.empty()) {
        say(onlyMatch ? "no hats from other players' teams in this match." : "no hats from other players in this room (yet).");
        return;
    }
    int pages = ((int)lines.size() + PAGE - 1) / PAGE;
    if (page < 1 || page > pages) page = 1;
    for (int i = (page - 1) * PAGE; i < (int)lines.size() && i < page * PAGE; i++) say(lines[i]);
    if (pages > 1) say("page " + std::to_string(page) + "/" + std::to_string(pages) + " – /hats <page>");
    say("/hat block <number> = hide that hat, /hat block @<number> = all hats of that player");
}
static std::vector<std::string> blockedEntries() {     // numbering of /hats blocked
    std::vector<std::string> v;
    for (auto &h : g_blocked.hats) v.push_back("hat " + h);
    for (auto &p : g_blocked.players) v.push_back("player " + p);
    return v;
}
static void hatsCommand(bool all, const std::string &args) {
    logf("command: /%s %s (%s)\n", all ? "hats" : "hat", args.c_str(), g_inLobby ? "room" : "match");
    std::vector<std::string> w;
    for (size_t i = 0; i < args.size();) {
        while (i < args.size() && args[i] == ' ') i++;
        size_t j = args.find(' ', i);
        if (j == std::string::npos) j = args.size();
        if (j > i) w.push_back(args.substr(i, j - i));
        i = j;
    }
    std::string verb = w.empty() ? "" : lower(w[0]), arg = w.size() > 1 ? w[1] : "";
    auto number = [](const std::string &s) { return !s.empty() && s.size() < 4 && s.find_first_not_of("0123456789") == std::string::npos ? std::stoi(s) : 0; };
    if (all && (verb.empty() || number(verb))) return listHats(false, number(verb));   // /hats [page]
    if (verb.empty() || verb == "list") {
        // in a match: the teams that are really there; in the game room nobody knows yet which teams a
        // player will bring (W:A's team list there isn't read by wkHatFun) – so everything they sent
        return listHats(!g_inLobby, 1);
    }
    if (verb == "blocked") {
        auto v = blockedEntries();
        for (size_t i = 0; i < v.size(); i++) {
            auto n = g_blocked.notes.find(v[i]);
            say(std::to_string(i + 1) + ": " + v[i] + (n == g_blocked.notes.end() ? "" : " – " + printable(n->second)));
        }
        say(v.empty() ? "nothing blocked." : "/hat unblock <number> | @<number> | @<nick> | all");
        return;
    }
    if (verb == "block" && arg.size() > 1 && arg[0] == '@') {
        // "@3" = the player of entry 3 of the list (no typing of odd nicknames; IRC nicknames never start
        // with a digit, so this can't be confused with a nick). Our own numbers – not the game's player
        // slots, which some kick modules got wrong.
        std::string who = arg.substr(1);
        if (int n = number(who)) {
            if (n > (int)g_listed.size()) { say("type /hat first, then /hat block @<number from that list>"); return; }
            who = g_listed[n - 1].nick;
        }
        std::string nick = lower(who);
        g_blocked.players.insert(nick);
        g_blocked.notes["player " + nick] = who;
        saveBlocked(); reapplyAll();
        say("no hats from " + who + " any more (wkHatFun\\blocked.txt).");
        return;
    }
    if (verb == "block") {
        int n = number(arg);
        if (n < 1 || n > (int)g_listed.size()) { say("type /hat first, then /hat block <number from that list>"); return; }
        const Listed &l = g_listed[n - 1];
        if (l.hash.empty()) {                           // a game sprite (sheep …): block the player's choice instead
            say(printable(l.hat) + " is one of the game's own sprites – use /hat block @" + std::to_string(n) + " (all of " + l.nick + ") instead");
            return;
        }
        g_blocked.hats.insert(l.hash);
        g_blocked.notes["hat " + l.hash] = printable(l.hat) + " – from " + l.nick + ", team " + printable(l.team);
        saveBlocked(); reapplyAll();
        say("hidden: " + printable(l.hat) + " (from " + l.nick + ") – for good, whoever sends it.");
        return;
    }
    if (verb == "unblock") {
        if (lower(arg) == "all") {
            g_blocked = Blocked();
        } else if (arg.size() > 1 && arg[0] == '@') {
            std::string who = arg.substr(1);             // @<line of the last list> or @<nick>, as for block
            if (int k = number(who)) {
                if (k > (int)g_listed.size()) { say("type /hat first, then /hat unblock @<number from that list>"); return; }
                who = g_listed[k - 1].nick;
            }
            std::string nick = lower(who);
            if (!g_blocked.players.erase(nick)) { say(who + " is not blocked."); return; }
            g_blocked.notes.erase("player " + nick);
        } else {
            auto v = blockedEntries();
            int n = number(arg);
            if (n < 1 || n > (int)v.size()) { say("type /hat blocked first, then /hat unblock <number>"); return; }
            if (v[n - 1].compare(0, 4, "hat ") == 0) g_blocked.hats.erase(v[n - 1].substr(4));
            else g_blocked.players.erase(v[n - 1].substr(7));
            g_blocked.notes.erase(v[n - 1]);
        }
        saveBlocked(); reapplyAll();
        say(g_inLobby ? "unblocked – hats show again (files are fetched if needed)."
                      : "unblocked – hats show again (ones not loaded for this match: from the next one on).");
        return;
    }
    if (!verb.empty()) say("not understood: \"" + args + "\"");
    say("/hat = list, /hat block <number> | @<number> | @<nick>, /hat blocked, /hat unblock <number> | @<number> | @<nick> | all");
}

// Our packet? → parse and handle it, never let an error reach the game (no message boxes).
static bool ours(const unsigned char *p, size_t size, json &out) {
    if (size < 3 || *(const unsigned short *)p != PACKET_TYPE) return false;
    out = json::parse((const char *)p + 2, (const char *)p + size, nullptr, false);          // false: no exceptions, "discarded" on error
    if (out.is_discarded() || !out.is_object() || out.value("module", "") != MODULE) out = json();
    return true;
}

// ================================================================ hooks
typedef int(__fastcall *HostPacket_t)(DWORD self, DWORD edx, int slot, unsigned char *packet, size_t size);
typedef int(__fastcall *ClientPacket_t)(DWORD self, DWORD edx, unsigned char *packet, size_t size);
static HostPacket_t origHostLobby = nullptr, origHostEnd = nullptr;
static ClientPacket_t origClientLobby = nullptr, origClientEnd = nullptr;

static void hostSaw(int slot) {                        // a packet from this slot: note when we first saw it
    if (slot >= 0 && slot < HOST_SLOTS && !g_peers[slot].seen) g_peers[slot].seen = GetTickCount() | 1;
}
// ---------------------------------------------------------------- progress bar over the player's name
// W:A's lobby player list asks a callback per row for a colour and a fraction; the row is filled
// with the colour and, if fraction < 1, the part right of fraction·width is painted grey – that is
// the bar W:A shows while a map is transferred (research 2026-12-10, NOTES.org). The widget keeps
// the callback and its context side by side; we put our own callback in between: W:A's runs first,
// and only when it shows no bar do we show the share of the hat files we have *received* from that
// row's player (W:A's host bar counts bytes *sent*, which runs ahead of the client).
//   client screen: callback 0x4BB970, context = screen+0x39C74 (only row 0 = host)
//   host screen:   callback 0x4ABC00, context = screen+0x3A514 (rows = CPlayers records, slot at +0x78)
typedef void(__stdcall *RowProgress_t)(int row, void *ctx, unsigned *colour, double *fraction);
struct RowBar { DWORD *field = nullptr; RowProgress_t orig = nullptr; void *ctx = nullptr; };
static RowBar g_rowBar;

// Share of the files wanted from one source that has arrived; false = nothing wanted from it.
static bool incomingShare(int source, double &share) {
    auto bi = g_batch.find(source);
    if (bi == g_batch.end() || bi->second.files <= 0) return false;
    double partial = 0;                               // files under way count by their pieces
    for (auto &[hash, from] : g_wantFrom) {
        if (from != source) continue;
        auto it = g_incoming.find(hash);
        if (it != g_incoming.end() && it->second.parts > 0) partial += (double)it->second.got / it->second.parts;
    }
    share = (bi->second.done + partial) / bi->second.files;
    return true;
}

static void __stdcall rowProgress(int row, void *ctx, unsigned *colour, double *fraction) {
    if (g_rowBar.orig) g_rowBar.orig(row, ctx, colour, fraction);
    if (!g_config.syncBar || !colour || !fraction || *fraction < 1.0) return;   // W:A's own bar wins
    int source;
    if (isHost()) {
        DWORD players = playersTable();
        if (!players || row <= 0 || row > 12) return;
        // TODO double-check / confirmation
        source = *(const short *)(players + row * 0x78 + 0x78);              // connection slot of that row
    } else {
        if (row != 0) return;                                              // a client receives everything via the host
        source = -1;
    }
    double share;
    if (g_barDemoUntil && GetTickCount() < g_barDemoUntil) share = 0.6;
    else if (!incomingShare(source, share)) return;
    *fraction = share < 0.02 ? 0.02 : share;                               // a sliver at once: "something is coming"
    *colour = (*colour & 0xFF) | ((unsigned)g_config.syncBarColour << 16);
}
// After a lobby screen is built: find the (callback, context) pair of its player list and wrap it.
// The host's end screen builds its list only after the constructor we hook (wrapper 0x4ADCA0) →
// if it isn't there yet, the lobby timer tries again (quiet) until it is.
static int g_rowBarTries = 0;
static void installRowBar(DWORD screen, bool retry = false) {
    if (!retry) { g_rowBar = RowBar(); g_rowBarTries = 0; }
    if (!screen) return;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery((void *)screen, &mbi, sizeof mbi)) return;
    DWORD end = (DWORD)mbi.BaseAddress + mbi.RegionSize, limit = screen + 0x48000;
    if (end > limit) end = limit;
    const DWORD ctxs[] = {screen + 0x39C74, screen + 0x3A514};
    for (DWORD a = screen; a + 8 <= end; a += 4) {
        DWORD *f = (DWORD *)a;
        if (f[0] && (f[1] == ctxs[0] || f[1] == ctxs[1]) && f[0] != (DWORD)&rowProgress) {
            g_rowBar = {f, (RowProgress_t)f[0], (void *)f[1]};
            f[0] = (DWORD)&rowProgress;
            logf("sync: progress bar hooked (player list +0x%X%s)\n", (unsigned)(a - screen), retry ? ", later" : "");
            return;
        }
    }
    if (++g_rowBarTries == 25) logf("sync: player list not found – no progress bar\n");   // ~5 s of retries
}
// Redraw the lobby screen (W:A does the same after a map piece: screen vtable +0x174).
static void refreshLobby() {
    if (!g_inLobby || !g_lobbyScreen || !g_rowBar.field || !g_config.syncBar) return;
    typedef void(__thiscall *Refresh_t)(DWORD self);
    Refresh_t refresh = *(Refresh_t *)(*(DWORD *)g_lobbyScreen + 0x174);
    try { refresh(g_lobbyScreen); } catch (...) {}
}

// Timer on the lobby thread (every 200 ms): the client's knock; the host forgets slots that left.
static void CALLBACK syncTick(HWND, UINT, UINT_PTR, DWORD) {
    if (!g_inLobby) return;
    DWORD now = GetTickCount();
    if (g_barDemoUntil && now >= g_barDemoUntil) { g_barDemoUntil = 0; refreshLobby(); }
    if (g_config.syncBar && !g_rowBar.field && g_lobbyScreen && g_rowBarTries < 25) installRowBar(g_lobbyScreen, true);
    if (!isHost()) {                                    // client: knock once, when it is safe (see g_knocked)
        if (!isClient()) { g_clientLobbyPacketAt = 0; return; }
        if (!g_knocked && !g_infoSent && g_clientScreenAt && g_clientLobbyPacketAt
            && now - g_clientScreenAt >= KNOCK_MS && now - g_clientLobbyPacketAt >= KNOCK_MS) {
            g_knocked = true;
            sendToHost({{"type", "Knock"}, {"module", MODULE}, {"version", WKHATFUN_VERSION}});
            logf("sync: knocked (lobby screen %lu ms, first lobby packet %lu ms ago)\n",
                 (unsigned long)(now - g_clientScreenAt), (unsigned long)(now - g_clientLobbyPacketAt));
        }
        return;
    }
    try {
        for (int slot = 0; slot < HOST_SLOTS; slot++) {
            Peer &p = g_peers[slot];
            if (!slotConnected(slot)) {
                if (p.seen) {
                    logf("sync: slot %d left\n", slot);
                    auto pl = g_players.find(slot);
                    if (pl != g_players.end()) g_noticed.erase(pl->second.value("nick", ""));   // greet again on rejoin
                    g_players.erase(slot);
                    g_batch.erase(slot);
                    for (auto it = g_wantFrom.begin(); it != g_wantFrom.end();)            // nothing more comes from it
                        if (it->second == slot) { g_wanted.erase(it->first); g_incoming.erase(it->first); it = g_wantFrom.erase(it); }
                        else ++it;
                    refreshLobby();
                }
                p = Peer();
            }
            // No greeting without a knock: a slot that never knocked may run W:A without wkHatFun,
            // and our packet type would drop it from the room (0.5.3). Clients ≤ 0.5.1 don't knock
            // and simply get no hats from this host any more.
        }
    } catch (...) { logf("sync: timer error\n"); }
}
static void enterLobby(DWORD screen, bool fresh) {
    static UINT_PTR timer = 0;
    g_lobbyScreen = screen;
    if (fresh) newLobby();
    installRowBar(screen);
    g_inLobby = true;
    if (!timer) {                                       // created here: the lobby thread runs the message loop
        timer = SetTimer(nullptr, 0, 200, syncTick);
        if (!timer) logf("sync: SetTimer failed – no greetings\n");
    }
}
// Research (DebugDump=1): every game packet of the game room into the log – type, size, first bytes.
// Meant to find the packets that add/remove a team in the room (for a "teams in the room" sync).
static void logPacket(const char *dir, int slot, const unsigned char *p, size_t size) {
    if (!g_config.debugDump || size < 2) return;
    char hex[3 * 64 + 1] = "", txt[65] = "";
    size_t n = size < 64 ? size : 64;
    for (size_t i = 0; i < n; i++) {
        snprintf(hex + 3 * i, 4, "%02X ", p[i]);
        txt[i] = p[i] >= 0x20 && p[i] < 0x7F ? (char)p[i] : '.';
    }
    txt[n] = 0;
    logf("pkt %s slot %d type 0x%04X size %u: %s| %s\n", dir, slot, *(const unsigned short *)p, (unsigned)size, hex, txt);
}
static int hostPacket(HostPacket_t orig, DWORD self, DWORD edx, int slot, unsigned char *p, size_t size) {
    json j;
    logPacket("host<-", slot, p, size);
    if (ours(p, size, j)) {
        if (!j.is_null()) try { onHostMessage(slot, j); } catch (...) { logf("sync: bad message from slot %d\n", slot); }
        return 0;
    }
    int r = orig(self, edx, slot, p, size);
    hostSaw(slot);
    return r;
}
static int __fastcall hookHostLobby(DWORD self, DWORD edx, int slot, unsigned char *p, size_t size) {
    return hostPacket(origHostLobby, self, edx, slot, p, size);
}
static int __fastcall hookHostEnd(DWORD self, DWORD edx, int slot, unsigned char *p, size_t size) {
    return hostPacket(origHostEnd, self, edx, slot, p, size);
}
static int clientPacket(ClientPacket_t orig, DWORD self, DWORD edx, unsigned char *p, size_t size) {
    json j;
    logPacket("client<-", -1, p, size);
    if (ours(p, size, j)) {
        if (!j.is_null()) try { onClientMessage(j); } catch (...) { logf("sync: bad message from host\n"); }
        return 0;
    }
    int r = orig(self, edx, p, size);
    //TODO watch – join-kick relevant
    if (!g_clientLobbyPacketAt) g_clientLobbyPacketAt = GetTickCount() | 1;
    return r;
}
static int __fastcall hookClientLobby(DWORD self, DWORD edx, unsigned char *p, size_t size) {
    return clientPacket(origClientLobby, self, edx, p, size);
}
static int __fastcall hookClientEnd(DWORD self, DWORD edx, unsigned char *p, size_t size) {
    return clientPacket(origClientEnd, self, edx, p, size);
}

// Lobby windows: a new game room starts a new sync; the lobby after a game keeps it.
typedef int(__stdcall *Ctor2_t)(int a1, int a2);
typedef int(__stdcall *Ctor4_t)(DWORD a1, unsigned a2, char a3, int a4);
typedef int(__stdcall *Ctor1_t)(DWORD a1);
static Ctor2_t origHostScreen = nullptr, origClientScreen = nullptr;
static Ctor4_t origHostEndScreen = nullptr;
static Ctor1_t origClientEndScreen = nullptr;
static int __stdcall hookHostScreen(int a1, int a2) {
    int r = origHostScreen(a1, a2); enterLobby(a1, true); return r; }
static int __stdcall hookClientScreen(int a1, int a2) {
    int r = origClientScreen(a1, a2); enterLobby(a1, true); g_clientScreenAt = GetTickCount() | 1; return r; }
static int __stdcall hookHostEndScreen(DWORD a1, unsigned a2, char a3, int a4) {
    int r = origHostEndScreen(a1, a2, a3, a4); enterLobby(a1, false); return r; }
static int __stdcall hookClientEndScreen(DWORD a1) {
    int r = origClientEndScreen(a1); enterLobby(a1, false); return r; }

// ================================================================ installation
// The lobby's "/command args" handlers (host and client have one each; pattern + signature from
// wkRealTime, WTFPL). Return 1 = handled, the game does nothing more with the line.
typedef int(__fastcall *Commands_t)(void *self, void *edx, char **command, char **args);
static Commands_t origHostCommands = nullptr, origClientCommands = nullptr;
// "/sync …": the sync itself, not hats – for now only "/sync bar [colour]" (try a bar colour: 5 s demo
// bar at 60 % on every row that can show one; [Sync] BarColour= keeps it). Lobby only: the bar lives there.
static void syncCommand(const std::string &args) {
    logf("command: /sync %s\n", args.c_str());
    size_t i = args.find_first_not_of(' '), j = i == std::string::npos ? i : args.find(' ', i);
    std::string verb = i == std::string::npos ? "" : lower(args.substr(i, j - i));
    size_t k = j == std::string::npos ? j : args.find_first_not_of(' ', j);
    std::string arg = k == std::string::npos ? "" : args.substr(k, args.find(' ', k) - k);
    if (verb != "bar") { say("/sync bar [colour 0-255] – shows a progress bar for 5 s in that colour"); return; }
    if (!arg.empty()) g_config.syncBarColour = (int)strtol(arg.c_str(), nullptr, 0) & 0xFF;
    g_barDemoUntil = (GetTickCount() + 5000) | 1;
    say("progress bar colour " + std::to_string(g_config.syncBarColour) + " – demo for 5 s ([Sync] BarColour= keeps it)");
    refreshLobby();
}
static bool lobbyCommand(char **command, char **args) {
    if (command && command[0] && lower(command[0]) == "sync") {
        try { syncCommand(args && args[0] ? args[0] : ""); } catch (...) { logf("sync: /sync failed\n"); }
        return true;
    }
    if (!command || !command[0] || (lower(command[0]) != "hat" && lower(command[0]) != "hats")) return false;
    try { hatsCommand(lower(command[0]) == "hats", args && args[0] ? args[0] : ""); } catch (...) { logf("sync: /hats failed\n"); }
    return true;
}
static int __fastcall hookHostCommands(void *self, void *edx, char **command, char **args) {
    return lobbyCommand(command, args) ? 1 : origHostCommands(self, edx, command, args);
}
static int __fastcall hookClientCommands(void *self, void *edx, char **command, char **args) {
    return lobbyCommand(command, args) ? 1 : origClientCommands(self, edx, command, args);
}

// The game's chat input during a match (OnChatInput 0x52B730 in 3.8.1; pattern and registers from
// wkRealTime, WTFPL): ECX = game runtime, EAX = the typed text, one stack argument, ret 4. Lines
// starting with "/" are commands; we take "/hats …" and let everything else through. A register
// function again, so a small assembler thunk calls our C++ filter and then (or not) the original.
extern "C" int __cdecl wkhatGameChat(DWORD runtime, const char *text) {
    if (!text || text[0] != '/') return 0;
    std::string s(text + 1);
    size_t sp = s.find(' ');
    std::string cmd = lower(s.substr(0, sp));
    if (cmd != "hat" && cmd != "hats") return 0;
    g_chatRuntime = runtime;
    try { hatsCommand(cmd == "hats", sp == std::string::npos ? "" : s.substr(sp + 1)); } catch (...) { logf("sync: /hats failed\n"); }
    g_chatRuntime = 0;
    return 1;
}
extern "C" void hookGameChat();
extern "C" void *wkhatOrigGameChat;
void *wkhatOrigGameChat = nullptr;
asm(R"(
.intel_syntax noprefix
.globl _hookGameChat
_hookGameChat:
    push ecx                        # keep both register arguments for the original
    push eax
    push eax                        # text
    push ecx                        # runtime
    call _wkhatGameChat
    add  esp, 8
    test eax, eax
    pop  eax
    pop  ecx
    jnz  1f
    jmp  dword ptr [_wkhatOrigGameChat]   # not ours: the game handles it as usual
1:  xor  eax, eax
    ret  4                          # ours: done, like the game after one of its own commands
.att_syntax
)");

static void hookFn(const char *name, DWORD target, void *detour, void **original, bool &ok) {
    if (!wk::createEnableHook(name, target, detour, original)) ok = false;
}

void syncGameStarted() { g_inLobby = false; }
bool syncNetGame() { return isHost() || isClient(); }

// CPlayers, the lobby's table of machines (pattern + layout from WormForge, re/Signatures.toml and
// crates/engine/src/lobby.rs, MIT): 13 records 0x78 bytes apart, nickname at +0xC; record 0 = host.
static DWORD g_players_table = 0;
DWORD playersTable() { return g_players_table; }

void installSync() {
    if (DWORD p = scanPattern("CPlayers", "\xA4\xE8\x80\xA8\x16\x00\x8B\x75\x08\xEB\x5C\xB9\x00\x00\x00\x00\xE8\xE7\x3D\x00\x00\x69\xC0\x7B\x0D\x00\x00\x0F\xBE\x80",
                              "xxxxxxxxxxxx????xxxxxxxxxxxxxx"))
        g_players_table = *(DWORD *)(p + 12);
    // the slot objects tell "network game or not" – needed for team owners even with the sync off
    DWORD clientEnd0 = scanPattern("ClientEndscreenPacketHandler", "\x55\x8B\xEC\x83\xE4\xF8\x83\xEC\x08\x56\x8B\x75\x08\x0F\xB7\x06\x83\xC0\xE7\x83\xF8\x10\x57\x8B\xF9\x0F\x87\x00\x00\x00\x00\x0F\xB6\x80\x00\x00\x00\x00\xFF\x24\x85\x00\x00\x00\x00\x83\x7D\x0C\x08\x0F\x82\x00\x00\x00\x00\x8B\x4E\x04\x83\xE9\x01\x83\xF9\x0C\x0F\x83\x00\x00\x00\x00", "??????xxxxxxxxxxxxxxxxxxxxx????xxx????xxx????xxxxxx????xxxxxxxxxxx????");
    DWORD hostEnd0 = scanPattern("HostEndscreenPacketHandler", "\x6A\xFF\x68\x00\x00\x00\x00\x64\xA1\x00\x00\x00\x00\x50\x64\x89\x25\x00\x00\x00\x00\x83\xEC\x20\x53\x55\x56\x8B\x74\x24\x40\x0F\xB7\x06\x57\x33\xDB\x3B\xC3\x8B\xF9\x89\x7C\x24\x2C\x0F\x84\x00\x00\x00\x00\x83\xF8\x0F\x0F\x85\x00\x00\x00\x00", "???????xx????xxxx????xxxxxxxxxxxxxxxxxxxxxxxxxx????xxxxx????");
    if (clientEnd0 && hostEnd0) {
        g_clientSlot = *(DWORD *)(clientEnd0 + 0x103);
        g_hostSlot = *(DWORD *)(hostEnd0 + 0xC6);
    }
    if (!g_config.syncEnabled) { logf("sync: off ([Sync] Enabled=0)\n"); return; }
    // patterns from wkTerrainSync / wkRealTime (leading bytes are wildcards: other modules may have hooked there)
    DWORD hostLobby = scanPattern("HostLobbyPacketHandler", "\x83\xEC\x10\x8B\x44\x24\x1C\x83\xF8\x02\x53\x8B\xD9\x89\x5C\x24\x04\x0F\x82\x00\x00\x00\x00\x55\x8B\x6C\x24\x20\x0F\xB7\x4D\x00\x85\xC9\x56\x57\x0F\x84\x00\x00\x00\x00\x83\xF9\x10\x0F\x84\x00\x00\x00\x00\x83\xF9\x1A\x74\x18", "???????xxxxxxxxxxxx????xxxxxxxxxxxxxxx????xxxxx????xxxxx");
    DWORD hostEnd = scanPattern("HostEndscreenPacketHandler", "\x6A\xFF\x68\x00\x00\x00\x00\x64\xA1\x00\x00\x00\x00\x50\x64\x89\x25\x00\x00\x00\x00\x83\xEC\x20\x53\x55\x56\x8B\x74\x24\x40\x0F\xB7\x06\x57\x33\xDB\x3B\xC3\x8B\xF9\x89\x7C\x24\x2C\x0F\x84\x00\x00\x00\x00\x83\xF8\x0F\x0F\x85\x00\x00\x00\x00", "???????xx????xxxx????xxxxxxxxxxxxxxxxxxxxxxxxxx????xxxxx????");
    DWORD clientLobby = scanPattern("ClientLobbyPacketHandler", "\x55\x8B\xEC\x83\xE4\xF8\x83\xEC\x24\x53\x8B\x5D\x0C\x83\xFB\x02\x56\x8B\xF1\x57\x89\x74\x24\x10\x0F\x82\x00\x00\x00\x00\x8B\x7D\x08\x0F\xB7\x0F\x0F\xB7\xC1\x83\xF8\x32\x0F\x87\x00\x00\x00\x00\x0F\xB6\x90\x00\x00\x00\x00\xFF\x24\x95\x00\x00\x00\x00\x53", "??????xxxxxxxxxxxxxxxxxxxx????xxxxxxxxxxxxxx????xxx????xxx????x");
    DWORD clientEnd = scanPattern("ClientEndscreenPacketHandler", "\x55\x8B\xEC\x83\xE4\xF8\x83\xEC\x08\x56\x8B\x75\x08\x0F\xB7\x06\x83\xC0\xE7\x83\xF8\x10\x57\x8B\xF9\x0F\x87\x00\x00\x00\x00\x0F\xB6\x80\x00\x00\x00\x00\xFF\x24\x85\x00\x00\x00\x00\x83\x7D\x0C\x08\x0F\x82\x00\x00\x00\x00\x8B\x4E\x04\x83\xE9\x01\x83\xF9\x0C\x0F\x83\x00\x00\x00\x00", "??????xxxxxxxxxxxxxxxxxxxxx????xxx????xxx????xxxxxx????xxxxxxxxxxx????");
    DWORD unicast = scanPattern("HostUnicast", "\x8B\x44\x24\x04\x83\x78\x0C\x00\x74\x28\x69\xC9\x00\x00\x00\x00\x03\xC1\x83\xB8\x00\x00\x00\x00\x00\x75\x2F\x8D\x88\x00\x00\x00\x00\x8B\x01\x52", "??????xxxx??????xxxx?????xxxx????xxx");
    DWORD broadcast = scanPattern("HostBroadcast", "\x83\x78\x0C\x00\x55\x8B\x6C\x24\x0C\x74\x50\x53\x56\xBB\x00\x00\x00\x00\x57\x8D\xB0\x00\x00\x00\x00\x8D\x7B\x05\x8D\x64\x24\x00", "??????xxxxxxxx????x?????????xxxx");
    DWORD greentext = scanPattern("LobbySendGreentext", "\x6A\xFF\x68\x00\x00\x00\x00\x64\xA1\x00\x00\x00\x00\x50\x64\x89\x25\x00\x00\x00\x00\x51\x56\x57\x8B\xF1\x68\x00\x00\x00\x00\x8D\x4C\x24\x0C\xE8\x00\x00\x00\x00\x80\x7C\x24\x00\x00", "???????xx????xxxx????xxxxxx????xxxxx????xxx??");
    DWORD display = scanPattern("LobbyDisplayMessage", "\x55\x8B\xEC\x83\xE4\xF8\x64\xA1\x00\x00\x00\x00\x6A\xFF\x68\x00\x00\x00\x00\x50\x64\x89\x25\x00\x00\x00\x00\x83\xEC\x30\x53\x56\x57\xE8\x00\x00\x00\x00\x33\xC9\x85\xC0\x0F\x95\xC1\x85\xC9\x75\x0A\x68\x00\x00\x00\x00\xE8\x00\x00\x00\x00", "??????xx????xxx????xxxx????xxxxxxx????xxxxxxxxxxxx????x????");
    DWORD hostScreen = scanPattern("LobbyHostScreen", "\x6A\xFF\x68\x00\x00\x00\x00\x64\xA1\x00\x00\x00\x00\x50\x64\x89\x25\x00\x00\x00\x00\x83\xEC\x5C\x53\x8B\x5C\x24\x74\x55\x8B\x6C\x24\x74\x57\x8D\xBD\x00\x00\x00\x00\x57\x53\x68\x00\x00\x00\x00", "???????xx????xxxx????xxxxxxxxxxxxxxxx????xxx????");
    DWORD hostEndScreen = scanPattern("LobbyHostEndScreen", "\x64\xA1\x00\x00\x00\x00\x6A\xFF\x68\x00\x00\x00\x00\x50\x8B\x44\x24\x14\x64\x89\x25\x00\x00\x00\x00\x53\x8B\x5C\x24\x1C\x56\x57\x8B\x7C\x24\x1C\x53\x50\x57\xE8\x00\x00\x00\x00\x6A\x01\x8D\x8F\x00\x00\x00\x00\xC7\x44\x24\x00\x00\x00\x00\x00\x51", "??????xxx????xxxxxxxx????xxxxxxxxxxxxxxx????xxxx????xxx?????x");
    DWORD clientScreen = scanPattern("LobbyClientScreen", "\x6A\xFF\x68\x00\x00\x00\x00\x64\xA1\x00\x00\x00\x00\x50\x64\x89\x25\x00\x00\x00\x00\x83\xEC\x5C\x53\x8B\x5C\x24\x74\x55\x8B\x6C\x24\x74\x56\x57\x53\x55\xB9\x00\x00\x00\x00", "???????xx????xxxx????xxxxxxxxxxxxxxxxxx????");
    DWORD clientEndScreen = scanPattern("LobbyClientEndScreen", "\x64\xA1\x00\x00\x00\x00\x6A\xFF\x68\x00\x00\x00\x00\x50\x64\x89\x25\x00\x00\x00\x00\x53\x56\x57\x8B\x7C\x24\x1C\x6A\x01\x57\xB9\x00\x00\x00\x00\xE8\x00\x00\x00\x00\x8D\x87\x00\x00\x00\x00\x50\x33\xDB\x68\x00\x00\x00\x00\x53", "??????xxx????xxxx????xxxxxxxxxxx????x????xx????xxxx????x");
    if (!hostLobby || !hostEnd || !clientLobby || !clientEnd || !unicast || !broadcast || !greentext || !display ||
        !hostScreen || !hostEndScreen || !clientScreen || !clientEndScreen) {
        logf("sync: lobby functions not found – hat sync off\n");
        return;
    }
    // the slot objects are global variables; their addresses sit inside the end-screen handlers
    g_clientSlot = *(DWORD *)(clientEnd + 0x103);
    g_hostSlot = *(DWORD *)(hostEnd + 0xC6);
    g_hostUnicast = (void *)unicast;
    g_hostBroadcast = (void *)broadcast;
    g_myNick = *(const char **)(greentext + 0x4D);        // "push offset nickname" inside the function
    g_display = (Display_t)display;
    bool ok = true;
    hookFn("HostLobbyPacketHandler", hostLobby, (void *)&hookHostLobby, (void **)&origHostLobby, ok);
    hookFn("HostEndscreenPacketHandler", hostEnd, (void *)&hookHostEnd, (void **)&origHostEnd, ok);
    hookFn("ClientLobbyPacketHandler", clientLobby, (void *)&hookClientLobby, (void **)&origClientLobby, ok);
    hookFn("ClientEndscreenPacketHandler", clientEnd, (void *)&hookClientEnd, (void **)&origClientEnd, ok);
    hookFn("LobbyHostScreen", hostScreen, (void *)&hookHostScreen, (void **)&origHostScreen, ok);
    hookFn("LobbyHostEndScreen", hostEndScreen, (void *)&hookHostEndScreen, (void **)&origHostEndScreen, ok);
    hookFn("LobbyClientScreen", clientScreen, (void *)&hookClientScreen, (void **)&origClientScreen, ok);
    hookFn("LobbyClientEndScreen", clientEndScreen, (void *)&hookClientEndScreen, (void **)&origClientEndScreen, ok);
    DWORD clientCmd = scanPattern("LobbyClientCommands", "\x55\x8B\xEC\x83\xE4\xF8\x6A\xFF\x68\x00\x00\x00\x00\x64\xA1\x00\x00\x00\x00\x50\x64\x89\x25\x00\x00\x00\x00\x83\xEC\x40\x53\x56\x8B\x75\x08\x8B\x06\x57\x8B\xD9\x68\x00\x00\x00\x00\x50\x89\x5C\x24\x1C\xE8\x00\x00\x00\x00\x83\xC4\x08\x85\xC0", "??????xxx????xx????xxxx????xxxxxxxxxxxxxx????xxxxxx????xxxxx");
    DWORD hostCmd = scanPattern("LobbyHostCommands", "\x55\x8B\xEC\x83\xE4\xF8\x64\xA1\x00\x00\x00\x00\x6A\xFF\x68\x00\x00\x00\x00\x50\x64\x89\x25\x00\x00\x00\x00\x81\xEC\x00\x00\x00\x00\x53\x56\x8B\x75\x08\x8B\x06\x57\x68\x00\x00\x00\x00\x50\x8B\xF9\xE8\x00\x00\x00\x00\x83\xC4\x08\x85\xC0\x0F\x84\x00\x00\x00\x00\x8B\x06\x68\x00\x00\x00\x00\x50\xE8\x00\x00\x00\x00", "??????xx????xxx????xxxx????xx????xxxxxxxxx????xxxx????xxxxxxx????xxx????xx????");
    if (clientCmd && hostCmd) {                          // /hats – optional, the sync works without it
        hookFn("LobbyClientCommands", clientCmd, (void *)&hookClientCommands, (void **)&origClientCommands, ok);
        hookFn("LobbyHostCommands", hostCmd, (void *)&hookHostCommands, (void **)&origHostCommands, ok);
    } else logf("sync: lobby command functions not found – no /hats\n");
    DWORD gameChat = scanPattern("OnChatInput", "\x81\xEC\x00\x00\x00\x00\x55\x56\x57\x8B\xF8\x8A\x07\x84\xC0\x8B\xF1\x0F\x84\x00\x00\x00\x00\x3C\x2F\x0F\x85\x00\x00\x00\x00\x8D\x44\x24\x40", "??????xxxxxxxxxxxxx????xxxx????xxxx");
    DWORD showChat = scanPattern("ShowChatMessage", "\x81\xEC\x00\x00\x00\x00\x53\x55\x8B\xAC\x24\x00\x00\x00\x00\x80\xBD\x00\x00\x00\x00\x00\x8B\x85\x00\x00\x00\x00\x8B\x48\x24\x56\x8B\xB1\x00\x00\x00\x00\x57", "??????xxxxx????xx?????xx????xxxxxx????x");
    if (gameChat && showChat) {                          // /hats during a match
        g_showChat = (ShowChat_t)showChat;
        hookFn("OnChatInput", gameChat, (void *)&hookGameChat, &wkhatOrigGameChat, ok);
    } else logf("sync: game chat functions not found – no /hats during a match\n");
    logf("sync: %s (client slot 0x%08lX, host slot 0x%08lX, protocol %d)\n", ok ? "active" : "partly active",
         g_clientSlot, g_hostSlot, WKHATFUN_PROTOCOL);
}

}  // namespace wkhat
