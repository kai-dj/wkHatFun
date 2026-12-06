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
//   C joins          H → C  Hello  {version, protocol}      (3 s after the slot's first packet)
//                   C → H  Info   {nick, version, teams, hats}
//   H stores Info   H → C  Get    {hash}                   (for each hat file H doesn't have yet)
//                   C → H  Data   {hash, part, parts, b64} (the .spr file in pieces)
//                   H → all Table {players: [Info, …]}     (all players incl. the host itself)
//   C reads Table   C → H  Get    {hash}                   (hat files C doesn't have)
//                   H → C  Data   …                        (from its own files or its cache)
// A client only ever talks after the host said Hello – so a game without wkHatFun on the host never
// receives anything unknown from us. Received hat files are checked (size, hash, "SPR" header) and
// stored by hash only (wkHatFun\sync\<hash>.spr), never under a name another player chose.
//
// Whose hat wins? Your own wkHatFun-hats.ini always wins. Assignments from other players only fill
// teams you didn't list yourself (so everybody can still overrule what they see on their screen).
//
// Function patterns: wkTerrainSync / wkRealTime (rm-rf-worms, WTFPL); addresses for 3.8.1.
#include "sync.h"

#include <windows.h>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "config.h"
#include "json.hpp"
#include "log.h"
#include "MinHook.h"
#include "scan.h"
#include "version.h"

using json = nlohmann::json;

