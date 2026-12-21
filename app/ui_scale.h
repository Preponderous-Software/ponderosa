// Where Ponderosa's HUD panels go, for any window from a phone-sized sliver to a 4K screen. Pure (numbers in,
// rectangles out), so tested without a GPU. Text size, rectangles and wrapping are streetkit's (app/ui_metrics.h).
//
// Panels that would run into each other give way: the status panel hides while the help covers its place, and text is
// cut or wrapped to what fits rather than drawn off the window.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

#include "ponderosa.h"
#include "streetkit/app/ui_metrics.h"

namespace ponderosa {

// The corner minimap's side in pixels: a quarter of the smaller side in whole cells of 4, held to 120 to 220 at scale 1
// and growing with the text.
inline float minimapSide(int width, int height, float scale) {
    return std::clamp(std::floor(static_cast<float>(std::min(width, height)) * 0.25f / 4) * 4, 120.0f * scale, 220.0f * scale);
}

// What the HUD has to place, as the viewer knows it this frame.
struct HudWants {
    bool status = false, help = false, minimap = false, walk = false;
    size_t statusCols = 24, statusRows = 7;  // the status panel's text
    size_t helpCols = 33, helpRows = 20;     // the help page's text
    size_t walkChars = 0;                    // the longest of the guided walk's two lines
    size_t hintChars = 0;                    // "Click to look around..." (0: none)
    std::string note, problem;               // the passing message, and the unreadable-tile report (two lines)
};

// Where each panel goes. A panel with no size is not drawn.
struct HudLayout {
    UiMetrics m;
    UiMetrics helpMetrics;  // the help is drawn smaller than the rest where it would not fit the window
    Rect status, walk, help, minimap, hint, note, problem;
    size_t walkCols = 0, hintCols = 0;  // characters a line of each may have
    std::string noteShown, problemShown;  // the message and the report, wrapped to the room there is
};

inline HudLayout hudLayout(int width, int height, float scale, const HudWants& want) {
    HudLayout l;
    const float W = static_cast<float>(width), H = static_cast<float>(height);
    l.m = uiMetrics(scale);
    const UiMetrics& m = l.m;
    const float margin = m.pad;
    // The help: as large as the text wants, but shrunk until it fits, so a short window shows the whole page.
    {
        const float wantW = static_cast<float>(want.helpCols) * 16 + 16, wantH = static_cast<float>(want.helpRows) * 22 + 10;
        const float fit = std::min({scale, (W - 3 * margin) / wantW, (H - 2 * margin) / wantH});
        float f = std::max(0.3f, fit);
        l.helpMetrics = uiMetrics(f);
        // The metrics are whole pixels, so the page can come out a little taller or wider than the fit: step down until it fits.
        while (f > 0.3f && (l.helpMetrics.boxHeight(want.helpRows) > H - 2 * margin || l.helpMetrics.boxWidth(want.helpCols) > W - 3 * margin)) l.helpMetrics = uiMetrics(f -= 0.02f);
        if (want.help) l.help = {W - margin - l.helpMetrics.boxWidth(want.helpCols), margin, l.helpMetrics.boxWidth(want.helpCols), l.helpMetrics.boxHeight(want.helpRows)};
    }
    // The minimap, bottom right. The help takes its place while it is open: its tall page would run down to it.
    if (want.minimap && !want.help) {
        const float side = minimapSide(width, height, scale), gap = 10 * scale;
        l.minimap = {W - side - gap, H - side - gap, side, side};
    }
    const Rect& right = l.help;  // what takes the top right corner
    if (want.status) {
        const Rect s = {margin, margin, m.boxWidth(want.statusCols), m.boxHeight(want.statusRows)};
        if (!overlaps(s, right) && s.right() <= W) l.status = s;
    }
    float leftBottom = l.status.empty() ? margin : l.status.bottom();
    if (want.walk) {
        const float top = l.status.empty() ? margin : l.status.bottom() + margin;
        const float room = (right.empty() || top >= right.bottom() ? W - margin : right.x - margin) - margin;
        l.walkCols = m.cols(room);
        const size_t chars = std::min(want.walkChars, l.walkCols);
        const Rect r = {margin, top, m.boxWidth(chars), m.boxHeight(2)};
        if (r.right() <= W - margin && (right.empty() || !overlaps(r, right)) && !overlaps(r, l.minimap)) {
            l.walk = r;
            leftBottom = std::max(leftBottom, r.bottom());
        }
    }
    // The hint under what is on the left, across the room left of whatever is at the right, or under that when there is
    // too little room (a big help panel in a small window); dropped when there is no room below either.
    if (want.hintChars > 0) {
        float top = leftBottom + margin;
        float room = (right.empty() || top >= right.bottom() ? W - margin : right.x - margin) - margin;
        if (m.cols(room) < 24 && !right.empty()) {
            top = std::max(top, right.bottom() + margin);
            room = W - 2 * margin;
        }
        const size_t cols = m.cols(room);
        const size_t chars = std::min(want.hintChars, cols);
        const size_t rows = (want.hintChars + cols - 1) / cols;
        const Rect r = {margin + (room - static_cast<float>(chars) * m.glyph) / 2, top, static_cast<float>(chars) * m.glyph, static_cast<float>(rows) * m.lineGap};
        if (r.bottom() <= H - margin) {
            l.hint = r;
            l.hintCols = cols;
        }
    }
    // The message and the report, centred along the bottom, beside the minimap (or the help) and not under it: wrapped to
    // the room there is.
    const float side = l.minimap.empty() ? 0 : l.minimap.w + 10 * scale;
    const float x0 = margin, x1 = l.help.empty() ? W - margin : l.help.x - margin;
    const float roomW = std::max(m.glyph, (x1 - x0) - 2 * side);
    const size_t cols = m.cols(roomW);
    float bottom = H - std::round(34 * scale);
    auto place = [&](const std::string& text, std::string& shown, Rect& box) {
        if (text.empty()) return;
        shown = wrapText(text, cols);
        const float w = static_cast<float>(longestLine(shown)) * m.glyph, h = static_cast<float>(lineCount(shown)) * m.lineGap;
        box = {x0 + side + (roomW - w) / 2, bottom - h, w, h};
        bottom = box.y - margin;
    };
    place(want.note, l.noteShown, l.note);
    place(want.problem, l.problemShown, l.problem);
    // The messages win over what the player can do without: the hint, the guided walk's panel and the status panel go if
    // a message or the report would be under them.
    for (Rect* r : {&l.hint, &l.walk, &l.status})
        if (overlaps(*r, l.note) || overlaps(*r, l.problem)) *r = {};
    return l;
}

}  // namespace ponderosa
