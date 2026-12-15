// The large map opened over the game (Shift+M, or a click on the minimap), and the short window in which a second R or
// Backspace undoes the first. Pure: tested without a GPU. The map itself is drawn with start_map.h's cells.
#pragma once

#include <algorithm>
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

// SDL reports the mouse in window points and the screen is drawn in drawable pixels; on a scaled display (a 150% laptop
// screen, a Retina Mac) they differ, and a click would land short of where the cursor is. Multiply mouse positions by this.
inline float mouseScaleFor(int drawableWidth, int windowWidth) {
    return drawableWidth > 0 && windowWidth > 0 ? static_cast<float>(drawableWidth) / static_cast<float>(windowWidth) : 1.0f;
}

struct MapPlace {
    std::string name;
    double east = 0, north = 0;  // UTM metres
};

// The whole city, as large as the window allows, below a line of title and above a line of hints. The margins are
// small on purpose: the map is the point of the screen.
inline MapView bigMapView(int width, int height, const WorldBox& box, float scale = 1) {
    const float top = std::round(36 * scale), bottom = std::round(36 * scale), side = std::round(10 * scale);
    return fitMap(side, top, std::max(1.0f, static_cast<float>(width) - 2 * side), std::max(1.0f, static_cast<float>(height) - top - bottom),
                  box.west, box.north, box.spanEast, box.spanNorth);
}

// Where the large map and the list of numbered names beside it go. The list is dropped in a window too narrow for both,
// and the name under the mouse is shown on the map instead.
struct BigMapLayout {
    float x = 0, y = 0, w = 1, h = 1;  // the area the map may fill
    bool legend = false;
    float legendX = 0, legendY = 0, legendW = 0, legendH = 0;
    float legendGlyph = 8, legendGap = 12;
    int legendChars() const { return static_cast<int>((legendW - 16) / legendGlyph); }
    int legendRows() const { return std::max(1, static_cast<int>((legendH - 8) / legendGap)); }
};
inline BigMapLayout bigMapLayout(int width, int height, size_t longestName, float scale = 1) {
    BigMapLayout l;
    const float W = static_cast<float>(width), H = static_cast<float>(height), side = std::round(10 * scale), top = std::round(36 * scale), bottom = std::round(36 * scale);
    l.legendGlyph = std::max(8.0f, std::round((W >= 1100 ? 12.0f : 8.0f) * scale));
    l.legendGap = l.legendGlyph + std::round(6 * scale);
    const float want = (static_cast<float>(longestName) + 4) * l.legendGlyph + 16;
    l.legend = W >= 640;
    if (l.legend) {
        l.legendW = std::min(want, W * 0.36f);
        l.legendX = W - side - l.legendW;
        l.legendY = top;
        l.legendH = std::max(1.0f, H - top - bottom);
    }
    l.x = side;
    l.y = top;
    l.w = std::max(1.0f, (l.legend ? l.legendX - side : W - side) - l.x);
    l.h = std::max(1.0f, H - top - bottom);
    return l;
}

// Zoom and pan of the large map: a magnification of the fitted map (1 is the whole city) and the world point at the
// middle of the area. Wheel zoom keeps the point under the cursor where it is, as every map people know does.
constexpr double kMaxMapZoom = 40;
struct BigMapCamera {
    double zoom = 1, east = 0, north = 0;
};

