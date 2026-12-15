// When the walk may take its next tile. A tile's meshes go to the GPU on the frame thread in one piece, so a load is a
// hitch whose size is the tile's cost. The pacer keeps loads to one a frame and spaces them by what the last one cost:
// a heavy tile earns a longer rest, so two heavy loads never land back to back and read as one long stall. A viewer with
// no ground to stand on is never made to wait.
#pragma once

#include <algorithm>

namespace ponderosa {

class LoadPacer {
public:
    static constexpr float kBaseGap = 0.12f;   // seconds between loads at the least
    static constexpr float kPerMs = 0.002f;    // extra seconds of rest per millisecond the last load took
    static constexpr float kMaxGap = 0.4f;

    // Seconds to wait after a load that took loadMs.
    static float gapAfter(double loadMs) {
        return std::clamp(kBaseGap + kPerMs * static_cast<float>(std::max(0.0, loadMs)), kBaseGap, kMaxGap);
    }

    // Time passing, in seconds.
    void tick(float dt) { since_ += dt; }
    bool due(bool groundMissing) const { return groundMissing || since_ >= gap_; }
    // A load happened and took loadMs.
    void loaded(double loadMs) {
        since_ = 0;
        gap_ = gapAfter(loadMs);
    }
    float gap() const { return gap_; }

private:
    float since_ = 1.0f, gap_ = kBaseGap;
};

}  // namespace ponderosa
