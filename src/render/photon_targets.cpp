#include "render/photon_targets.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <glm/geometric.hpp>

namespace vx::render {
namespace {

constexpr std::size_t kMostCasters = 512;
constexpr std::size_t kMostTargets = 4096;
constexpr int kFinestSquares = 3;       // 8 along the edge
constexpr uint32_t kFewestPhotons = 16; // of a target: the light that they replace is gone even if there are none

float largest(glm::vec3 v) { return std::max({v.x, v.y, v.z}); }

struct Seen { // a caster as the world sees it
    Caster caster;
    glm::vec3 middle{0.0f}, half{0.0f}; // of the box, half along the axes of the instance
    glm::mat3 axes{1.0f};
    float distance = 0.0f; // from the camera to the nearest place of it
};

// The area of the shadow of the box in this direction.
float areaTowards(const Seen& box, glm::vec3 direction) {
    const glm::vec3 d = glm::abs(direction * box.axes); // transpose(axes) * direction
    return 4.0f * (d.x * box.half.y * box.half.z + d.y * box.half.x * box.half.z + d.z * box.half.x * box.half.y);
}

} // namespace

bool isLens(const gpu::Material& m) {
    return (m.flags & gpu::kCastsCaustics) != 0 && m.bending > 1.0f && m.transmission > 0.0f && m.metallic < 1.0f;
}

bool isMirror(const gpu::Material& m) {
    return (m.flags & gpu::kCastsCaustics) != 0 && m.metallic > 0.5f && m.roughness <= gpu::kRoughestMirror;
}

std::optional<CellBox> casterIn(const Chunk& chunk, std::span<const gpu::Material> materials) {
    const auto casts = [&](MaterialNumber m) { return m != kAir && m < materials.size() && (isLens(materials[m]) || isMirror(materials[m])); };
    constexpr int kSide = int(gpu::kChunk);
    if (chunk.cells.empty()) return casts(chunk.uniform) ? std::optional(CellBox{glm::ivec3(0), glm::ivec3(kSide)}) : std::nullopt;
    CellBox box{glm::ivec3(kSide), glm::ivec3(0)};
    MaterialNumber last = kAir;
    bool lastCasts = false; // neighbours are often the same
    for (int z = 0, i = 0; z < kSide; ++z)
        for (int y = 0; y < kSide; ++y)
            for (int x = 0; x < kSide; ++x, ++i) {
                const MaterialNumber m = chunk.cells[std::size_t(i)];
                if (m != last) lastCasts = casts(last = m);
                if (!lastCasts) continue;
                box.lo = glm::min(box.lo, glm::ivec3(x, y, z));
                box.hi = glm::max(box.hi, glm::ivec3(x, y, z) + 1);
            }
    return box.isEmpty() ? std::nullopt : std::optional(box);
}

PhotonPlan planPhotons(std::span<const Caster> casters, std::span<const gpu::VolumeInstance> instances, const gpu::Scene& scene,
                       std::span<const gpu::Light> mainLamps, glm::vec3 camera, const PhotonOptions& options) {
    PhotonPlan plan;
    if (options.count == 0) return plan;
    std::vector<Seen> seen;
    for (const Caster& caster : casters) {
        const glm::mat4& m = instances[caster.instance].worldFromLocal;
        Seen box{.caster = caster, .half = 0.5f * glm::vec3(caster.box.hi - caster.box.lo), .axes = glm::mat3(m)};
        box.middle = glm::vec3(m * glm::vec4(0.5f * glm::vec3(caster.box.hi + caster.box.lo), 1.0f));
        const glm::vec3 to = glm::abs((camera - box.middle) * box.axes);
        box.distance = glm::length(glm::max(to - box.half, glm::vec3(0.0f)));
        if (box.distance < options.distance) seen.push_back(box);
    }
    std::ranges::stable_sort(seen, {}, &Seen::distance);
    const std::size_t most = std::min(kMostCasters, kMostTargets / (mainLamps.size() + 1));
    plan.reach = options.distance;
    if (seen.size() > most) { // all that is within the reach has photons, or light would be missing
        plan.reach = seen[most].distance;
        seen.resize(most);
        std::erase_if(seen, [&](const Seen& box) { return box.distance >= plan.reach; });
    }

    double area = 0.0; // of all targets, as the lights see them
    std::vector<float> powers;
    const auto add = [&](const Seen& box, uint32_t light, float power, bool isCone) {
        if (power <= 0.0f) return;
        plan.targets.push_back({.lo = box.caster.box.lo, .instance = box.caster.instance, .hi = box.caster.box.hi, .light = light, .isCone = isCone ? 1u : 0u});
        powers.push_back(power);
        area += areaTowards(box, light == 0 ? scene.sunDirection : glm::normalize(box.middle - mainLamps[light - 1].position + 1e-3f));
    };
    for (const Seen& box : seen) {
        add(box, 0, scene.sunIntensity * largest(scene.sunColor) * areaTowards(box, scene.sunDirection), false);
        const float radius = glm::length(box.half);
        for (uint32_t i = 0; i < mainLamps.size(); ++i) {
            const gpu::Light& lamp = mainLamps[i];
            const glm::vec3 to = box.middle - lamp.position;
            const float distance = glm::length(to), nearest = std::max(distance - radius, 1.0f);
            if (!lamp.isPhysical && nearest >= lamp.range) continue;
            // The part of all directions in which the box is, and that in which the lamp shines.
            const float sine = std::min(radius / std::max(distance, 1e-3f), 1.0f);
            const float boxCone = distance <= radius ? 4.0f * std::numbers::pi_v<float> : 2.0f * std::numbers::pi_v<float> * (1.0f - std::sqrt(1.0f - sine * sine));
            float lampCone = 4.0f * std::numbers::pi_v<float>;
            if (lamp.coneScale > 0.0f) {
                const float edge = std::clamp(-lamp.coneOffset / lamp.coneScale, -1.0f, 1.0f); // cosine of the angle where its light ends
                lampCone = 2.0f * std::numbers::pi_v<float> * (1.0f - edge);
                const float angle = std::acos(std::clamp(glm::dot(to, lamp.direction) / std::max(distance, 1e-3f), -1.0f, 1.0f));
                if (distance > radius && angle > std::acos(edge) + std::asin(sine)) continue; // it does not reach it
            }
            const float reference = 0.2f * lamp.range;
            add(box, i + 1, largest(lamp.color) * lamp.intensity * lamp.exact * reference * reference * std::min(boxCone, lampCone), lampCone < boxCone);
        }
    }
    double all = 0.0, sum = 0.0;
    for (const float power : powers) all += power;
    uint32_t next = 0;
    for (std::size_t i = 0; i < plan.targets.size(); ++i) {
        sum += powers[i];
        const uint32_t fair = static_cast<uint32_t>(double(options.count) * sum / all);
        plan.targets[i].first = next;
        plan.targets[i].count = std::max(fair > next ? fair - next : 0, kFewestPhotons);
        next += plan.targets[i].count;
    }
    if (plan.targets.empty()) plan.reach = 0.0f;
    // With about two photons for each square in every frame. More squares would only show grain, and there is no place for them.
    const double finest = std::sqrt(double(options.count) / std::max(2.0 * area, 1.0));
    plan.squares = 1u << std::clamp(int(std::lround(std::log2(std::max(finest, 1.0)))), 0, kFinestSquares);
    return plan;
}

} // namespace vx::render