// The scale (pixels a metre) at a zoom of 1, and the map's view for this camera: the city's rectangle clipped to the
// area, so a zoomed map never shows the black outside the city.
inline float bigMapBaseScale(const BigMapLayout& l, const WorldBox& box) {
    return fitMap(l.x, l.y, l.w, l.h, box.west, box.north, box.spanEast, box.spanNorth).scale;
}
inline void clampCamera(BigMapCamera& c, const BigMapLayout& l, const WorldBox& box) {
    c.zoom = std::clamp(c.zoom, 1.0, kMaxMapZoom);
    const double scale = static_cast<double>(bigMapBaseScale(l, box)) * c.zoom;
    const double halfE = l.w / 2 / scale, halfN = l.h / 2 / scale;
    // Centred when the whole city fits across that way, else kept so the area stays full of city.
    if (box.spanEast <= 2 * halfE) c.east = box.west + box.spanEast / 2;
    else c.east = std::clamp(c.east, box.west + halfE, box.west + box.spanEast - halfE);
    if (box.spanNorth <= 2 * halfN) c.north = box.north - box.spanNorth / 2;
    else c.north = std::clamp(c.north, box.north - box.spanNorth + halfN, box.north - halfN);
}
inline MapView cameraView(const BigMapCamera& c, const BigMapLayout& l, const WorldBox& box) {
    const float scale = bigMapBaseScale(l, box) * static_cast<float>(c.zoom);
    const float originX = l.x + l.w / 2 - static_cast<float>((c.east - box.west) * scale);
    const float originY = l.y + l.h / 2 - static_cast<float>((box.north - c.north) * scale);
    const float x0 = std::max(l.x, originX), x1 = std::min(l.x + l.w, originX + static_cast<float>(box.spanEast * scale));
    const float y0 = std::max(l.y, originY), y1 = std::min(l.y + l.h, originY + static_cast<float>(box.spanNorth * scale));
    MapView v;
    v.x = x0;
    v.y = y0;
    v.w = std::max(0.0f, x1 - x0);
    v.h = std::max(0.0f, y1 - y0);
    v.scale = scale;
    v.west = box.west + static_cast<double>(x0 - originX) / scale;
    v.north = box.north - static_cast<double>(y0 - originY) / scale;
    return v;
}
// Zoom by `factor` about the pixel (px, py): the world point under it stays under it (unless the edge of the city stops it).
inline void zoomCameraAt(BigMapCamera& c, const BigMapLayout& l, const WorldBox& box, float px, float py, double factor) {
    clampCamera(c, l, box);
    const MapView before = cameraView(c, l, box);
    const double east = before.toEast(px), north = before.toNorth(py);
    c.zoom = std::clamp(c.zoom * factor, 1.0, kMaxMapZoom);
    const double scale = static_cast<double>(bigMapBaseScale(l, box)) * c.zoom;
    c.east = east - (px - (l.x + l.w / 2)) / scale;
    c.north = north + (py - (l.y + l.h / 2)) / scale;
    clampCamera(c, l, box);
}
// Drag the map by this many pixels, as if it were held under the cursor.
inline void panCamera(BigMapCamera& c, const BigMapLayout& l, const WorldBox& box, float dx, float dy) {
    const double scale = static_cast<double>(bigMapBaseScale(l, box)) * c.zoom;
    c.east -= dx / scale;
    c.north += dy / scale;
    clampCamera(c, l, box);
}

// Numbers for pins that crowd each other: each label is a w x h box that must not cover another label or any pin, and
// stays inside the bounds. It sits beside its pin when it can and is moved outward (and joined to its pin by a line)
// when that spot is taken. `pins` are the pin centres; all are laid out in order, the first getting the best spots.
struct LabelPin {
    float x, y, w, h;  // the pin's centre, and the size of its label
};
struct LabelSpot {
    float x = 0, y = 0;   // the label's top-left corner
    bool leader = false;  // moved away from its pin: join them with a line
};
inline bool boxesOverlap(float ax, float ay, float aw, float ah, float bx, float by, float bw, float bh) {
    return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}
inline std::vector<LabelSpot> layoutLabels(const std::vector<LabelPin>& pins, float bx, float by, float bw, float bh, float pinHalf = 8) {
    std::vector<LabelSpot> out(pins.size());
    const float radii[] = {0, 10, 22, 38, 58, 84, 120};
    const float angles[] = {-40, 0, 40, -90, 90, -140, 180, 140};  // degrees, 0 to the right, up the screen first
    auto free = [&](size_t i, float x, float y) {
        const LabelPin& p = pins[i];
        if (x < bx || y < by || x + p.w > bx + bw || y + p.h > by + bh) return false;
        for (size_t j = 0; j < pins.size(); ++j) {
            if (boxesOverlap(x, y, p.w, p.h, pins[j].x - pinHalf, pins[j].y - pinHalf, 2 * pinHalf, 2 * pinHalf)) return false;
            if (j < i && boxesOverlap(x - 1, y - 1, p.w + 2, p.h + 2, out[j].x, out[j].y, pins[j].w, pins[j].h)) return false;
        }
        return true;
    };
    for (size_t i = 0; i < pins.size(); ++i) {
        const LabelPin& p = pins[i];
        bool placed = false;
        for (size_t r = 0; r < sizeof radii / sizeof radii[0] && !placed; ++r) {
            for (float deg : angles) {
                const float a = deg * 3.14159265f / 180.0f, c = std::cos(a), s = std::sin(a);
                // The label's centre is out along the angle, far enough that its box clears the pin.
                const float reach = pinHalf + 1 + radii[r];
                const float cx = p.x + c * (reach + p.w / 2), cy = p.y + s * (reach + p.h / 2);
                const float x = cx - p.w / 2, y = cy - p.h / 2;
                if (!free(i, x, y)) continue;
                out[i] = {x, y, r > 1};
                placed = true;
                break;
            }
        }
        if (!placed) out[i] = {p.x + pinHalf + 1, p.y - pinHalf - p.h, true};  // nowhere clear: the plain spot, with a line
    }
    return out;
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

// The row of the list beside the map under the pixel, or -1. Rows start 8 pixels below the list's top.
inline int legendRowAt(const BigMapLayout& l, size_t rows, float px, float py) {
    if (!l.legend || px < l.legendX || px >= l.legendX + l.legendW || py < l.legendY + 8) return -1;
    const int row = static_cast<int>(std::floor((py - l.legendY - 8) / l.legendGap));
    return row >= 0 && static_cast<size_t>(row) < rows && row < l.legendRows() ? row : -1;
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
