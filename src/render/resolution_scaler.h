// The automatic render scale (design v4 7.5): it follows the time that the GPU needs, in steps of about 5 %. It gets lower
// at once after two slow frames, and higher only slowly, so that it does not swing back and forth.
#pragma once

#include <cstdint>

namespace vx::render {

class ResolutionScaler {
public:
    struct Limits {
        float targetMs = 16.7f;
        float lowest = 0.67f, highest = 1.0f; // of the width and the height
    };

    // After each frame, with the time that the GPU took for it. `scale` is the one that it was drawn with.
    void add(double gpuMs, float scale, const Limits& limits);
    float scale(const Limits& limits) const; // for the next frame
    void reset() { *this = {}; }

private:
    static constexpr float kStep = 0.05f;

    float scale_ = 0.0f;   // 0: the highest one
    uint32_t slow_ = 0, fast_ = 0; // frames in a row
};

} // namespace vx::render
