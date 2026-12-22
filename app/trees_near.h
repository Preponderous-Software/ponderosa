// The trees to draw around the player. StreamV2 hands over every tree of every tile it draws, including the clusters of the
// coarse tiles far away; only those within reach of the player are worth a draw call. Pure: tested without a GPU.
#pragma once

#include <cmath>
#include <vector>

#include <strata/strata.h>

namespace ponderosa {

// Appends to `out` the render items of `trees` (a trunk and a crown for each tree, in that order) that stand within `reach` metres of (x, z).
inline void appendTreesNear(const std::vector<StrataRenderItem>& trees, float x, float z, float reach, std::vector<StrataRenderItem>& out) {
    const float reachSquared = reach * reach;
    for (const StrataRenderItem& item : trees) {
        const float dx = item.position[0] - x, dz = item.position[2] - z;
        if (dx * dx + dz * dz <= reachSquared) out.push_back(item);
    }
}

}  // namespace ponderosa
