#include "core/water.h"

#include "core/gpu_shared.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vx {
namespace {

constexpr double kTurn = 2.0 * std::numbers::pi;

struct Way { // of one wave
    glm::dvec2 perVoxel; // radians along x and z
    float amplitude;
};
Way wayOf(const Wave& wave) {
    const double perVoxel = kTurn / double(std::max(wave.length, 1e-3f));
    return {glm::dvec2(std::sin(double(wave.direction)), -std::cos(double(wave.direction))) * perVoxel, wave.height * 0.5f};
}

uint64_t newRevision() {
    static uint64_t last = 0;
    return ++last;
}

// The middle of column x is at x + 0.5. sin(a + b) = sin(a) cos(b) + cos(a) sin(b): so each row and each column needs
// its sines only once.
void fill(WaterSurface& surface) {
    const glm::ivec2 size = surface.size;
    const auto width = std::size_t(size.x);
    struct Row {
        std::vector<float> sine, cosine;
        double perVoxel, start;
        float amplitude;
    };
    std::vector<Row> waves;
    for (std::size_t i = 0; i < kWaves; ++i) {
        const Way way = wayOf(surface.water.waves[i]);
        if (way.amplitude <= 0.0f) continue;
        Row row{std::vector<float>(width), std::vector<float>(width), way.perVoxel.y, 0.0, way.amplitude};
        for (std::size_t x = 0; x < width; ++x) {
            const double angle = way.perVoxel.x * (double(surface.corner.x) + double(x) + 0.5) - surface.phases[i];
            row.sine[x] = float(std::sin(angle)) * way.amplitude;
            row.cosine[x] = float(std::cos(angle)) * way.amplitude;
        }
        waves.push_back(std::move(row));
    }

    surface.heights.resize(width * std::size_t(size.y));
    const glm::ivec2 blocks = (size + kWaterBlock - 1) / kWaterBlock;
    surface.blocks.assign(std::size_t(blocks.x) * std::size_t(blocks.y), 0u);
    // Signed, because then the compiler finds instructions for many at once. They are at most the depth and four waves.
    std::vector<int16_t> now(width), lowest(width), highest(width); // of the rows of a block so far
    std::vector<float> row(width);
    const float rest = surface.position.y + 0.5f - float(surface.corner.y); // rounds to the nearest cell below
    uint16_t bottom = 0xFFFF, top = 0;
    for (int z = 0; z < size.y; ++z) {
        std::fill(row.begin(), row.end(), rest);
        for (const Row& wave : waves) {
            const double angle = wave.perVoxel * (double(surface.corner.z) + double(z) + 0.5);
            const auto sine = float(std::sin(angle)), cosine = float(std::cos(angle));
            const float* const a = wave.sine.data();
            const float* const b = wave.cosine.data();
            float* const out = row.data();
            for (std::size_t x = 0; x < width; ++x) out[x] += a[x] * cosine + b[x] * sine;
        }
        {
            int16_t* const heights = now.data();
            const float* const in = row.data();
            for (std::size_t x = 0; x < width; ++x) heights[x] = int16_t(int(std::min(std::max(in[x], 0.0f), 32767.0f)));
            std::copy(now.begin(), now.end(), surface.heights.begin() + z * size.x);
            if (z % kWaterBlock == 0) {
                lowest = now;
                highest = now;
            }
            int16_t *const lo = lowest.data(), *const hi = highest.data();
            for (std::size_t x = 0; x < width; ++x) lo[x] = std::min(lo[x], heights[x]);
            for (std::size_t x = 0; x < width; ++x) hi[x] = std::max(hi[x], heights[x]);
        }
        if (z % kWaterBlock != kWaterBlock - 1 && z + 1 != size.y) continue;
        for (int block = 0; block < blocks.x; ++block) {
            const int first = block * kWaterBlock, end = std::min(size.x, first + kWaterBlock);
            const auto lo = uint32_t(*std::min_element(lowest.begin() + first, lowest.begin() + end));
            const auto hi = uint32_t(*std::max_element(highest.begin() + first, highest.begin() + end));
            surface.blocks[std::size_t(block + blocks.x * (z / kWaterBlock))] = lo | hi << 16;
            bottom = std::min(bottom, uint16_t(lo));
            top = std::max(top, uint16_t(hi));
        }
    }
    std::size_t finer = 0;
    glm::ivec2 finerSize = blocks;
    for (int level = 1; level < kWaterLevels; ++level) {
        const glm::ivec2 coarser = (finerSize + 3) / 4;
        const std::size_t begin = surface.blocks.size();
        surface.blocks.resize(begin + std::size_t(coarser.x) * std::size_t(coarser.y), 0xFFFFu);
        for (int z = 0; z < finerSize.y; ++z)
            for (int x = 0; x < finerSize.x; ++x) {
                const uint32_t block = surface.blocks[finer + std::size_t(x + finerSize.x * z)];
                uint32_t& all = surface.blocks[begin + std::size_t(x / 4 + coarser.x * (z / 4))];
                all = std::min(all & 0xFFFFu, block & 0xFFFFu) | std::max(all & 0xFFFF0000u, block & 0xFFFF0000u);
            }
        finer = begin;
        finerSize = coarser;
    }
    surface.lowest = bottom;
    surface.highest = top;
    surface.revision = newRevision();
}

} // namespace

