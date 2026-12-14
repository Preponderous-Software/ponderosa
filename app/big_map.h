// The large map opened over the game (Shift+M, or a click on the minimap), and the short window in which a second R or
// Backspace undoes the first. Pure: tested without a GPU. The map itself is drawn with start_map.h's cells.
#pragma once

#include <cmath>
#include <string>
#include <vector>

#include "start_map.h"

namespace ponderosa {

// How long a second R or Backspace still undoes the first, in seconds.
constexpr float kUndoSeconds = 3;

// "Press again straight away to undo": armed by the first press, spent by the second, and gone after a few seconds.
struct UndoWindow {
    float left = 0;
    bool open() const { return left > 0; }
    void arm() { left = kUndoSeconds; }
    void close() { left = 0; }
    void tick(float dt) { left -= dt; }
};

struct MapPlace {
    std::string name;
    double east = 0, north = 0;  // UTM metres
};

// The whole city, as large as the window allows, below a line of title and above a line for the name under the mouse.
inline MapView bigMapView(int width, int height, const WorldBox& box) {
    const float top = 40, bottom = 80, side = 10;
    return fitMap(side, top, std::max(1.0f, static_cast<float>(width) - 2 * side), std::max(1.0f, static_cast<float>(height) - top - bottom),
                  box.west, box.north, box.spanEast, box.spanNorth);
}

// The landmark whose pin is nearest to the pixel, within `reach` pixels, or -1.
inline int placeAt(const MapView& view, const std::vector<MapPlace>& places, float px, float py, float reach = 12) {
    int best = -1;
    float bestDistance = reach;
    for (size_t i = 0; i < places.size(); ++i) {
        const float d = std::hypot(view.toX(places[i].east) - px, view.toY(places[i].north) - py);
        if (d <= bestDistance) {
            bestDistance = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// Where a click on the large map takes the player: a landmark's own spot when its pin was hit, else the spot clicked.
struct MapTarget {
    bool ok = false;
    double east = 0, north = 0;
    int place = -1;  // the landmark, or -1
};
inline MapTarget mapClick(const MapView& view, const std::vector<MapPlace>& places, float px, float py) {
    MapTarget t;
    t.place = placeAt(view, places, px, py);
    if (t.place >= 0) {
        t.ok = true;
        t.east = places[static_cast<size_t>(t.place)].east;
        t.north = places[static_cast<size_t>(t.place)].north;
    } else if (view.contains(px, py)) {
        t.ok = true;
        t.east = view.toEast(px);
        t.north = view.toNorth(py);
    }
    return t;
}

}  // namespace ponderosa
