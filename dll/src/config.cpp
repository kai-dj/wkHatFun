// wkHatFun – configuration: settings, hat catalogue and team hats (wkHatFun.ini next to the DLL),
//            anchors (wkHatFun\anchors.txt); old team file User\Teams\wkHatFun-hats.ini still read
#include "config.h"
#include "log.h"

#include <windows.h>
#include <cstdio>

namespace wkhat {

Config g_config;
RemoteTeams g_remoteTeams;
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
    for (auto &[section, keys] : readIni(g_configPath)) {
        if (section == "General") {
            for (auto &[k, v] : keys) {
                if (k == "HatsEnabled") c.hatsEnabled = toInt(v, 1) != 0;
                else if (k == "ToggleKey") parseToggleKey(v, c);
                else if (k == "LayerDelta") c.layerDelta = toInt(v, -1);
                else if (k == "LogHats") c.logHats = toInt(v, 40);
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
        } else if (section == "Default") {
            for (auto &[k, v] : keys) {
                if (k == "Hat") c.defaultHat = v;
                else if (k == "EasterEggHat") c.easterEggHat = v;
            }
        } else if (section.compare(0, 4, "Hat:") == 0) {
            Hat h;
            h.name = trim(section.substr(4));
            for (auto &[k, v] : keys) {
                if (k == "Sprite") h.sprite = v;
                else if (k == "Frames") h.frames = std::max(1, toInt(v, 32));
                else if (k == "BaseFrame") h.baseFrame = toInt(v, 0);
                else if (k == "Direction") h.direction = toInt(v, 1);
                else if (k == "Height") h.height = toInt(v, 6);
                else if (k == "Share") h.share = toInt(v, 1) != 0;
            }
            c.hats[h.name] = h;
        } else if (section.compare(0, 5, "Team:") == 0) {
            readTeam(c.teams[sectionKey(trim(section.substr(5)))], keys);
        }
    }
}

void logConfig() {
    const Config &c = g_config;
    logf("config: %s – hats %s, layerDelta %d, default hat \"%s\", %u hats in catalogue\n",
         g_configPath.c_str(), c.hatsEnabled ? "on" : "off", c.layerDelta, c.defaultHat.c_str(),
         (unsigned)c.hats.size());
    logf("  data dir %s, team hats %s\n", g_paths.dataDir.c_str(), g_paths.teamHats.c_str());
    for (auto &[name, h] : c.hats)
        logf("  hat %-16s sprite %s (frames %d, base %d, dir %d, height %d)\n", name.c_str(), h.sprite.c_str(),
             h.frames, h.baseFrame, h.direction, h.height);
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
    auto hatNamed = [&](const std::string &name) { return name == "none" || name.empty() ? nullptr : find(name); };
    // 1. our own [Team:…] sections: "<team> @ <owner>" before "<team>"
    for (const std::string &key : {teamKey(team, owner), team}) {
        auto t = c.teams.find(key);
        if (t == c.teams.end()) continue;
        auto w = t->second.worms.find(worm);
        if (w != t->second.worms.end()) return hatNamed(w->second);
        if (!t->second.hat.empty()) return hatNamed(t->second.hat);
    }
    // 2. what other players sent (an empty name = a hat they keep private → no hat, not our default).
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
