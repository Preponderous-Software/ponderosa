// What the player can change while playing. Pure: tested without a GPU.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "ponderosa.h"
#include "ui_scale.h"

namespace ponderosa {

constexpr float kMinFlySpeed = 5.0f, kMaxFlySpeed = 800.0f;    // metres a second
constexpr float kMinWalkSpeed = 0.7f, kMaxWalkSpeed = 14.0f;
constexpr float kMinSensitivity = 0.03f, kMaxSensitivity = 0.6f;   // degrees a pixel of mouse movement
constexpr float kMinFov = 40.0f, kMaxFov = 110.0f, kFovStep = 5.0f;  // vertical, in degrees
constexpr float kSpeedNotch = 1.25f;                           // one wheel notch
constexpr float kMinViewRadius = 200.0f, kMaxViewRadius = 1500.0f, kViewRadiusStep = 100.0f;  // 1500 m fits the tile budget

// A notch multiplies, so it feels the same at a stroll as at full speed.
inline float stepSpeed(float speed, int notches, float lowest, float highest) {
    return std::clamp(speed * std::pow(kSpeedNotch, static_cast<float>(notches)), lowest, highest);
}

inline float stepViewRadius(float radius, int steps) {
    const float snapped = std::round(radius / kViewRadiusStep) + static_cast<float>(steps);
    return std::clamp(snapped * kViewRadiusStep, kMinViewRadius, kMaxViewRadius);
}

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
struct Settings {
    float flySpeed = 20, walkSpeed = 1.4f, viewRadius = 700, sensitivity = 0.15f, fov = 70;
    bool panel = true, invertLook = false, minimap = true;
    // Where the last run ended: metres east and north of the map's start point, and the view. hasSpot is false for a
    // file that has none, and then the viewer starts where it always did.
    bool hasSpot = false, spotFlying = false;
    float spotEast = 0, spotNorth = 0, spotYaw = 40, spotPitch = 0, spotAltitude = 60;
    std::vector<Bookmark> bookmarks = {};  // in number order
    float uiScale = 0;  // text and panel size: 0 follows the window, else 0.75 to 2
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
    std::istringstream lines(text);
    std::string name;
    float value;
    bool haveEast = false, haveNorth = false;
    struct Mark { bool east = false, north = false; Bookmark b; };
    Mark marks[kMaxBookmarks + 1];
    while (lines >> name) {
        if (!(lines >> value)) {
            lines.clear();
            lines.ignore(1000, '\n');
            continue;
        }
        if (!std::isfinite(value)) continue;
        if (name == "last_east") { s.spotEast = std::clamp(value, -kMaxSpotOffset, kMaxSpotOffset); haveEast = true; continue; }
        if (name == "last_north") { s.spotNorth = std::clamp(value, -kMaxSpotOffset, kMaxSpotOffset); haveNorth = true; continue; }
        std::string part;
        if (const int n = parseMarkName(name, part)) {  // bookmarks: held like the last spot, and whole or not at all
            Mark& m = marks[n];
            m.b.number = n;
            if (part == "east") { m.b.east = std::clamp(value, -kMaxSpotOffset, kMaxSpotOffset); m.east = true; }
            else if (part == "north") { m.b.north = std::clamp(value, -kMaxSpotOffset, kMaxSpotOffset); m.north = true; }
            else if (part == "yaw") m.b.yaw = ponderosa::wrapDegrees(value);
            continue;
        }
        if (name == "fly_speed") s.flySpeed = std::clamp(value, kMinFlySpeed, kMaxFlySpeed);
        else if (name == "walk_speed") s.walkSpeed = std::clamp(value, kMinWalkSpeed, kMaxWalkSpeed);
        else if (name == "view_radius") s.viewRadius = std::clamp(value, kMinViewRadius, kMaxViewRadius);
        else if (name == "sensitivity") s.sensitivity = std::clamp(value, kMinSensitivity, kMaxSensitivity);
        else if (name == "fov") s.fov = std::clamp(value, kMinFov, kMaxFov);
        else if (name == "panel") s.panel = value != 0;
        else if (name == "invert_look") s.invertLook = value != 0;
        else if (name == "minimap") s.minimap = value != 0;
        else if (name == "ui_scale") s.uiScale = value <= 0 ? 0.0f : std::clamp(value, kMinUiScale, kMaxUiScale);
        else if (name == "last_yaw") s.spotYaw = ponderosa::wrapDegrees(value);
        else if (name == "last_pitch") s.spotPitch = std::clamp(value, -89.0f, 89.0f);
        else if (name == "last_flying") s.spotFlying = value != 0;
        else if (name == "last_altitude") s.spotAltitude = std::clamp(value, 1.0f, 400.0f);
    }
    s.hasSpot = haveEast && haveNorth;  // half a position is no position
    for (const Mark& m : marks) {
        if (m.east && m.north) s.bookmarks.push_back(m.b);
    }
    return s;
}

inline std::string formatSettings(const Settings& s) {
    char text[440];
    std::snprintf(text, sizeof text, "fly_speed %.2f\nwalk_speed %.2f\nview_radius %.0f\nsensitivity %.3f\nfov %.0f\npanel %d\ninvert_look %d\nminimap %d\nui_scale %.2f\n",
                  static_cast<double>(s.flySpeed), static_cast<double>(s.walkSpeed), static_cast<double>(s.viewRadius),
                  static_cast<double>(s.sensitivity), static_cast<double>(s.fov), s.panel ? 1 : 0, s.invertLook ? 1 : 0, s.minimap ? 1 : 0, static_cast<double>(s.uiScale));
    std::string out = text;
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

// Seconds of movement a frame gets. Long enough to keep the speed honest at 4 frames a second, and short enough
// that a stall loading tiles cannot throw the player across the map.
inline float frameStep(float elapsed) { return std::min(elapsed, 0.25f); }

inline float stepFov(float fov, int steps) {
    return std::clamp(fov + static_cast<float>(steps) * kFovStep, kMinFov, kMaxFov);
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

// Yaw 0 faces north, 90 east.
inline const char* compass(float yawDeg) {
    static const char* const names[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    const float turns = yawDeg / 45.0f + 0.5f;
    return names[static_cast<int>(std::floor(turns)) & 7];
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
