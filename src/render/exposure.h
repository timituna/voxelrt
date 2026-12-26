// The exposure of the picture, which can follow its brightness as an eye does (design v4 10).
#pragma once

#include "core/camera_effects.h"

#include <span>
#include <vector>

namespace vx::render {

class AutomaticExposure {
public:
    // After each measurement: the brightness in several places of the picture as a logarithm to the base 2, and the time since the last one.
    void add(std::span<const float> places, const CameraEffects& effects, float seconds);
    float value() const { return value_; }
    void forget() { isNew_ = true; } // the next measurement counts at once

private:
    float value_ = 1.0f;
    bool isNew_ = true;
    std::vector<float> sorted_;
};

} // namespace vx::render
