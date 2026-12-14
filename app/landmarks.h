// Named public places to start from: a small CSV read beside the tiles. Pure: tested without a GPU.
#pragma once

#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

namespace ponderosa {

struct Landmark {
    std::string name, kind, source;
    double lat = 0, lon = 0;
    double east = 0, north = 0;  // the same place in the map's UTM metres, set by landmarksFromCsv
};

// UTM zone N (north) of an EPSG code such as 32613, or 0 for any other code.
inline int utmZoneOfEpsg(int epsg) { return epsg >= 32601 && epsg <= 32660 ? epsg - 32600 : 0; }

// WGS84 latitude and longitude in degrees to the easting and northing of a northern UTM zone (Snyder, Map Projections:
// A Working Manual, 8-9 to 8-13). Good to well under a metre inside the zone.
inline void utmForward(double latDeg, double lonDeg, int zone, double& east, double& north) {
    const double pi = 3.14159265358979323846, a = 6378137.0, f = 1.0 / 298.257223563, k0 = 0.9996;
    const double e2 = f * (2 - f), ep2 = e2 / (1 - e2), e4 = e2 * e2, e6 = e4 * e2;
    const double phi = latDeg * pi / 180.0, lam = lonDeg * pi / 180.0, lam0 = (zone * 6 - 183) * pi / 180.0;
    const double s = std::sin(phi), c = std::cos(phi), t = std::tan(phi);
    const double n = a / std::sqrt(1 - e2 * s * s), T = t * t, C = ep2 * c * c, A = (lam - lam0) * c;
    const double m = a * ((1 - e2 / 4 - 3 * e4 / 64 - 5 * e6 / 256) * phi - (3 * e2 / 8 + 3 * e4 / 32 + 45 * e6 / 1024) * std::sin(2 * phi) +
                          (15 * e4 / 256 + 45 * e6 / 1024) * std::sin(4 * phi) - (35 * e6 / 3072) * std::sin(6 * phi));
    const double A2 = A * A, A3 = A2 * A, A4 = A2 * A2, A5 = A4 * A, A6 = A4 * A2;
    east = 500000.0 + k0 * n * (A + (1 - T + C) * A3 / 6 + (5 - 18 * T + T * T + 72 * C - 58 * ep2) * A5 / 120);
    north = k0 * (m + n * t * (A2 / 2 + (5 - T + 9 * C + 4 * C * C) * A4 / 24 + (61 - 58 * T + T * T + 600 * C - 330 * ep2) * A6 / 720));
}

// name,lat,lon,kind,source. Blank lines, # comments and the header are skipped, and so is any row without a name or
// with a coordinate that is not a number on Earth, so a hand-edited file cannot break the start screen. Names hold no
// commas; the last field may.
inline std::vector<Landmark> landmarksFromCsv(const std::string& text, int utmZone) {
    std::vector<Landmark> out;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> field;
        size_t from = 0;
        for (int i = 0; i < 4; ++i) {
            const size_t comma = line.find(',', from);
            if (comma == std::string::npos) break;
            field.push_back(line.substr(from, comma - from));
            from = comma + 1;
        }
        if (field.size() < 4) continue;
        field.push_back(line.substr(from));
        char *endLat = nullptr, *endLon = nullptr;
        const double lat = std::strtod(field[1].c_str(), &endLat), lon = std::strtod(field[2].c_str(), &endLon);
        if (field[0].empty() || endLat == field[1].c_str() || endLon == field[2].c_str() || *endLat || *endLon) continue;  // also the header
        if (!(lat >= -80 && lat <= 84 && lon >= -180 && lon <= 180)) continue;
        Landmark m;
        m.name = field[0];
        m.lat = lat;
        m.lon = lon;
        m.kind = field[3];
        m.source = field[4];
        utmForward(lat, lon, utmZone, m.east, m.north);
        out.push_back(m);
    }
    return out;
}

}  // namespace ponderosa
