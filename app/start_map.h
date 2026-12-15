// The 2D map behind the start screen (and later the minimap): where the city lands on the screen, and the coloured
// cells it is drawn with. Pure: tested without a GPU.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "tile.h"
#include "ui_scale.h"

namespace ponderosa {

// A rectangle of the screen showing a rectangle of the world, north up. World positions are UTM metres.
struct MapView {
    float x = 0, y = 0, w = 0, h = 0;  // pixels
    double west = 0, north = 0;        // the world position of the rectangle's top-left corner
    float scale = 1;                   // pixels a metre
    float toX(double east) const { return x + static_cast<float>((east - west) * scale); }
    float toY(double northing) const { return y + static_cast<float>((north - northing) * scale); }
    double toEast(float px) const { return west + (px - x) / scale; }
    double toNorth(float py) const { return north - (py - y) / scale; }
    bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};

// The world rectangle (its top-left corner and its size) fitted into the screen rectangle, centred, whole.
inline MapView fitMap(float x, float y, float w, float h, double west, double north, double spanEast, double spanNorth) {
    MapView v;
    const double scale = std::max(1e-9, std::min(w / std::max(1.0, spanEast), h / std::max(1.0, spanNorth)));
    v.scale = static_cast<float>(scale);
    v.w = static_cast<float>(spanEast * scale);
    v.h = static_cast<float>(spanNorth * scale);
    v.x = x + (w - v.w) / 2;
    v.y = y + (h - v.h) / 2;
    v.west = west;
    v.north = north;
    return v;
}

// The area an overview covers, as (west, north, span east, span north).
struct WorldBox {
    double west = 0, north = 0, spanEast = 0, spanNorth = 0;
};
inline WorldBox overviewBox(const streetkit::Overview& o) {
    return {o.east, o.north, o.cell * std::max(0, o.cols - 1), o.cell * std::max(0, o.rows - 1)};
}

struct MapCell {
    float x, y, w, h;
    uint8_t r, g, b;  // sRGB
};

// The overview's colours as cells `cell` pixels square (the last row and column may be cut short at the edge of the
// map), each the average of the samples under it, with equal neighbours along a row joined into one wide cell. Colours
// are held to `levels` steps a channel first, so a smooth stretch of land is a few cells and not hundreds.
inline std::vector<MapCell> mapCells(const streetkit::Overview& o, const MapView& view, float cell, int levels = 32) {
    std::vector<MapCell> out;
    if (o.empty() || o.cols < 2 || o.rows < 2 || cell < 1) return out;
    const int step = std::max(1, 256 / std::max(1, levels));
    auto hold = [&](int v) { return static_cast<uint8_t>(std::min(255, v / step * step + step / 2)); };
    const float across = std::floor(view.w / cell + 0.999f), down = std::floor(view.h / cell + 0.999f);
    for (int cy = 0; cy < static_cast<int>(down); ++cy) {
        const float y0 = view.y + static_cast<float>(cy) * cell, y1 = std::min(view.y + view.h, y0 + cell);
        // Sample rows under this cell row, from the north.
        const int r0 = std::clamp(static_cast<int>(std::floor((view.toNorth(y0) - o.north) / -o.cell)), 0, o.rows - 1);
        const int r1 = std::clamp(static_cast<int>(std::ceil((view.toNorth(y1) - o.north) / -o.cell)), r0 + 1, o.rows);
        for (int cx = 0; cx < static_cast<int>(across); ++cx) {
            const float x0 = view.x + static_cast<float>(cx) * cell, x1 = std::min(view.x + view.w, x0 + cell);
            const int c0 = std::clamp(static_cast<int>(std::floor((view.toEast(x0) - o.east) / o.cell)), 0, o.cols - 1);
            const int c1 = std::clamp(static_cast<int>(std::ceil((view.toEast(x1) - o.east) / o.cell)), c0 + 1, o.cols);
            int sum[3] = {0, 0, 0}, n = 0;
            for (int r = r0; r < r1; ++r) {
                for (int c = c0; c < c1; ++c) {
                    const size_t i = (static_cast<size_t>(r) * static_cast<size_t>(o.cols) + static_cast<size_t>(c)) * 3;
                    for (int k = 0; k < 3; ++k) sum[k] += o.colors[i + static_cast<size_t>(k)];
                    ++n;
                }
            }
            if (n == 0) continue;
            const uint8_t R = hold(sum[0] / n), G = hold(sum[1] / n), B = hold(sum[2] / n);
            if (!out.empty() && out.back().y == y0 && out.back().x + out.back().w == x0 && out.back().r == R && out.back().g == G && out.back().b == B)
                out.back().w = x1 - out.back().x;
            else
                out.push_back({x0, y0, x1 - x0, y1 - y0, R, G, B});
        }
    }
    return out;
}

// Where everything on the start screen goes for a window of this size: the map, the list beside it (or, in a narrow
// window, under it), the title and the hint line. Text sizes are multiples of 4 pixels, never below 8.
struct StartLayout {
    MapView map;
    float listX = 0, listY = 0, listW = 0, listH = 0;
    float glyph = 8, gap = 12;        // list text size and the distance between its lines
    float titleGlyph = 16, titleY = 0;
    float footerGlyph = 8, footerY = 0;
    int listChars() const { return static_cast<int>((listW - 16) / glyph); }
    int listRows() const { return std::max(1, static_cast<int>(listH / gap)); }
};

inline StartLayout startLayout(int width, int height, const WorldBox& box) {
    StartLayout l;
    const float W = static_cast<float>(width), H = static_cast<float>(height), m = 10;
    l.glyph = W >= 1700 ? 16.0f : W >= 1100 ? 12.0f : 8.0f;
    l.gap = l.glyph + (l.glyph >= 12 ? 6.0f : 4.0f);
    l.titleGlyph = H >= 500 ? 16.0f : 8.0f;
    l.footerGlyph = std::min(l.glyph, 12.0f);
    l.titleY = m;
    const float top = m + l.titleGlyph + 8, bottom = H - m - l.footerGlyph - 8;
    l.footerY = H - m - l.footerGlyph;
    if (W >= 600 && W >= H) {
        l.listW = 40 * l.glyph + 16;
        l.listX = W - l.listW - m;
        l.listY = top;
        l.listH = bottom - top;
        l.map = fitMap(m, top, l.listX - 2 * m, bottom - top, box.west, box.north, box.spanEast, box.spanNorth);
    } else {
        const float mapH = (bottom - top) * 0.5f;
        l.map = fitMap(m, top, W - 2 * m, mapH, box.west, box.north, box.spanEast, box.spanNorth);
        l.listX = m;
        l.listW = W - 2 * m;
        l.listY = top + mapH + m;
        l.listH = bottom - l.listY;
    }
    return l;
}

// The corner minimap: a square of this many pixels showing this many metres across, centred on the player.
constexpr float kMinimapMetres = 3000;
inline float minimapSize(int width, int height, float scale = 1) { return minimapSide(width, height, scale); }

// Where a box (x, width, y, height) drawn in the window's lower part goes so it does not run under the corner minimap:
// the same y when it is clear of the minimap, else just above it.
inline float aboveMinimap(int width, int height, float x, float boxWidth, float y, float boxHeight, float scale = 1) {
    const float size = minimapSize(width, height, scale), margin = 10 * scale;
    const float left = static_cast<float>(width) - size - margin, top = static_cast<float>(height) - size - margin;
    if (x + boxWidth <= left - 4 || y + boxHeight <= top - 4) return y;
    return top - 6 - boxHeight;
}

// The map around (east, north), as a view `size` pixels square. Its centre is held to a grid of whole cells, so the
// land does not shimmer as the player walks; the caller draws the player at their true place on it.
inline MapView minimapView(float x, float y, float size, double east, double north, float cell) {
    const float scale = size / kMinimapMetres;
    const double grid = static_cast<double>(cell / scale);
    MapView v;
    v.x = x;
    v.y = y;
    v.w = v.h = size;
    v.scale = scale;
    v.west = std::round(east / grid) * grid - kMinimapMetres / 2;
    v.north = std::round(north / grid) * grid + kMinimapMetres / 2;
    return v;
}

// A heading arrow of small squares from (cx, cy), yaw 0 up the screen and 90 to the right: a tail, a shaft and a head.
inline std::vector<MapCell> headingArrow(float cx, float cy, float yawDeg) {
    const float yaw = yawDeg * 3.14159265f / 180.0f, dx = std::sin(yaw), dy = -std::cos(yaw);
    std::vector<MapCell> out;
    out.push_back({cx - 3, cy - 3, 6, 6, 255, 40, 40});
    for (int i = 1; i <= 4; ++i) out.push_back({cx + dx * static_cast<float>(i) * 4 - 1.5f, cy + dy * static_cast<float>(i) * 4 - 1.5f, 3, 3, 255, 40, 40});
    out.push_back({cx + dx * 20 - 2.5f, cy + dy * 20 - 2.5f, 5, 5, 255, 255, 255});
    return out;
}

}  // namespace ponderosa
