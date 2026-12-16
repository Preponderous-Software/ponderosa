// Ponderosa on streetkit: the game's own names (ponderosa::Settings and the rest of settings.h) live beside the
// library's, so ponderosa::Walker, ponderosa::Overview and friends are streetkit's.
#pragma once

#include <cmath>

namespace streetkit {}
namespace ponderosa {
using namespace streetkit;
}

namespace ponderosa {
// A heading as a compass bearing, 0 up to but not including 360: the same way of facing always reads the same (270, not -90).
inline float wrapDegrees(float degrees) {
    float d = std::fmod(degrees, 360.0f);
    if (d < 0) d += 360.0f;
    if (d >= 360.0f) d = 0;  // a tiny negative angle rounds up to 360 in a float
    return d;
}
}  // namespace ponderosa