float waveHeight(const Water& water, const WavePhases& phases, glm::vec2 place) {
    double height = 0.0;
    for (std::size_t i = 0; i < kWaves; ++i) {
        const Way way = wayOf(water.waves[i]);
        if (way.amplitude > 0.0f) height += double(way.amplitude) * std::sin(way.perVoxel.x * double(place.x) + way.perVoxel.y * double(place.y) - phases[i]);
    }
    return float(height);
}

void moveWaves(World& world, float seconds) {
    entt::registry& registry = world.registryForSystems();
    for (const auto [entity, water] : registry.view<const Water>().each()) {
        if (!registry.all_of<WaterMotion>(entity)) registry.emplace<WaterMotion>(entity);
        WaterMotion& motion = registry.get<WaterMotion>(entity);
        WavePhases& phases = motion.phases;
        for (std::size_t i = 0; i < kWaves; ++i) {
            const Wave& wave = water.waves[i];
            phases[i] = std::remainder(phases[i] + double(seconds) * double(wave.speed) * kTurn / double(std::max(wave.length, 1e-3f)), kTurn);
        }
        motion.ripples = std::fmod(motion.ripples + double(seconds) * double(water.rippleSpeed), double(gpu::kRipplePeriod));
    }
}

void stopWaves(World& world) {
    world.registryForSystems().clear<WaterMotion>();
}

void updateWater(World& world) {
    entt::registry& registry = world.registryForSystems();
    std::vector<Entity> gone;
    for (const Entity entity : registry.view<const WaterSurface>())
        if (!registry.all_of<Water, WorldTransform>(entity) || registry.all_of<Hidden>(entity)) gone.push_back(entity);
    registry.remove<WaterSurface>(gone.begin(), gone.end());

    for (const auto [entity, water, pose] : registry.view<const Water, const WorldTransform>(entt::exclude<Hidden>).each()) {
        constexpr float kFarthest = 1e5f;
        const glm::vec3 position = glm::clamp(glm::vec3(pose.worldFromLocal[3]), -kFarthest, kFarthest);
        const WaterMotion* const motion = registry.try_get<WaterMotion>(entity);
        const WavePhases phases = motion ? motion->phases : WavePhases{};
        if (!registry.all_of<WaterSurface>(entity)) registry.emplace<WaterSurface>(entity);
        WaterSurface& surface = registry.get<WaterSurface>(entity);
        if (surface.revision != 0 && surface.water == water && surface.position == position && surface.phases == phases) continue;
        const glm::ivec3 middle(glm::floor(position + 0.5f));
        const glm::ivec3 area(water.width, water.depth, water.length);
        surface.corner = {middle.x - area.x / 2, middle.y - area.y, middle.z - area.z / 2};
        surface.size = {area.x, area.z};
        surface.water = water;
        surface.position = position;
        surface.phases = phases;
        fill(surface);
    }
}

namespace {
glm::ivec2 columnAt(glm::vec2 place) {
    return glm::ivec2(glm::floor(glm::clamp(place, -1e6f, 1e6f)));
}
} // namespace

std::optional<float> waterHeightAt(const World& world, glm::vec2 place) {
    std::optional<float> height;
    const glm::ivec2 column = columnAt(place);
    for (const auto [entity, surface] : world.registry().view<const WaterSurface>().each())
        if (surface.has(column) && surface.top(column) > surface.corner.y) height = std::max(height.value_or(-1e9f), float(surface.top(column)));
    return height;
}

bool isInWater(const World& world, glm::vec3 point) {
    const glm::ivec2 column = columnAt({point.x, point.z});
    for (const auto [entity, surface] : world.registry().view<const WaterSurface>().each())
        if (surface.has(column) && point.y >= float(surface.corner.y) && point.y < float(surface.top(column))) return true;
    return false;
}

} // namespace vx
