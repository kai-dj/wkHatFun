// wkHatFun – configuration: settings, hat catalogue and team hats (wkHatFun.ini next to the DLL),
//            anchors (wkHatFun\anchors.txt); old team file User\Teams\wkHatFun-hats.ini still read
#include "config.h"
#include "log.h"

#include <algorithm>
#include <windows.h>
#include <cstdio>
#include <cstring>

namespace wkhat {

Config g_config;
RemoteTeams g_remoteTeams;
RemoteTeams g_remoteAll;
Paths g_paths;
std::map<std::string, SpriteAnchors> g_anchors;
std::map<std::string, std::vector<FrameMask>> g_masks;

// ---------------------------------------------------------------- minimal UTF-8 INI reader
// Own parser instead of GetPrivateProfileString: team and worm names may contain non-ASCII
// characters, and the file is meant to be edited as UTF-8.
using IniSections = std::vector<std::pair<std::string, std::vector<std::pair<std::string, std::string>>>>;

static std::string trim(const std::string &s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

static IniSections readIni(const std::string &path) {
    IniSections out;
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return out;
    char buf[1024];
    bool first = true;
    while (fgets(buf, sizeof buf, f)) {
        std::string line(buf);
        if (first && line.compare(0, 3, "\xEF\xBB\xBF") == 0) line.erase(0, 3);   // UTF-8 BOM
        first = false;
        line = trim(line);
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line.front() == '[' && line.back() == ']') {
            out.push_back({trim(line.substr(1, line.size() - 2)), {}});
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos || out.empty()) continue;
        std::string value = line.substr(eq + 1);
        size_t comment = value.find(" ;");                // trailing comment
        if (comment != std::string::npos) value.erase(comment);
        out.back().second.push_back({trim(line.substr(0, eq)), trim(value)});
    }
    fclose(f);
    return out;
}

static int toInt(const std::string &s, int fallback) {
    try { return std::stoi(s); } catch (...) { return fallback; }
}
static double toDouble(const std::string &s, double fallback) {
    // strtod depends on the C locale for the decimal point; W:A doesn't change it ("C": always '.')
    char *end = nullptr;
    double v = strtod(s.c_str(), &end);
    return end && end != s.c_str() ? v : fallback;
}

// ---------------------------------------------------------------- hat keys
// The same keys work in a hat folder's hat.ini ([Hat] section) and in [Hat:<name>] of wkHatFun.ini.
// `folder` is the hat folder relative to the data folder ("hats\crown") for hat.ini, "" for the main
// ini: there Sprite= is given as before (game sprite or wkhatfun:<path>), in hat.ini it names a file
// in the hat's own folder.
static void applyHatKey(Hat &h, const std::string &k, const std::string &v, const std::string &folder) {
    if (k == "Sprite") {
        if (folder.empty()) h.sprite = v;
        else if (!v.empty() && v.find_first_of("\\/:") == std::string::npos)   // a file name, no paths
            h.sprite = "wkhatfun:" + folder + "\\" + v;
    }
    else if (k == "Frames") h.frames = std::max(1, toInt(v, h.frames));
    else if (k == "BaseFrame") h.baseFrame = toInt(v, h.baseFrame);
    else if (k == "Direction") h.direction = toInt(v, h.direction) < 0 ? -1 : 1;
    else if (k == "OffsetX") h.offsetX = toDouble(v, h.offsetX);
    else if (k == "OffsetY" || k == "Height") h.offsetY = toDouble(v, h.offsetY);   // Height: up to 0.3.0
    else if (k == "LabelLift") h.labelLift = std::clamp(toInt(v, -1), -1, 80);
    else if (k == "Share") h.share = toInt(v, 1) != 0;
    else if (k == "Name") h.displayName = v;
    else if (k == "Author") h.author = v;
    else if (k == "License") h.license = v;
    else if (k == "Description") h.description = v;
    // Format= (layout version) and unknown keys: ignored – newer hat.ini files stay readable
}

// Frame count from a .spr header: "SPR\x1a", u32 size, u16 flags, u16 palette size n, n × RGB,
// then 6 bytes animation values, u16 width, u16 height, u16 frame count (see tools/waspr.py).
static int sprFrameCount(const std::string &path) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return 0;
    unsigned char head[12];
    int frames = 0;
    if (fread(head, 1, 12, f) == 12 && !memcmp(head, "SPR\x1a", 4)) {
        int colours = head[10] | head[11] << 8;
        unsigned char tail[12];
        if (fseek(f, 12 + 3 * colours, SEEK_SET) == 0 && fread(tail, 1, 12, f) == 12)
            frames = tail[10] | tail[11] << 8;
    }
    fclose(f);
    return frames;
}

