// wkHatFun – configuration: settings, hat catalogue and team hats (wkHatFun.ini next to the DLL),
//            anchors (wkHatFun\anchors.txt); old team file User\Teams\wkHatFun-hats.ini still read
#pragma once
#include <map>
#include <set>
#include <string>
#include <vector>

namespace wkhat {

// A hat: a sprite with rotation frames – either a game sprite (e.g. sheeplau.spr) or one of our
// own (Sprite=wkhatfun:<path>, loaded from the data folder, see hooks.cpp "own hat sprites").
// Own hats live in folders: wkHatFun\hats\<name>\ with <name>.spr and an optional hat.ini (since
// 0.4.0, see loadConfig). A [Hat:<name>] section in wkHatFun.ini adds a hat or overrides keys.
struct Hat {
    std::string name;
    std::string sprite = "sheeplau.spr";
    int frames = 32;           // number of rotation frames in the sprite
    int baseFrame = 24;        // frame that looks right on an upright head
    int direction = 1;         // 1 = frame index increases clockwise, -1 = counter-clockwise
    // Offset of the hat centre from the centre of the hat line, in game pixels, in the head's own
    // coordinates – it turns with the head and flips with the worm:
    //   offsetX > 0: forward (the way the worm looks), offsetY > 0: up (away from the head).
    // Decimals are allowed; rounding happens only at the very end (SnapToPixel). Height= = OffsetY=.
    double offsetX = 0;
    double offsetY = 6;
    // LabelLift= in hat.ini: px to move the name/health labels up for this hat; -1 = automatic
    // (from the hat's height, capped by [General] MaxLabelLift=)
    int labelLift = -1;
    int spriteId = -1;         // resolved at runtime when the game loads the sprite
    bool share = true;         // Share=0: never sent to other players by the hat sync
    std::string from;          // where it was defined: "folder", "ini", "folder+ini", "sync" (log only)
    std::string hash;          // hats from the sync: checksum of the file (for the block list)
    // hat.ini [Hat] info keys – shown in the log, not used for drawing (yet)
    std::string displayName, author, license, description;
};

// Hats of one team ([Team:<name>] or [Team:<name> @ <nick>] in wkHatFun.ini, UTF-8).
struct TeamHats {
    std::string hat;                             // Hat=     default for the whole team
    std::map<std::string, std::string> worms;    // Worm.<name>=  per-worm exceptions
};

struct Config {
    bool hatsEnabled = true;
    bool syncEnabled = true;   // [Sync] Enabled=: exchange hats with other wkHatFun players in the lobby
    bool syncBar = true;       // [Sync] ProgressBar=: show incoming syncs as W:A's bar over the player's name
    int syncBarColour = 200;   // [Sync] BarColour=: front-end palette index of that bar (200 yellowish, aik; W:A map bar 0xE6)
    // [General] ToggleKey=Ctrl+H: in-game hotkey that switches hats on/off (empty or "none" = no hotkey).
    // Stored as a Windows virtual-key code plus the modifiers that must be held with it.
    int toggleVk = 'H';
    bool toggleCtrl = true, toggleAlt = false, toggleShift = false;
    int layerDelta = -1;       // render queue: smaller layer = drawn later → -1 puts the hat in front
    int logHats = 40;          // log this many hat draw calls (debugging)
    bool liftLabels = true;    // move name/health/fuel labels up so a hat doesn't cover them
    int labelGap = 1;
    int maxLabelLift = 12;     // automatic lift never more than this (huge hats would push labels far up)          // free pixels between the top of the hat and the lowest label
    bool snapToPixel = true;   // whole-pixel offset hat ↔ worm (no 1 px wobble from sub-pixel worm positions)
    bool debugDump = false;    // log strings found in worm/team objects (research)
    bool hideHeadwear = true;  // clear the game's own headwear pixels listed in masks.txt
    int hatColourSlots = 0;    // free palette slots all hats together may take (0 = only colours the game already uses)
    std::string defaultHat = "none";            // [Default] Hat=  ("none" = no hat)
    std::string easterEggTeam = "Hazy McPhantasy";
    std::string easterEggHat = "mushroom-helmet";
    std::map<std::string, Hat> hats;            // [Hat:<name>] catalogue
    std::map<std::string, TeamHats> teams;      // [Team:…] sections, key = teamKey(team, nick)
    std::map<std::string, std::string> players; // [Player:<nick>] Hat=  (key: nick in lower case)
};

// Hats you don't want to see (wkHatFun\blocked.txt, written by the lobby command /hats block):
// a hat file by checksum – whoever sends it – or every hat of one player.
struct Blocked {
    std::set<std::string> hats;                  // checksums (16 hex digits)
    std::set<std::string> players;               // nicks in lower case
    std::map<std::string, std::string> notes;    // "hat <hash>" / "player <nick>" → comment in the file
};
extern Blocked g_blocked;
void loadBlocked();
void saveBlocked();
// What a player's teams wear no matter what they sent: "none" for a blocked player, else their
// [Player:<nick>] Hat=. False if there's no rule for this nick.
bool playerRule(const std::string &nick, std::string &hat);
// Teams of the current match with their owner's nickname (online only) – for /hat during a match.
extern std::set<std::pair<std::string, std::string>> g_matchTeams;   // (team UTF-8, owner in lower case)
// Bumped whenever hat choices may have changed (sync, /hats block): worms look their hat up again.
extern int g_hatGeneration;

// Hat line per animation frame of a worm sprite (see ../../tools/export_anchors.py).
struct Anchor {
    float mx, my;   // centre of the hat line in sprite-cell pixels
    float angle;    // degrees, counter-clockwise positive (0 = upright)
    int visible;    // 0 = hidden, 1 = in front, 2 = behind (behind not implemented yet)
    int view;       // 0 = side, 1 = front, 2 = back (hat views: not implemented yet)
};
struct SpriteAnchors {
    int width, height;           // sprite cell size
    int animFlags = 1;           // sprite header: 1 = loops (else clamps at the end), 2 = ping-pong
    int count = 0;               // frames the game plays (LoadSprite may cut them, see hookLoadSprite)
    bool roundNearest = false;   // LoadSprite flag: nearest frame (wraps to 0) instead of rounding down
    std::vector<Anchor> frames;
};

// Pixels to clear (palette index 0 = transparent) in one frame of a game sprite (masks.txt,
// generated by ../../tools/masks.py). crc = CRC32 of the frame shape (w × h bytes, 1 = opaque).
struct FrameMask {
    int frame, w, h;
    unsigned crc;
    std::vector<int> pixels;   // index = y * w + x
};

extern Config g_config;
// Team hats received from other players in the lobby (sync.cpp). Only used for teams that are not in
// our own wkHatFun-hats.ini – your own choices always win on your screen.
// Team name → player nickname → their hats: two players may both have a team called "Spanky".
typedef std::map<std::string, std::map<std::string, TeamHats>> RemoteTeams;
extern RemoteTeams g_remoteTeams;
// … and everything they sent, before blocks and [Player:] rules: hats to load at match start too, so
// that /hat unblock during a match can show them at once.
extern RemoteTeams g_remoteAll;
extern std::map<std::string, std::vector<FrameMask>> g_masks;   // sprite file name → masks
extern std::map<std::string, SpriteAnchors> g_anchors;   // sprite file name → anchors

struct Paths {
    std::string dataDir;    // anchors.txt, log\  (default: wkHatFun\ next to the DLL)
    std::string teamHats;   // old team file (User\Teams\wkHatFun-hats.ini), read if present
};
extern Paths g_paths;

// Reads wkHatFun.ini next to the DLL: [General] (incl. optional DataDir=, TeamHats=),
// [Default], [Hat:<name>]. Sets g_config and g_paths. Call before logOpen().
void loadConfig(const std::string &dllDir);
void logConfig();                              // log the loaded configuration
void loadTeamHats(const std::string &path);
void loadAnchors(const std::string &dataDir);
void loadMasks(const std::string &dataDir);

// Key of a team section: the team name, plus "\x01<nick in lower case>" for "<team> @ <nick>".
// WormNET nicks are case-insensitive and can't contain spaces or '@'.
std::string teamKey(const std::string &team, const std::string &nick);

// Picks the hat for a worm: per worm → team → player rule → what others sent → easter egg → default. Names are UTF-8. `owner` is the
// nickname of the player the team belongs to in an online game ("" offline, in replays, CPU teams).
const Hat *hatFor(const std::string &team, const std::string &worm, const std::string &owner = "");

// W:A stores names in its own 8-bit charset (Windows-1252 + Cyrillic/Hungarian/Turkish) → UTF-8.
std::string toUtf8(const std::string &waName);
// … and back, for lines printed into the game's chats (unknown characters → '?', dashes → '-').
std::string fromUtf8(const std::string &utf8);

}  // namespace wkhat
