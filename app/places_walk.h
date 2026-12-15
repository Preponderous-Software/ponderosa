// The Places panel (G) and the guided walk (T): where the landmarks are listed on screen, which row a click lands on,
// which landmark a number key means, and the walk that visits them one after another with how far to the next and which
// way. Pure: tested without a GPU. Landmarks here are a name and a kind only, so nothing below describes a place.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "landmarks.h"
#include "ui_scale.h"

namespace ponderosa {

// Within this many metres (on the ground plane, so it works flying too) a landmark has been reached.
constexpr double kPlaceReach = 25.0;

inline double placeDistance(const Landmark& m, double east, double north) { return std::hypot(m.east - east, m.north - north); }

// The visiting order: from (east, north), always the nearest landmark not yet visited. Ties go to the earlier row of the
// file. A walk through a city this size is then a tour and not a zigzag across it. Returns indices into `places`.
inline std::vector<size_t> walkOrder(const std::vector<Landmark>& places, double east, double north) {
    std::vector<size_t> order;
    std::vector<bool> used(places.size(), false);
    for (size_t step = 0; step < places.size(); ++step) {
        size_t best = places.size();
        double bestDistance = 0;
        for (size_t i = 0; i < places.size(); ++i) {
            if (used[i]) continue;
            const double d = placeDistance(places[i], east, north);
            if (best == places.size() || d < bestDistance) {
                best = i;
                bestDistance = d;
            }
        }
        used[best] = true;
        order.push_back(best);
        east = places[best].east;
        north = places[best].north;
    }
    return order;
}

class GuidedWalk {
public:
    bool active() const { return active_; }
    size_t position() const { return position_; }  // how many stops are done
    size_t count() const { return order_.size(); }
    // The landmark (an index into the places given to start) the walk is heading for. Only while active.
    size_t next() const { return order_[position_]; }

    // Begins at the nearest landmark to (east, north). False when there are none.
    bool start(const std::vector<Landmark>& places, double east, double north) {
        order_ = walkOrder(places, east, north);
        position_ = 0;
        active_ = !order_.empty();
        return active_;
    }
    void stop() { active_ = false; }

    // Gives up on the landmark in front. False, with the walk over, when it was the last.
    bool skip() {
        if (!active_) return false;
        if (++position_ >= order_.size()) {
            active_ = false;
            return false;
        }
        return true;
    }

    // Called as the player moves: the landmark just reached (within kPlaceReach), after which the walk moves on, or ends
    // when it was the last. -1 otherwise.
    int update(const std::vector<Landmark>& places, double east, double north) {
        if (!active_ || position_ >= order_.size() || order_[position_] >= places.size()) return -1;
        const size_t here = order_[position_];
        if (placeDistance(places[here], east, north) > kPlaceReach) return -1;
        skip();
        return static_cast<int>(here);
    }

private:
    bool active_ = false;
    size_t position_ = 0;
    std::vector<size_t> order_;
};

// Degrees to turn from facing `yawDeg` (0 north, 90 east) to face the spot, 0 to 360: 0 straight ahead, 90 to the right.
inline float turnToFace(float yawDeg, double fromEast, double fromNorth, double toEast, double toNorth) {
    const double bearing = std::atan2(toEast - fromEast, toNorth - fromNorth) * 180.0 / 3.14159265358979;
    return static_cast<float>(std::fmod(bearing - static_cast<double>(yawDeg) + 720.0, 360.0));
}

// Eight ways round, each 45 degrees wide and centred on its direction.
inline const char* sideWord(float turnDeg) {
    static const char* const words[] = {"ahead", "ahead-right", "to your right", "behind-right", "behind you", "behind-left", "to your left", "ahead-left"};
    const int sector = static_cast<int>(std::floor((std::fmod(turnDeg, 360.0f) + 360.0f) / 45.0f + 0.5f)) % 8;
    return words[sector];
}

// "Next: Library Park, 240 m ahead-left": to the nearest ten metres, or kilometres from a thousand.
inline std::string nextText(const std::string& name, double metres, float turnDeg) {
    char distance[24];
    if (metres >= 1000) std::snprintf(distance, sizeof distance, "%.1f km", metres / 1000.0);
    else std::snprintf(distance, sizeof distance, "%d m", static_cast<int>(std::lround(metres / 10.0)) * 10);
    return "Next: " + name + ", " + distance + " " + sideWord(turnDeg);
}

struct PlacesPanel {
    float x = 0, y = 0, w = 0, h = 0;  // the backing rectangle
    float glyph = 16, rowHeight = 22;
    float rowsTop = 0;                 // where the first landmark's row starts
    float kindTop = 0;                 // where the highlighted landmark's kind is written
    size_t columns = 0;                // characters across the text
    size_t count = 0;
};

// `scale` is the text scale (0 follows the window). The text shrinks, to 8 pixels at the least, until the whole panel fits.
inline PlacesPanel placesPanel(float screenW, float screenH, size_t count, float scale = 0) {
    PlacesPanel p;
    if (!(scale > 0)) scale = autoUiScale(static_cast<int>(screenW), static_cast<int>(screenH));
    for (float glyph = std::round(16 * scale); glyph >= 8; glyph -= 1) {
        PlacesPanel q;
        q.count = count;
        q.glyph = glyph;
        q.rowHeight = q.glyph + 6;
        q.columns = static_cast<size_t>(std::clamp((screenW - 48) / q.glyph, 20.0f, 64.0f));
        q.w = static_cast<float>(q.columns) * q.glyph + 16;
        q.x = (screenW - q.w) / 2;
        q.y = 12;
        q.rowsTop = q.y + 8 + 2 * q.rowHeight;  // a title row and the row that explains T
        q.kindTop = q.rowsTop + static_cast<float>(count) * q.rowHeight + q.rowHeight / 2;
        q.h = q.kindTop + q.rowHeight + 8 - q.y;
        p = q;
        if (q.y + q.h <= screenH - 12) break;
    }
    return p;
}

// The landmark row under a screen point, or -1.
inline int placeRowAt(const PlacesPanel& p, float px, float py) {
    if (px < p.x || px >= p.x + p.w || py < p.rowsTop) return -1;
    const int row = static_cast<int>((py - p.rowsTop) / p.rowHeight);
    return row >= 0 && static_cast<size_t>(row) < p.count ? row : -1;
}

// A number key's landmark: 1 to 9, then 0 for the tenth. The keys are USB HID scancodes, where 1 to 9 are 30 to 38 and 0 is
// 39. Returns -1 for any other key, and for a number past the last landmark.
inline int placeForKey(int scancode, size_t count) {
    int index = -1;
    if (scancode >= 30 && scancode <= 38) index = scancode - 30;
    else if (scancode == 39) index = 9;
    return index >= 0 && static_cast<size_t>(index) < count ? index : -1;
}

// "1  Colorado State University": the number is the landmark's place in the list, and on the start screen.
inline std::string placeRow(size_t index, const std::string& name) {
    const std::string number = std::to_string(index + 1);
    return number + std::string(number.size() < 2 ? 3 - number.size() : 1, ' ') + name;
}

// The highlighted row after an arrow key, wrapping at both ends. `down` moves to the next row.
inline size_t placeStep(size_t selected, size_t count, bool down) {
    if (count == 0) return 0;
    return down ? (selected + 1) % count : (selected + count - 1) % count;
}

}  // namespace ponderosa
