// Which street-name labels to draw. From the air the signs of a whole district are in range and their names pile up on one
// another; this keeps the nearest label of each name and drops any that would land on one already kept. Pure: tested without a GPU.
#pragma once

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

namespace ponderosa {

constexpr float kCornerLabelsBelow = 150;  // metres above the ground; higher up the "A / B" labels of junctions are left out

struct LabelAt {
    float at[3];
    std::string text;
};

// The camera: where the eye is, which way it looks (unit), its vertical field of view in degrees and the viewport in pixels.
struct LabelView {
    float eye[3], forward[3];
    float fovDegrees, width, height;
    float above;        // eye height above the ground, metres
    float pixels;       // text size in pixels (a glyph is about 0.6 of it wide)
};

// The indexes of `labels` worth drawing, nearest first: in front of the camera, on screen, not overlapping a kept label, with a name
// not already kept. Junction labels ("A / B") are dropped above kCornerLabelsBelow.
inline std::vector<size_t> visibleLabels(const std::vector<LabelAt>& labels, const LabelView& v) {
    const float fy = 1.0f / std::tan(v.fovDegrees * 3.14159265f / 360.0f), fx = fy * v.height / v.width;
    // A right and an up square to the way it looks, taking the world's up.
    float right[3] = {-v.forward[2], 0, v.forward[0]};
    const float rl = std::hypot(right[0], right[2]);
    if (rl < 1e-4f) return {};
    right[0] /= rl; right[2] /= rl;
    const float up[3] = {right[1] * v.forward[2] - right[2] * v.forward[1], right[2] * v.forward[0] - right[0] * v.forward[2],
                         right[0] * v.forward[1] - right[1] * v.forward[0]};
    struct Item { size_t index; float depth, x, y, w; };
    std::vector<Item> items;
    for (size_t i = 0; i < labels.size(); ++i) {
        const LabelAt& l = labels[i];
        if (v.above > kCornerLabelsBelow && l.text.find(" / ") != std::string::npos) continue;
        const float d[3] = {l.at[0] - v.eye[0], l.at[1] - v.eye[1], l.at[2] - v.eye[2]};
        const float depth = d[0] * v.forward[0] + d[1] * v.forward[1] + d[2] * v.forward[2];
        if (depth < 0.5f) continue;
        const float sx = (d[0] * right[0] + d[2] * right[2]) / depth * fx, sy = (d[0] * up[0] + d[1] * up[1] + d[2] * up[2]) / depth * fy;
        if (std::fabs(sx) > 1.1f || std::fabs(sy) > 1.1f) continue;
        items.push_back({i, depth, (sx + 1) * 0.5f * v.width, (1 - sy) * 0.5f * v.height, v.pixels * 0.6f * static_cast<float>(l.text.size())});
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.depth < b.depth; });
    std::vector<Item> kept;
    std::set<std::string> names;
    std::vector<size_t> out;
    for (const Item& it : items) {
        if (names.count(labels[it.index].text)) continue;
        bool clear = true;
        for (const Item& k : kept)
            if (std::fabs(it.x - k.x) < (it.w + k.w) * 0.5f && std::fabs(it.y - k.y) < v.pixels * 1.2f) { clear = false; break; }
        if (!clear) continue;
        kept.push_back(it);
        names.insert(labels[it.index].text);
        out.push_back(it.index);
    }
    return out;
}

}  // namespace ponderosa
