// Text size and where the HUD's panels go, for any window from a phone-sized sliver to a 4K screen. Pure (numbers in,
// rectangles out), so tested without a GPU.
//
// The size of the text follows the window: 16 pixel text at 720 lines, smaller in a small window and larger in a big one
// (a 4K display, or a 150% laptop screen, whose drawable is large), within 0.75 to 2. The ui_scale setting (or --ui-scale)
// overrides that; 0 means "follow the window". Panels that would run into each other give way: the status panel hides
// while the help covers its place, and text is cut or wrapped to what fits rather than drawn off the window.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

namespace ponderosa {

constexpr float kMinUiScale = 0.75f, kMaxUiScale = 2.0f;

// The scale a window of this size suits: 1 at 1280x720 (and at anything that is 960 wide and 720 tall), growing with
// the smaller of the two proportions, held to 0.75 to 2.
inline float autoUiScale(int width, int height) {
    const float byHeight = static_cast<float>(height) / 720.0f, byWidth = static_cast<float>(width) / 960.0f;
    return std::clamp(std::min(byHeight, byWidth), kMinUiScale, kMaxUiScale);
}

// The scale to use: the setting held to its range, or the window's own when the setting is 0 (or not a number). Either way
// the text is never so large that the status panel and the corner map no longer fit the window side by side: a 2x setting
// in an 800x600 window gives 1.25 (down to 0.5 in a sliver, below the usual range, because a panel off the window is worse).
inline float uiScaleFor(float setting, int width, int height) {
    const float wanted = !(setting > 0) ? autoUiScale(width, height) : std::clamp(setting, kMinUiScale, kMaxUiScale);
    return std::max(0.5f, std::min({wanted, static_cast<float>(width) / 640.0f, static_cast<float>(height) / 380.0f}));
}

struct UiMetrics {
    float scale = 1, glyph = 16, lineGap = 22, small = 12, pad = 8;
    // How many characters of text fit across a box this wide, with the padding either side.
    size_t cols(float width) const { return static_cast<size_t>(std::max(1.0f, std::floor((width - 2 * pad) / glyph))); }
    float boxWidth(size_t chars) const { return static_cast<float>(chars) * glyph + 2 * pad; }
    float boxHeight(size_t rows) const { return static_cast<float>(rows) * lineGap + 10 * scale; }
};

inline UiMetrics uiMetrics(float scale) {
    UiMetrics m;
    m.scale = scale;
    m.glyph = std::round(16 * scale);
    m.lineGap = std::round(22 * scale);
    m.small = std::round(12 * scale);
    m.pad = std::round(8 * scale);
    return m;
}

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    bool empty() const { return w <= 0 || h <= 0; }
};

inline bool overlaps(const Rect& a, const Rect& b) {
    return !a.empty() && !b.empty() && a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}

// Text cut to `cols` characters, ending in "~" when it was cut.
inline std::string fitText(const std::string& text, size_t cols) {
    if (text.size() <= cols) return text;
    return cols < 2 ? text.substr(0, cols) : text.substr(0, cols - 1) + "~";
}

// The longest line of a text, in characters.
inline size_t longestLine(const std::string& text) {
    size_t best = 0, run = 0;
    for (char c : text) {
        if (c == '\n') run = 0;
        else best = std::max(best, ++run);
    }
    return best;
}

// Text broken at spaces into lines of at most `cols` characters (a longer word is cut). Lines are joined with '\n'.
inline std::string wrapText(const std::string& text, size_t cols) {
    if (cols == 0) return text;
    std::string out, line, word;
    auto flushWord = [&] {
        while (word.size() > cols) {
            if (!line.empty()) out += line + "\n", line.clear();
            out += word.substr(0, cols) + "\n";
            word.erase(0, cols);
        }
        if (word.empty()) return;
        if (!line.empty() && line.size() + 1 + word.size() > cols) out += line + "\n", line.clear();
        line += (line.empty() ? "" : " ") + word;
        word.clear();
    };
    for (char c : text) {
        if (c == ' ' || c == '\n') {
            flushWord();
            if (c == '\n') out += line + "\n", line.clear();
        } else {
            word += c;
        }
    }
    flushWord();
    return out + line;
}

inline size_t lineCount(const std::string& text) { return 1 + static_cast<size_t>(std::count(text.begin(), text.end(), '\n')); }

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
