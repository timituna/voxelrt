// What is seen of a particle (design v3 9): the simulation makes them, and the renderer draws them.
#pragma once

#include <cstddef>

#include <glm/glm.hpp>

namespace vx {

inline constexpr std::size_t kMostParticles = 16'384; // alive at once, of all emitters together

struct VisibleParticle { // an upright cube
    glm::vec3 position{0.0f}; // of its middle, in the world
    float size = 1.0f;
    glm::vec3 color{1.0f};
    bool operator==(const VisibleParticle&) const = default;
};

} // namespace vx
