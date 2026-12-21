// Ponderosa on streetkit: the game's own names (ponderosa::Settings and the rest of settings.h) live beside the
// library's, so ponderosa::Walker, ponderosa::Overview and friends are streetkit's, and ponderosa::TileReader,
// ponderosa::wrapDegrees and the rest of streetkit's app layer.
#pragma once

#include "streetkit/app/view_settings.h"

namespace ponderosa {
using namespace streetkit;
using namespace streetkit::app;
}
