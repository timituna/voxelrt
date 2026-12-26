#include "render/light_list.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numeric>

namespace vx::render {
namespace {

constexpr float kFadeSeconds = 0.5f;
constexpr float kClearlyStronger = 1.3f;

float largest(glm::vec3 v) { return std::max({v.x, v.y, v.z}); }

// As in lights.glsl.
float strengthAt(const gpu::Light& lamp, glm::vec3 place) {
    const float x = glm::distance(lamp.position, place) / lamp.range;
    const float window = std::clamp(1.0f - x * x * x * x, 0.0f, 1.0f);
    const float falloff = lamp.isPhysical ? 1.0f / std::max(25.0f * x * x, 1e-3f) : window * window / (1.0f + 25.0f * x * x);
    return largest(lamp.color) * lamp.intensity * falloff;
}

} // namespace

uint32_t MainLamps::choose(std::vector<gpu::Light>& lights, std::span<const Uuid> ids, glm::vec3 camera, const LightOptions& options) {
    struct Candidate {
        std::size_t index;
        float strength;
        bool isMain;
    };
    std::vector<Candidate> candidates;
    for (std::size_t i = 0; i < lights.size(); ++i) {
        if (lights[i].exact == 0.0f) continue;
        const auto before = parts_.find(ids[i]);
        const bool wasMain = before != parts_.end() && before->second > 0.0f;
        candidates.push_back({i, strengthAt(lights[i], camera) * (wasMain ? kClearlyStronger : 1.0f), false});
    }
    std::ranges::stable_sort(candidates, std::greater{}, &Candidate::strength);
    marked_ = static_cast<uint32_t>(candidates.size());
    used_ = std::min(marked_, options.mainLamps);
    for (uint32_t i = 0; i < used_; ++i) candidates[i].isMain = true;

    std::unordered_map<Uuid, float> parts;
    const bool isFirst = parts_.empty(); // nothing to change gradually from
    for (gpu::Light& light : lights) light.exact = 0.0f;
    for (const Candidate& candidate : candidates) {
        const Uuid id = ids[candidate.index];
        const float target = candidate.isMain ? 1.0f : 0.0f;
        const auto before = parts_.find(id);
        float part = target;
        if (!isFirst && before != parts_.end()) part = before->second + std::clamp(target - before->second, -options.seconds / kFadeSeconds, options.seconds / kFadeSeconds);
        parts[id] = part;
        lights[candidate.index].exact = part;
    }
    parts_ = std::move(parts);

    // More than the limit while some of them change places; no more than the shader has room for.
    std::vector<std::size_t> order(lights.size());
    std::iota(order.begin(), order.end(), std::size_t(0));
    std::ranges::stable_sort(order, std::greater{}, [&](std::size_t i) { return lights[i].exact; });
    std::vector<gpu::Light> sorted;
    for (const std::size_t i : order) sorted.push_back(lights[i]);
    lights = std::move(sorted);
    chosen_.clear();
    uint32_t count = 0;
    for (std::size_t i = 0; i < lights.size(); ++i) {
        if (count == gpu::kMaxMainLights - 1) lights[i].exact = 0.0f;
        if (lights[i].exact <= 0.0f) continue;
        chosen_.push_back(ids[order[i]]);
        ++count;
    }
    return count;
}

bool isLight(const gpu::Material& m) {
    return (m.flags & gpu::kLightsUp) != 0 && m.emission > 0.0f && (m.transmission == 0.0f || m.metallic == 1.0f);
}

std::vector<gpu::GlowBrick> glowOf(const Chunk& chunk, std::span<const gpu::Material> materials) {
    constexpr int kChunk = int(gpu::kChunk), kBrick = int(gpu::kBrick);
    const auto glows = [&](MaterialNumber m) { return m != kAir && m < materials.size() && isLight(materials[m]); };
    std::vector<gpu::GlowBrick> bricks;
    if (chunk.cells.empty() ? !glows(chunk.uniform) : std::ranges::none_of(chunk.cells, glows)) return bricks;
    const auto at = [&](int x, int y, int z) { return chunk.at(uint32_t(x + kChunk * (y + kChunk * z))); };
    const auto isOpen = [&](int x, int y, int z) {
        if (std::min({x, y, z}) < 0 || std::max({x, y, z}) >= kChunk) return true;
        const MaterialNumber m = at(x, y, z);
        return m == kAir || (m < materials.size() && materials[m].transmission > 0.0f && materials[m].metallic < 1.0f);
    };
    for (int bz = 0; bz < kChunk; bz += kBrick)
        for (int by = 0; by < kChunk; by += kBrick)
            for (int bx = 0; bx < kChunk; bx += kBrick) {
                if ((chunk.occupancy >> (bx / kBrick + 4 * (by / kBrick + 4 * (bz / kBrick))) & 1u) == 0 && !chunk.cells.empty()) continue;
                gpu::GlowBrick brick{};
                brick.corner = {bx, by, bz};
                for (int i = 0; i < kBrick * kBrick * kBrick; ++i) {
                    const int x = bx + i % kBrick, y = by + i / kBrick % kBrick, z = bz + i / (kBrick * kBrick);
                    const MaterialNumber m = at(x, y, z);
                    if (!glows(m)) continue;
                    if (!isOpen(x - 1, y, z) && !isOpen(x + 1, y, z) && !isOpen(x, y - 1, z) && !isOpen(x, y + 1, z) && !isOpen(x, y, z - 1) && !isOpen(x, y, z + 1)) continue;
                    brick.cells[i / 64][i / 32 % 2] |= 1u << (i % 32);
                    ++brick.count;
                    brick.radiance += materials[m].albedo * materials[m].emission;
                }
                if (brick.count == 0) continue;
                brick.radiance /= static_cast<float>(brick.count);
                bricks.push_back(brick);
            }
    return bricks;
}

float powerOf(const gpu::GlowBrick& brick) { return largest(brick.radiance) * static_cast<float>(brick.count); }

float powerOf(const gpu::Light& lamp) {
    const float reference = lamp.range * 0.2f;
    return largest(lamp.color) * lamp.intensity * reference * reference;
}

} // namespace vx::render
