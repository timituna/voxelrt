// Where the sun of the realistic sky is, and what of its light arrives (design v4 9.2). The sky itself is made by the GPU,
// with the same air: see shaders/sky.comp.
#pragma once

#include "core/components.h"

#include <glm/glm.hpp>

namespace vx {

struct SkySun {
    glm::vec3 towards{0.0f, 1.0f, 0.0f};
    glm::vec3 color{1.0f}; // the part of its light that arrives. 0 after sunset
};
// It rises in the east at 6 o'clock, is highest in the south at 12, and sets at 18.
SkySun sunOf(const Environment& environment);

float dustOf(float air); // compared with ordinary air, for Environment::air

// How much of the night sky can be seen, from 0 to 1.
float nightOf(const SkySun& sun);

} // namespace vx