namespace wkhat {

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
static void sendToAll(const json &j) {
    if (!isHost()) return;
    std::string p = packet(j);
    callHostBroadcast(g_hostBroadcast, g_hostSlot, p.data(), p.size());
}

// A line in the lobby chat, only on this machine (same format wkRealTime uses for its notes).
static void lobbyPrint(const std::string &msg) {
    logf("lobby: %s\n", msg.c_str());
    if (!g_display || !g_lobbyScreen) return;
    std::string line = std::string("SYS:") + MODULE + ":ALL:" + MODULE + ": " + msg;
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
        json jh = {{"frames", h.frames}, {"baseFrame", h.baseFrame}, {"direction", h.direction},
                   {"height", h.height}};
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

// Another player's Info → their hats into our catalogue ("sync:<nick>:<hat>"), their teams into the
// remote team list. Returns the hashes of hat files we don't have yet.
static std::vector<std::string> applyPlayer(const json &info) {
    std::vector<std::string> missing;
    std::string nick = info.value("nick", "");
    if (nick.empty() || (g_myNick && nick == g_myNick)) return missing;
    std::string version = info.value("version", "?");
    if (!g_noticed.count(nick)) {
        g_noticed.insert(nick);
        if (versionNumbers(version) > versionNumbers(WKHATFUN_VERSION))
            lobbyPrint(nick + " has a newer wkHatFun (" + version + ", yours: " WKHATFUN_VERSION
                       "). Update: " WKHATFUN_URL "/releases – changes: " WKHATFUN_URL "/blob/main/CHANGELOG.md");
        else
            lobbyPrint("hats synced with " + nick + " (wkHatFun " + version + ")");
        if (info.value("protocol", 0) > WKHATFUN_PROTOCOL)
            lobbyPrint(nick + " uses a newer hat sync – some of their hats may not show until you update.");
    }
    std::map<std::string, std::string> keyOf;          // their hat name → our catalogue key
    indexLocalHats();
    if (info.contains("hats") && info["hats"].is_object())
        for (auto &[name, jh] : info["hats"].items()) {
            if (!jh.is_object() || name.size() > 64) continue;
            Hat h;
            h.name = "sync:" + nick + ":" + name;
            h.frames = clampInt(jh, "frames", 32, 1, 256);
            h.baseFrame = clampInt(jh, "baseFrame", 0, 0, 255);
            h.direction = clampInt(jh, "direction", 1, -1, 1) < 0 ? -1 : 1;
            h.height = clampInt(jh, "height", 0, -32, 32);
            h.share = false;                            // never pass other people's hats on as our own
            std::string hash = jh.value("hash", ""), game = jh.value("game", "");
            auto local = isHash(hash) ? g_localByHash.find(hash) : g_localByHash.end();
            if (local != g_localByHash.end()) {          // same file as one of ours → use ours
                const Hat &mine = g_config.hats[local->second];
                if (mine.frames == h.frames && mine.baseFrame == h.baseFrame && mine.direction == h.direction &&
                    mine.height == h.height) { keyOf[name] = local->second; continue; }
                h.sprite = mine.sprite;                  // same picture, other settings: own entry, same file
            } else if (isHash(hash)) {
                h.sprite = "wkhatfun:sync\\" + hash + ".spr";
                if (GetFileAttributesA(syncFile(hash).c_str()) == INVALID_FILE_ATTRIBUTES) missing.push_back(hash);
            } else if (validGameSprite(game)) {
                h.sprite = game;
            } else continue;
            g_config.hats[h.name] = h;                  // replaces an older entry of the same player
            keyOf[name] = h.name;
        }
    auto mapHat = [&](const std::string &hat) { return hat == "none" ? hat : keyOf.count(hat) ? keyOf[hat] : ""; };
    if (info.contains("teams") && info["teams"].is_object())
        for (auto &[team, jt] : info["teams"].items()) {
            if (!jt.is_object() || g_config.teams.count(team)) continue;   // our own ini wins
            TeamHats t;
            t.hat = mapHat(jt.value("hat", ""));
            if (jt.contains("worms") && jt["worms"].is_object())
                for (auto &[worm, hat] : jt["worms"].items())
                    if (hat.is_string()) t.worms[worm] = mapHat(hat.get<std::string>());
            auto &byNick = g_remoteTeams[team];
            byNick[nick] = t;
            if (byNick.size() == 2)                      // in game each team's owner decides (hooks.cpp ownerOf)
                logf("sync: two players have a team called \"%s\"\n", team.c_str());
        }
    logf("sync: %s (wkHatFun %s): %u hats, %u missing files\n", nick.c_str(), version.c_str(),
         (unsigned)keyOf.size(), (unsigned)missing.size());
    return missing;
}

// ---------------------------------------------------------------- file transfer
struct Incoming { int parts = 0; std::vector<std::string> chunks; int got = 0; };
static std::map<std::string, Incoming> g_incoming;    // hash → pieces received so far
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
    if (in.chunks[part].empty() && !piece.empty()) { in.chunks[part] = piece; in.got++; }
    if (in.got < in.parts) return;
    std::string data;
    for (auto &c : in.chunks) data += c;
    g_incoming.erase(hash);
    g_wanted.erase(hash);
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

static void want(const std::string &hash, int fromSlot) {   // ask the owner (host: slot) or the host
    if (g_wanted.count(hash)) return;
    g_wanted.insert(hash);
    json j = {{"type", "Get"}, {"module", MODULE}, {"hash", hash}};
    if (fromSlot >= 0) sendToSlot(fromSlot, j); else sendToHost(j);
}

// ================================================================ the conversation
// Host: the client slots (W:A has 6). A slot is greeted 3 s after its first packet, not at once:
// while W:A is still admitting a machine, a packet type it doesn't know counts as a protocol
// error and drops the player (found by WormForge, crates/engine/src/transfer.rs, MIT).
static const int HOST_SLOTS = 6, SLOT_STRIDE = 0x19118, SLOT_STATE = 0x25C, CONNECTED = 3;
static const DWORD SETTLE_MS = 3000;
struct Peer { DWORD seen = 0; bool greeted = false; };
static Peer g_peers[HOST_SLOTS];
static bool g_inLobby = false;                      // never send anything during a match
static bool g_infoSent = false;                     // client: Info sent to this host
static std::map<int, json> g_players;               // host: slot → Info of that client

static bool slotConnected(int slot) {
    return isHost() && *(int *)(g_hostSlot + slot * SLOT_STRIDE + SLOT_STATE) == CONNECTED;
}

static void newLobby() {
    for (Peer &p : g_peers) p = Peer();
    g_infoSent = false; g_players.clear(); g_noticed.clear();
    g_wanted.clear(); g_incoming.clear(); g_pending.clear();
    g_remoteTeams.clear();
}

static void broadcastTable() {
    json players = json::array();
    players.push_back(ownInfo());
    for (auto &[slot, info] : g_players) players.push_back(info);
    sendToAll({{"type", "Table"}, {"module", MODULE}, {"players", players}});
}

static void onHostMessage(int slot, const json &j) {
    std::string type = j.value("type", "");
    if (type == "Info") {
        g_players[slot] = j;
        for (const std::string &hash : applyPlayer(j)) want(hash, slot);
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
                for (const std::string &hash : applyPlayer(info)) want(hash, -1);
    } else if (type == "Get") {
        std::string hash = j.value("hash", "");
        if (isHash(hash) && g_ownFiles.count(hash)) sendFile(hash, -1);
    } else if (type == "Data") {
        receiveChunk(j);
    }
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
// Timer on the lobby thread (every 200 ms): greet slots that have settled, forget slots that left.
static void CALLBACK syncTick(HWND, UINT, UINT_PTR, DWORD) {
    if (!g_inLobby || !isHost()) return;
    DWORD now = GetTickCount();
    try {
        for (int slot = 0; slot < HOST_SLOTS; slot++) {
            Peer &p = g_peers[slot];
            if (!slotConnected(slot)) {
                if (p.seen) { logf("sync: slot %d left\n", slot); g_players.erase(slot); }
                p = Peer();
            } else if (p.seen && !p.greeted && now - p.seen >= SETTLE_MS) {
                p.greeted = true;
                sendToSlot(slot, {{"type", "Hello"}, {"module", MODULE}, {"version", WKHATFUN_VERSION},
                                  {"protocol", WKHATFUN_PROTOCOL}});
                logf("sync: greeted slot %d\n", slot);
            }
        }
    } catch (...) { logf("sync: timer error\n"); }
}
static void enterLobby(DWORD screen, bool fresh) {
    static UINT_PTR timer = 0;
    g_lobbyScreen = screen;
    if (fresh) newLobby();
    g_inLobby = true;
    if (!timer) {                                       // created here: the lobby thread runs the message loop
        timer = SetTimer(nullptr, 0, 200, syncTick);
        if (!timer) logf("sync: SetTimer failed – no greetings\n");
    }
}
static int hostPacket(HostPacket_t orig, DWORD self, DWORD edx, int slot, unsigned char *p, size_t size) {
    json j;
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
    if (ours(p, size, j)) {
        if (!j.is_null()) try { onClientMessage(j); } catch (...) { logf("sync: bad message from host\n"); }
        return 0;
    }
    return orig(self, edx, p, size);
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
    int r = origClientScreen(a1, a2); enterLobby(a1, true); return r; }
static int __stdcall hookHostEndScreen(DWORD a1, unsigned a2, char a3, int a4) {
    int r = origHostEndScreen(a1, a2, a3, a4); enterLobby(a1, false); return r; }
static int __stdcall hookClientEndScreen(DWORD a1) {
    int r = origClientEndScreen(a1); enterLobby(a1, false); return r; }

// ================================================================ installation
static void hookFn(const char *name, DWORD target, void *detour, void **original, bool &ok) {
    if (!target || MH_CreateHook((void *)target, detour, original) != MH_OK || MH_EnableHook((void *)target) != MH_OK) {
        logf("sync: hook %s FAILED\n", name);
        ok = false;
    }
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
    logf("sync: %s (client slot 0x%08lX, host slot 0x%08lX, protocol %d)\n", ok ? "active" : "partly active",
         g_clientSlot, g_hostSlot, WKHATFUN_PROTOCOL);
}

}  // namespace wkhat
