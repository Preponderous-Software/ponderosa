// Finding a street by typing part of its name. Pure: tested without a GPU.
//
// The names come from the manifest's `street` and `road` lines, which exist only when the tiles were built with a
// street-names file (`uv run ponderosa names` fetches the public road names). Without them the index is empty and the
// start screen offers no search. Street names only: no addresses.
#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <vector>

#include "streets.h"

namespace ponderosa {

struct StreetSpot {
    std::string name;
    double east = 0, north = 0;  // a point on the street, as UTM metres
    float yawDeg = 0;            // the way the street runs there: 0 north, 90 east (or the opposite way)
};

namespace street_detail {

inline double polylineLength(const std::vector<double>& en) {
    double total = 0;
    for (size_t i = 0; i + 3 < en.size(); i += 2) total += std::hypot(en[i + 2] - en[i], en[i + 3] - en[i + 1]);
    return total;
}

// The point halfway along a polyline, by distance, and the heading of the piece it is on.
inline void midpoint(const std::vector<double>& en, double& east, double& north, float& yawDeg) {
    double half = polylineLength(en) / 2;
    east = en[0];
    north = en[1];
    for (size_t i = 0; i + 3 < en.size(); i += 2) {
        const double d = std::hypot(en[i + 2] - en[i], en[i + 3] - en[i + 1]);
        if (d > 0) yawDeg = static_cast<float>(std::atan2(en[i + 2] - en[i], en[i + 3] - en[i + 1]) * 180.0 / 3.14159265358979323846);
        if (d >= half && d > 0) {
            east = en[i] + (en[i + 2] - en[i]) * half / d;
            north = en[i + 1] + (en[i + 3] - en[i + 1]) * half / d;
            return;
        }
        half -= d;
        east = en[i + 2];
        north = en[i + 3];
    }
}

inline std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

}  // namespace street_detail

// One spot a named street, in name order: the middle of its longest road. Streets sharing a name (a street the map cuts
// in two, or one with a separate carriageway) are one entry, at the middle of the longest piece of them all.
inline std::vector<StreetSpot> streetSpots(const streetkit::Streets& streets) {
    std::vector<StreetSpot> out;
    std::vector<double> longest;
    for (const streetkit::StreetRoad& road : streets.roads) {
        if (!streets.named(road.street) || road.en.size() < 4) continue;
        const std::string& name = streets.names[static_cast<size_t>(road.street)];
        if (name.empty()) continue;
        const double length = street_detail::polylineLength(road.en);
        size_t at = 0;
        while (at < out.size() && out[at].name != name) ++at;
        if (at == out.size()) {
            out.push_back({name, 0, 0, 0});
            longest.push_back(-1);
        }
        if (length > longest[at]) {
            longest[at] = length;
            street_detail::midpoint(road.en, out[at].east, out[at].north, out[at].yawDeg);
        }
    }
    std::sort(out.begin(), out.end(), [](const StreetSpot& a, const StreetSpot& b) { return a.name < b.name; });
    return out;
}

// A better place to begin than the map's start point, which can be inside a building: the nearest road within `reach`
// metres, `along` metres further down it, facing down it. Returns false (and changes nothing) when no road is near.
inline bool startAlongStreet(const streetkit::Streets& streets, double& east, double& north, float& yawDeg, double reach = 80,
                             double along = 20) {
    double best = reach, px = 0, py = 0, ux = 0, uy = 0;
    bool found = false;
    for (const streetkit::StreetRoad& r : streets.roads) {
        for (size_t i = 0; i + 3 < r.en.size(); i += 2) {
            const double ax = r.en[i], ay = r.en[i + 1], dx = r.en[i + 2] - ax, dy = r.en[i + 3] - ay, len2 = dx * dx + dy * dy;
            if (len2 <= 0) continue;
            const double t = std::clamp(((east - ax) * dx + (north - ay) * dy) / len2, 0.0, 1.0);
            const double d = std::hypot(east - (ax + dx * t), north - (ay + dy * t));
            if (d >= best) continue;
            best = d;
            found = true;
            px = ax + dx * t;
            py = ay + dy * t;
            const double len = std::sqrt(len2);
            ux = dx / len;
            uy = dy / len;
        }
    }
    if (!found) return false;
    east = px + ux * along;
    north = py + uy * along;
    yawDeg = static_cast<float>(std::atan2(ux, uy) * 180.0 / 3.14159265358979323846);
    return true;
}

// The streets matching what was typed, at most `most`: every word typed must be part of the name, ignoring case. Names
// starting with the first word come first, then the rest, each in name order. An empty query matches nothing.
inline std::vector<size_t> matchStreets(const std::vector<StreetSpot>& spots, const std::string& query, size_t most) {
    std::vector<std::string> words;
    std::string word;
    for (char c : street_detail::lower(query) + " ") {
        if (c == ' ') {
            if (!word.empty()) words.push_back(word);
            word.clear();
        } else {
            word += c;
        }
    }
    std::vector<size_t> first, rest;
    if (words.empty()) return first;
    for (size_t i = 0; i < spots.size(); ++i) {
        const std::string name = street_detail::lower(spots[i].name);
        const bool all = std::all_of(words.begin(), words.end(), [&](const std::string& w) { return name.find(w) != std::string::npos; });
        if (!all) continue;
        (name.compare(0, words[0].size(), words[0]) == 0 ? first : rest).push_back(i);
    }
    first.insert(first.end(), rest.begin(), rest.end());
    if (first.size() > most) first.resize(most);
    return first;
}

}  // namespace ponderosa
