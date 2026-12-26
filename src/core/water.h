// The heights of the water (design v3 8.2, ADR-0042). They are calculated here and nowhere else, so what a character
// feels is what is drawn.
#pragma once

#include "core/world.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

namespace vx {

using WavePhases = std::array<double, kWaves>; // how far each wave has gone, in radians

struct WaterMotion { // derived: of water that is not still. Kept as angles, so that a change of speed does not make it jump
    WavePhases phases{};
    double ripples = 0.0; // how far they are, in seconds at their normal speed
};

struct WaterSurface { // derived: a column of water for each place, from the bottom up
    glm::ivec3 corner{0};           // of the world: the first column, and the lowest cell of all of them
    glm::ivec2 size{0};             // along x and z
    std::vector<uint16_t> heights;  // of the columns in cells, x + size.x * z
    // For each 8 x 8 columns: the lowest one, and the highest one * 65536. After them the same for 32 x 32 columns, then for
    // 128 x 128 and 512 x 512, so that a ray high above the waves crosses the sea in few steps (design v4 6.2).
    std::vector<uint32_t> blocks;
    int lowest = 0, highest = 0;    // of all of them
    uint64_t revision = 0;          // changes with the heights; no two surfaces have the same

    // What it was made from:
    Water water;
    glm::vec3 position{0.0f};
    WavePhases phases{};

    bool has(glm::ivec2 column) const { return glm::all(glm::greaterThanEqual(column, first())) && glm::all(glm::lessThan(column, first() + size)); }
    int top(glm::ivec2 column) const { // the first cell above the water; the column must be one of its own
        const glm::ivec2 at = column - first();
        return corner.y + heights[std::size_t(at.x) + std::size_t(size.x) * std::size_t(at.y)];
    }
    glm::ivec2 first() const { return {corner.x, corner.z}; }
};
inline constexpr int kWaterBlock = 8; // edge of a block, in columns
inline constexpr int kWaterLevels = 4; // each has blocks of 4 x 4 of the one before

// How much higher than at rest the water is there, before it is rounded to whole voxels.
float waveHeight(const Water& water, const WavePhases& phases, glm::vec2 place);

// The waves of all waters go on. The editor's waters stand still as long as nobody calls this.
void moveWaves(World& world, float seconds);
void stopWaves(World& world); // back to the beginning

// Phase 6: a WaterSurface for every water that is shown. Does nothing where nothing has changed.
void updateWater(World& world);

// The surface at a place, given as (x, z): the highest one if there are several waters; nullopt: there is none.
std::optional<float> waterHeightAt(const World& world, glm::vec2 place);
bool isInWater(const World& world, glm::vec3 point);

} // namespace vx
