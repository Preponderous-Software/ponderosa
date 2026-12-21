// What the player can change while playing. Pure: tested without a GPU.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "ponderosa.h"
#include "streetkit/app/view_settings.h"

namespace ponderosa {

constexpr const char* kHelpText =
    "WASD       move\n"
    "mouse      look (arrows too)\n"
    "Shift      go four times faster\n"
    "wheel PgUp PgDn  slower / faster\n"
    "- =        shorter / longer view\n"
    ", .        mouse sensitivity\n"
    "9 0        field of view\n"
    "I Z        invert mouse / zoom\n"
    "Space      jump (flying: up)\n"
    "F          fly / land\n"
    "E Q Ctrl   fly up / down\n"
    "1-4 [ ]    time of day\n"
    "R          to start (again: undo)\n"
    "N          start screen\n"
    "P B        screenshot / bookmark\n"
    "/ K        streets / bookmarks\n"
    "M          map (Shift: large map)\n"
    "Tab        status panel on / off\n"
    "Backspace  reset (again to undo)\n"
    "G T        places / guided walk\n"
    "H          hide this help\n"
    "Esc        free mouse (2x: quit)\n"
    "Pad sticks  move / look\n"
    "Pad A Y X  jump / fly / places\n"
    "Pad Start Back  help / large map";

// A spot the player saved with B: metres east and north of the map's start point (as the last spot is), and the way
// they faced. The number is its name ("Bookmark 3") and its place in the file.
struct Bookmark {
    int number = 0;
    float east = 0, north = 0, yaw = 0;
};
constexpr int kMaxBookmarks = 20;

// The lowest number from 1 to kMaxBookmarks not yet taken, or 0 when all are.
inline int freeBookmarkNumber(const std::vector<Bookmark>& marks) {
    for (int n = 1; n <= kMaxBookmarks; ++n) {
        if (std::none_of(marks.begin(), marks.end(), [n](const Bookmark& b) { return b.number == n; })) return n;
    }
    return 0;
}

// What is kept from one run to the next.
struct Settings : ViewSettings {
    bool minimap = true;
    // Where the last run ended: metres east and north of the map's start point, and the view. hasSpot is false for a
    // file that has none, and then the viewer starts where it always did.
    bool hasSpot = false, spotFlying = false;
    float spotEast = 0, spotNorth = 0, spotYaw = 40, spotPitch = 0, spotAltitude = 60;
    std::vector<Bookmark> bookmarks = {};  // in number order
};

constexpr float kMaxSpotOffset = 200000.0f;  // metres: far past any map, so a typo cannot overflow later sums

// "mark3_east" and the like: the number and the part, or number 0 for any other name.
inline int parseMarkName(const std::string& name, std::string& part) {
    if (name.compare(0, 4, "mark") != 0) return 0;
    size_t i = 4;
    int n = 0;
    while (i < name.size() && name[i] >= '0' && name[i] <= '9' && n <= kMaxBookmarks) n = n * 10 + (name[i++] - '0');
    if (i == 4 || i >= name.size() || name[i] != '_' || n < 1 || n > kMaxBookmarks) return 0;
    part = name.substr(i + 1);
    return n;
}

// One "name value" a line. Anything unknown or unreadable keeps its default, and values are held to their ranges, so
// a hand-edited or older file cannot leave the viewer in a bad state.
inline Settings parseSettings(const std::string& text) {
    Settings s;
    bool haveEast = false, haveNorth = false;
    struct Mark { bool east = false, north = false; Bookmark b; };
    Mark marks[kMaxBookmarks + 1];
    readSettingValues(text, [&](const std::string& name, float value) {
        if (applyViewSetting(s, name, value)) return;
        if (name == "last_east") { s.spotEast = std::clamp(value, -kMaxSpotOffset, kMaxSpotOffset); haveEast = true; return; }
        if (name == "last_north") { s.spotNorth = std::clamp(value, -kMaxSpotOffset, kMaxSpotOffset); haveNorth = true; return; }
        std::string part;
        if (const int n = parseMarkName(name, part)) {  // bookmarks: held like the last spot, and whole or not at all
            Mark& m = marks[n];
            m.b.number = n;
            if (part == "east") { m.b.east = std::clamp(value, -kMaxSpotOffset, kMaxSpotOffset); m.east = true; }
            else if (part == "north") { m.b.north = std::clamp(value, -kMaxSpotOffset, kMaxSpotOffset); m.north = true; }
            else if (part == "yaw") m.b.yaw = wrapDegrees(value);
            return;
        }
        if (name == "minimap") s.minimap = value != 0;
        else if (name == "last_yaw") s.spotYaw = wrapDegrees(value);
        else if (name == "last_pitch") s.spotPitch = std::clamp(value, -89.0f, 89.0f);
        else if (name == "last_flying") s.spotFlying = value != 0;
        else if (name == "last_altitude") s.spotAltitude = std::clamp(value, 1.0f, 400.0f);
    });
    s.hasSpot = haveEast && haveNorth;  // half a position is no position
    for (const Mark& m : marks) {
        if (m.east && m.north) s.bookmarks.push_back(m.b);
    }
    return s;
}

inline std::string formatSettings(const Settings& s) {
    char text[200];
    std::string out = formatViewSettings(s);
    out += s.minimap ? "minimap 1\n" : "minimap 0\n";
    if (s.hasSpot) {
        std::snprintf(text, sizeof text, "last_east %.1f\nlast_north %.1f\nlast_yaw %.1f\nlast_pitch %.1f\nlast_flying %d\nlast_altitude %.0f\n",
                      static_cast<double>(s.spotEast), static_cast<double>(s.spotNorth), static_cast<double>(s.spotYaw),
                      static_cast<double>(s.spotPitch), s.spotFlying ? 1 : 0, static_cast<double>(s.spotAltitude));
        out += text;
    }
    for (const Bookmark& b : s.bookmarks) {
        if (b.number < 1 || b.number > kMaxBookmarks) continue;
        std::snprintf(text, sizeof text, "mark%d_east %.1f\nmark%d_north %.1f\nmark%d_yaw %.1f\n", b.number, static_cast<double>(b.east),
                      b.number, static_cast<double>(b.north), b.number, static_cast<double>(b.yaw));
        out += text;
    }
    return out;
}

// Keys 1 to 4 jump to a time of day. Fractions of the day: 0 is midnight and 0.5 noon.
struct TimePreset {
    const char* name;
    float fraction;
};
inline TimePreset timePreset(int key) {
    static const TimePreset presets[] = {{"Dawn", 0.27f}, {"Noon", 0.5f}, {"Dusk", 0.73f}, {"Night", 0.0f}};
    return presets[std::clamp(key, 1, 4) - 1];
}

struct HudState {
    bool flying;
    float speed, viewRadius, height, yawDeg, fps;
    int tiles, loading;
    float dayFraction;  // 0 midnight, 0.5 noon
    int unreadable = 0;  // tiles that could not be read: they are not coming, so they are not "loading"
};

// The status panel: what mode you are in and what your settings are, one line each.
inline std::string hudText(const HudState& s) {
    char more[24] = "";
    if (s.loading > 0) std::snprintf(more, sizeof more, " +%d loading", s.loading);
    else if (s.unreadable > 0) std::snprintf(more, sizeof more, " %d unreadable", s.unreadable);
    const int minutes = static_cast<int>(s.dayFraction * 1440.0f) % 1440;
    char text[220];
    std::snprintf(text, sizeof text, "%s  %.*f m/s\nheight  %.0f m\nview    %.0f m\nfacing  %s\nclock   %02d:%02d\ntiles   %d%s\n%.0f fps  H help",
                  s.flying ? "flying" : "on foot", s.speed < 10 ? 1 : 0, static_cast<double>(s.speed), static_cast<double>(s.height),
                  static_cast<double>(s.viewRadius), compass(s.yawDeg), minutes / 60, minutes % 60, s.tiles, more, static_cast<double>(s.fps));
    return text;
}

}  // namespace ponderosa
