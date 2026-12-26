#include "core/sky.h"

#include "core/gpu_shared.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vx {
namespace {

// Light that is lost on each kilometre at this height, see atmosphere.glsl.
glm::vec3 lostAt(float height, float dust) {
    const float ozone = std::max(0.0f, 1.0f - std::abs(height - 25.0f) / 15.0f);
    return gpu::kAirScatters * std::exp(-height / gpu::kAirHeight) + dust * (gpu::kDustScatters + gpu::kDustAbsorbs) * std::exp(-height / gpu::kDustHeight) +
           gpu::kOzoneAbsorbs * ozone;
}

} // namespace

SkySun sunOf(const Environment& environment) {
    SkySun sun;
    const float hour = (environment.timeOfDay - 12.0f) / 12.0f * std::numbers::pi_v<float>;
    const glm::vec3 north(std::sin(environment.north), 0.0f, -std::cos(environment.north)), east(-north.z, 0.0f, north.x), up(0.0f, 1.0f, 0.0f);
    sun.towards = glm::normalize(std::cos(hour) * (std::sin(environment.sunHeight) * up - std::cos(environment.sunHeight) * north) - std::sin(hour) * east);

    const float half = 0.0047f; // of its disc
    const float isUp = glm::smoothstep(-half, half, sun.towards.y);
    if (isUp <= 0.0f) return sun.color = glm::vec3(0.0f), sun;
    // Along the ray, in steps that are short near the ground, where the air is dense.
    const float y = std::max(sun.towards.y, 0.0f), radius = gpu::kPlanetRadius + gpu::kCameraHeight, top = gpu::kPlanetRadius + gpu::kAirTop;
    const float length = -radius * y + std::sqrt(radius * radius * (y * y - 1.0f) + top * top);
    const float dust = dustOf(environment.air);
    constexpr int kSteps = 64;
    glm::vec3 lost(0.0f);
    float before = 0.0f;
    for (int i = 1; i <= kSteps; ++i) {
        const float part = float(i) / float(kSteps), distance = part * part * length, middle = 0.5f * (before + distance);
        const float height = std::sqrt(radius * radius + middle * middle + 2.0f * radius * middle * y) - gpu::kPlanetRadius;
        lost += lostAt(height, dust) * (distance - before);
        before = distance;
    }
    sun.color = isUp * glm::exp(-lost);
    return sun;
}

float dustOf(float air) { return 0.3f * std::exp2(5.0f * air); }

float nightOf(const SkySun& sun) {
    return 1.0f - glm::smoothstep(-0.21f, -0.03f, sun.towards.y); // 12 degrees below the horizon it is dark
}

} // namespace vx