static bool validHatName(const std::string &n) {   // folder names that become hat names: a–z 0–9 - _
    if (n.empty() || n.size() > 64) return false;
    for (char ch : n)
        if (!(islower((unsigned char)ch) || isdigit((unsigned char)ch) || ch == '-' || ch == '_')) return false;
    return true;
}

// Every folder wkHatFun\hats\<name>\ with a sprite is a hat named <name>. Sprite: Sprite= in hat.ini,
// else <name>.spr, else the only .spr in the folder. Defaults are the hat maker's (frame 0 upright,
// frames counter-clockwise, centred on the hat line); hat.ini can change every key.
static void scanHatFolders(Config &c, const std::string &dataDir) {
    WIN32_FIND_DATAA fd;
    HANDLE dirs = FindFirstFileA((dataDir + "\\hats\\*").c_str(), &fd);
    if (dirs == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        std::string name = fd.cFileName;
        if (!validHatName(name)) continue;           // also skips "." and ".."; hats\source\ has no .spr
        std::string rel = "hats\\" + name, dir = dataDir + "\\" + rel;
        Hat h;
        h.name = name;
        h.baseFrame = 0; h.direction = -1; h.offsetY = 0;
        h.from = "folder";
        // sprite: <name>.spr, else the only *.spr
        std::string spr;
        if (GetFileAttributesA((dir + "\\" + name + ".spr").c_str()) != INVALID_FILE_ATTRIBUTES) spr = name + ".spr";
        else {
            WIN32_FIND_DATAA sf;
            HANDLE files = FindFirstFileA((dir + "\\*.spr").c_str(), &sf);
            int count = 0;
            if (files != INVALID_HANDLE_VALUE) {
                do { if (!(sf.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { spr = sf.cFileName; count++; } }
                while (FindNextFileA(files, &sf));
                FindClose(files);
            }
            if (count != 1) spr.clear();             // none, or ambiguous without Sprite=
        }
        if (!spr.empty()) h.sprite = "wkhatfun:" + rel + "\\" + spr;
        for (auto &[section, keys] : readIni(dir + "\\hat.ini"))
            if (section == "Hat")
                for (auto &[k, v] : keys) applyHatKey(h, k, v, rel);
        if (h.sprite.compare(0, 9, "wkhatfun:")) continue;   // folder without a usable sprite: not a hat
        int n = sprFrameCount(dataDir + "\\" + h.sprite.substr(9));
        if (n > 0) h.frames = n;                     // the file knows best (Frames= only matters if it can't be read)
        c.hats[name] = h;
    } while (FindNextFileA(dirs, &fd));
    FindClose(dirs);
}

// ---------------------------------------------------------------- wkHatFun.ini
// "Ctrl+H", "Alt+Shift+F9", "Ctrl+0x48", "none" → virtual-key code + modifiers. Letters and digits are
// their own VK codes ('A' = 0x41 …), F1–F24 start at VK_F1 (0x70); anything else can be given as hex.
static void parseToggleKey(const std::string &spec, Config &c) {
    c.toggleVk = 0; c.toggleCtrl = c.toggleAlt = c.toggleShift = false;
    std::string s;
    for (char ch : spec) s += (char)toupper((unsigned char)ch);
    if (s.empty() || s == "NONE") return;
    size_t start = 0;
    while (true) {
        size_t plus = s.find('+', start);
        std::string part = trim(s.substr(start, plus == std::string::npos ? std::string::npos : plus - start));
        if (plus == std::string::npos) {          // last part = the key itself
            if (part.size() == 1 && isalnum((unsigned char)part[0])) c.toggleVk = part[0];
            else if (part.size() >= 2 && part[0] == 'F' && isdigit((unsigned char)part[1]))
                c.toggleVk = VK_F1 + atoi(part.c_str() + 1) - 1;
            else if (part.rfind("0X", 0) == 0) c.toggleVk = (int)strtol(part.c_str(), nullptr, 16);
            return;
        }
        if (part == "CTRL") c.toggleCtrl = true;
        else if (part == "ALT") c.toggleAlt = true;
        else if (part == "SHIFT") c.toggleShift = true;
        start = plus + 1;
    }
}

static std::string g_configPath;

std::string teamKey(const std::string &team, const std::string &nick) {
    if (nick.empty()) return team;
    std::string k = team + "\x01";
    for (char ch : nick) k += (char)tolower((unsigned char)ch);
    return k;
}

// "Hazy McPhantasy @ Ker" → key for team "Hazy McPhantasy" of player Ker; without "@" any owner.
static std::string sectionKey(const std::string &name) {
    size_t at = name.rfind('@');
    if (at != std::string::npos) {
        std::string team = trim(name.substr(0, at)), nick = trim(name.substr(at + 1));
        if (!team.empty() && !nick.empty() && nick.find(' ') == std::string::npos) return teamKey(team, nick);
    }
    return name;
}

static std::string lowerAscii(std::string s) {
    for (char &ch : s) ch = (char)tolower((unsigned char)ch);
    return s;
}

// ---------------------------------------------------------------- block list
Blocked g_blocked;
int g_hatGeneration = 0;
static std::string blockedPath() { return g_paths.dataDir + "\\blocked.txt"; }

void loadBlocked() {
    g_blocked = Blocked();
    FILE *f = fopen(blockedPath().c_str(), "rb");
    if (!f) return;
    char buf[512];
    while (fgets(buf, sizeof buf, f)) {
        std::string line(buf), note;
        size_t semi = line.find(';');
        if (semi != std::string::npos) { note = trim(line.substr(semi + 1)); line.erase(semi); }
        line = trim(line);
        size_t sp = line.find(' ');
        if (sp == std::string::npos) continue;
        std::string kind = line.substr(0, sp), value = trim(line.substr(sp + 1));
        if (kind == "hat" && value.size() == 16) g_blocked.hats.insert(lowerAscii(value));
        else if (kind == "player" && !value.empty()) g_blocked.players.insert(value = lowerAscii(value));
        else continue;
        if (!note.empty()) g_blocked.notes[kind + " " + lowerAscii(value)] = note;
    }
    fclose(f);
    logf("blocked: %u hats, %u players (%s)\n", (unsigned)g_blocked.hats.size(), (unsigned)g_blocked.players.size(),
         blockedPath().c_str());
}

void saveBlocked() {
    FILE *f = fopen(blockedPath().c_str(), "wb");
    if (!f) { logf("blocked: can't write %s\n", blockedPath().c_str()); return; }
    fprintf(f, "; wkHatFun – hats you don't want to see. Written by the chat command /hat block, read at start.\r\n"
               "; hat <checksum>  = this hat file, whoever sends it;  player <nick> = every hat of that player\r\n"
               "; To undo: /hat unblock in the chat, or delete the line.\r\n");
    auto line = [&](const std::string &kind, const std::string &v) {
        auto n = g_blocked.notes.find(kind + " " + v);
        fprintf(f, "%s %s%s%s\r\n", kind.c_str(), v.c_str(), n == g_blocked.notes.end() ? "" : " ; ",
                n == g_blocked.notes.end() ? "" : n->second.c_str());
    };
    for (auto &h : g_blocked.hats) line("hat", h);
    for (auto &p : g_blocked.players) line("player", p);
    fclose(f);
}

bool playerRule(const std::string &nick, std::string &hat) {
    if (nick.empty()) return false;
    std::string k = lowerAscii(nick);
    if (g_blocked.players.count(k)) { hat = "none"; return true; }
    auto it = g_config.players.find(k);
    if (it == g_config.players.end()) return false;
    hat = it->second;
    return true;
}

static void readTeam(TeamHats &t, const std::vector<std::pair<std::string, std::string>> &keys) {
    for (auto &[k, v] : keys) {
        if (k == "Hat") t.hat = v;
        else if (k.compare(0, 5, "Worm.") == 0) t.worms[k.substr(5)] = v;
    }
}

void loadConfig(const std::string &dllDir) {
    g_configPath = dllDir + "\\wkHatFun.ini";
    g_paths.dataDir = dllDir + "\\wkHatFun";
    g_paths.teamHats = dllDir + "\\User\\Teams\\wkHatFun-hats.ini";
    Config &c = g_config;
    std::vector<std::pair<std::string, std::vector<std::pair<std::string, std::string>>>> hatSections;
    for (auto &[section, keys] : readIni(g_configPath)) {
        if (section == "General") {
            for (auto &[k, v] : keys) {
                if (k == "HatsEnabled") c.hatsEnabled = toInt(v, 1) != 0;
                else if (k == "ToggleKey") parseToggleKey(v, c);
                else if (k == "LayerDelta") c.layerDelta = toInt(v, -1);
                else if (k == "LogHats") c.logHats = toInt(v, 40);
                else if (k == "LiftLabels") c.liftLabels = toInt(v, 1) != 0;
                else if (k == "LabelGap") c.labelGap = toInt(v, 1);
                else if (k == "MaxLabelLift") c.maxLabelLift = std::clamp(toInt(v, 12), 0, 80);
                else if (k == "SnapToPixel") c.snapToPixel = toInt(v, 1) != 0;
                else if (k == "DebugDump") c.debugDump = toInt(v, 0) != 0;
                else if (k == "HideHeadwear") c.hideHeadwear = toInt(v, 1) != 0;
                else if (k == "HatColourSlots") c.hatColourSlots = toInt(v, 0);
                else if (k == "DataDir" && !v.empty()) g_paths.dataDir = v;      // development override
                else if (k == "TeamHats" && !v.empty()) g_paths.teamHats = v;    // development override
            }
        } else if (section == "Sync") {
            for (auto &[k, v] : keys)
                if (k == "Enabled") c.syncEnabled = toInt(v, 1) != 0;
                else if (k == "ProgressBar") c.syncBar = toInt(v, 1) != 0;
                else if (k == "BarColour") c.syncBarColour = (int)strtol(v.c_str(), nullptr, 0) & 0xFF;
        } else if (section == "Default") {
            for (auto &[k, v] : keys) {
                if (k == "Hat") c.defaultHat = v;
                else if (k == "EasterEggHat") c.easterEggHat = v;
            }
        } else if (section.compare(0, 4, "Hat:") == 0) {
            hatSections.push_back({trim(section.substr(4)), keys});   // applied after the folder scan
        } else if (section.compare(0, 5, "Team:") == 0) {
            readTeam(c.teams[sectionKey(trim(section.substr(5)))], keys);
        } else if (section.compare(0, 7, "Player:") == 0) {
            for (auto &[k, v] : keys)
                if (k == "Hat") c.players[lowerAscii(trim(section.substr(7)))] = v;
        }
    }
    // Hats: first the folders (wkHatFun\hats\<name>\), then [Hat:<name>] sections on top – a section
    // for a folder hat only changes the keys it names; a section without a folder is a hat of its own
    // (the game's sprites: sheep, missile …, or a hat file somewhere else, as up to 0.3.0).
    scanHatFolders(c, g_paths.dataDir);
    for (auto &[name, keys] : hatSections) {
        auto it = c.hats.find(name);
        if (it != c.hats.end()) it->second.from = "folder+ini";
        Hat &h = it != c.hats.end() ? it->second : c.hats[name];
        if (it == c.hats.end()) { h.name = name; h.from = "ini"; }
        for (auto &[k, v] : keys) applyHatKey(h, k, v, "");
    }
}

void logConfig() {
    const Config &c = g_config;
    logf("config: %s – hats %s, layerDelta %d, default hat \"%s\", %u hats in catalogue\n",
         g_configPath.c_str(), c.hatsEnabled ? "on" : "off", c.layerDelta, c.defaultHat.c_str(),
         (unsigned)c.hats.size());
    logf("  data dir %s, team hats %s\n", g_paths.dataDir.c_str(), g_paths.teamHats.c_str());
    for (auto &[name, h] : c.hats)
        logf("  hat %-16s sprite %s (frames %d, base %d, dir %d, offset %g,%g; %s)%s%s\n", name.c_str(),
             h.sprite.c_str(), h.frames, h.baseFrame, h.direction, h.offsetX, h.offsetY, h.from.c_str(),
             h.author.empty() ? "" : " by ", h.author.c_str());
}

// ---------------------------------------------------------------- old team file
// Up to 0.2.0 the team hats lived in User\Teams\wkHatFun-hats.ini ([<team>] sections). Still read,
// so updating doesn't take anybody's hats away – [Team:…] sections in wkHatFun.ini win.
void loadTeamHats(const std::string &path) {
    size_t inIni = g_config.teams.size(), old = 0;
    for (auto &[section, keys] : readIni(path)) {
        std::string key = sectionKey(section);
        if (g_config.teams.count(key)) continue;
        readTeam(g_config.teams[key], keys);
        old++;
    }
    logf("team hats: %u in wkHatFun.ini\n", (unsigned)inIni);
    if (old) logf("team hats: %u more from the old file %s – please move them into wkHatFun.ini as "
                  "[Team:<name>] (see CHANGELOG)\n", (unsigned)old, path.c_str());
}

const Hat *hatFor(const std::string &team, const std::string &worm, const std::string &owner) {
    const Config &c = g_config;
    auto find = [&](const std::string &name) -> const Hat * {
        auto it = c.hats.find(name);
        return it == c.hats.end() ? nullptr : &it->second;
    };
    // a hat file on the block list never shows, whoever assigned it
    auto hatNamed = [&](const std::string &name) -> const Hat * {
        const Hat *h = name == "none" || name.empty() ? nullptr : find(name);
        return h && !h->hash.empty() && g_blocked.hats.count(h->hash) ? nullptr : h;
    };
    // 1. our own [Team:…] sections: "<team> @ <owner>" before "<team>"
    for (const std::string &key : {teamKey(team, owner), team}) {
        auto t = c.teams.find(key);
        if (t == c.teams.end()) continue;
        auto w = t->second.worms.find(worm);
        if (w != t->second.worms.end()) return hatNamed(w->second);
        if (!t->second.hat.empty()) return hatNamed(t->second.hat);
    }
    // 2. a rule for the team's owner: [Player:<nick>] Hat= or a blocked player (online, owner known)
    std::string rule;
    if (playerRule(owner, rule)) return hatNamed(rule);
    // 3. what other players sent (an empty name = a hat they keep private → no hat, not our default).
    // The owner's own list if we know who owns the team; otherwise (several players with a team of
    // this name) the one that names this very worm, else the first nickname in alphabetical order.
    auto r = g_remoteTeams.find(team);
    if (r != g_remoteTeams.end() && !r->second.empty()) {
        if (!owner.empty()) {                       // known owner: only their list counts
            for (auto &[nick, th] : r->second)
                if (teamKey("", nick) == teamKey("", owner)) {
                    auto w = th.worms.find(worm);
                    return hatNamed(w != th.worms.end() ? w->second : th.hat);
                }
        } else {
            for (auto &[nick, th] : r->second) {
                auto w = th.worms.find(worm);
                if (w != th.worms.end()) return hatNamed(w->second);
            }
            return hatNamed(r->second.begin()->second.hat);
        }
    }
    if (team == c.easterEggTeam)
        if (const Hat *h = find(c.easterEggHat)) return h;   // 🍄
    return find(c.defaultHat);
}

// ---------------------------------------------------------------- names
// W:A 3.8 character table: Windows-1252 with Cyrillic, Hungarian and Turkish letters in
// 0x80..0xBF (worms2d.info "WA character table"). 0xC0..0xFF equal Latin-1.
static const char *const WA_HIGH[64] = {
    "Б", "Г", "Д", "Ж", "З", "И", "Й", "К", "Л", "П", "У", "Ф", "Ц", "Ч", "Ш", "Щ",   // 0x80
    "Ъ", "Ы", "Ь", "Э", "Ю", "\uFFFD", "Я", "б", "в", "г", "д", "ж", "з", "и", "й", "Ÿ",   // 0x90
    "\u00A0", "¡", "к", "£", "\uFFFD", "л", "м", "н", "п", "т", "ф", "ц", "ч", "ш", "щ", "ъ",   // 0xA0
    "ы", "ь", "э", "ю", "я", "Ő", "ő", "Ű", "ű", "Ğ", "ğ", "Ş", "ş", "İ", "ı", "¿",   // 0xB0
};

std::string toUtf8(const std::string &waName) {
    std::string out;
    for (unsigned char ch : waName) {
        if (ch < 0x80) out += (char)ch;
        else if (ch < 0xC0) out += WA_HIGH[ch - 0x80];
        else {                                   // Latin-1 → two UTF-8 bytes
            out += (char)(0xC0 | (ch >> 6));
            out += (char)(0x80 | (ch & 0x3F));
        }
    }
    return out;
}

// UTF-8 → W:A charset, for lines we print into the game's chats. Characters W:A has (ASCII, its
// Cyrillic/Turkish/Hungarian letters, Latin-1) map back exactly; dashes and typographic quotes become
// their plain ASCII look-alikes, anything else '?'. Without this, "–" shows as three odd characters.
std::string fromUtf8(const std::string &s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        size_t len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        if (len == 1) { out += c < 0x80 ? (char)c : '?'; i++; continue; }
        std::string seq = s.substr(i, len);
        i += len;
        char ch = '?';
        for (int k = 0; k < 64; k++)
            if (seq == WA_HIGH[k] && seq != "\uFFFD") { ch = (char)(0x80 + k); break; }
        if (ch == '?' && len == 2) {                     // Latin-1 range U+00C0..U+00FF
            unsigned cp = ((c & 0x1F) << 6) | (seq[1] & 0x3F);
            if (cp >= 0xC0 && cp <= 0xFF) ch = (char)cp;
        }
        if (ch == '?') {
            if (seq == "\u2013" || seq == "\u2014" || seq == "\u2212") ch = '-';
            else if (seq == "\u2018" || seq == "\u2019") ch = '\'';
            else if (seq == "\u201C" || seq == "\u201D" || seq == "\u201E") ch = '"';
            else if (seq == "\u2192") { out += "->"; continue; }
            else if (seq == "\u2026") { out += "..."; continue; }
        }
        out += ch;
    }
    return out;
}

// ---------------------------------------------------------------- anchors.txt
void loadAnchors(const std::string &dataDir) {
    std::string path = dataDir + "\\anchors.txt";
    FILE *f = fopen(path.c_str(), "r");
    if (!f) { logf("anchors: %s not found – no hats\n", path.c_str()); return; }

    // Format: "<sprite.spr> <frames> <width> <height> [<anim flags>]" followed by <frames> lines
    // "mx my angle visible view". Without anim flags (older files): looping, as before.
    char line[256], name[128];
    int n, w, h, fl;
    while (fgets(line, sizeof line, f)) {
        int k = sscanf(line, "%127s %d %d %d %d", name, &n, &w, &h, &fl);
        if (k < 4) continue;
        SpriteAnchors sa{w, h, k == 5 ? fl : 1, n, false, {}};
        for (int i = 0; i < n; i++) {
            Anchor a{};
            if (!fgets(line, sizeof line, f) ||
                sscanf(line, "%f %f %f %d %d", &a.mx, &a.my, &a.angle, &a.visible, &a.view) != 5) break;
            sa.frames.push_back(a);
        }
        g_anchors[name] = std::move(sa);
    }
    fclose(f);
    logf("anchors: %u worm sprites loaded\n", (unsigned)g_anchors.size());
}

// ---------------------------------------------------------------- masks.txt
void loadMasks(const std::string &dataDir) {
    std::string path = dataDir + "\\masks.txt";
    FILE *f = fopen(path.c_str(), "r");
    if (!f) { logf("masks: %s not found\n", path.c_str()); return; }
    // "; comment" line, then per sprite "<sprite.spr> <count>" and <count> lines
    // "<frame> <crc32 hex> <w> <h> <n> <index> …"
    char line[256];
    if (!fgets(line, sizeof line, f)) { fclose(f); return; }
    char name[128];
    int count, frames = 0;
    while (fscanf(f, "%127s %d", name, &count) == 2) {
        auto &list = g_masks[name];
        for (int i = 0; i < count; i++) {
            FrameMask m{};
            int n;
            if (fscanf(f, "%d %x %d %d %d", &m.frame, &m.crc, &m.w, &m.h, &n) != 5) break;
            m.pixels.resize(n);
            for (int k = 0; k < n; k++) fscanf(f, "%d", &m.pixels[k]);
            list.push_back(std::move(m));
            frames++;
        }
    }
    fclose(f);
    logf("masks: %u sprites, %d frames (HideHeadwear=%d)\n", (unsigned)g_masks.size(), frames, g_config.hideHeadwear);
}

}  // namespace wkhat
