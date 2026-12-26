// Makes the example project examples/lighthouse, the acceptance test of design v3 1.1. Everything goes through the same
// commands as in the editor. The scripts are not made here: they are the files in examples/lighthouse/scripts.
#include "lighthouse.h"

#include "world_state.h"

#include "io/image_io.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

#include <glm/gtc/constants.hpp>

namespace vxtest {
namespace {

Uuid id(uint64_t n) { return Uuid{0x11687400e0004000ull, 0x8000000000000000ull + n}; }

// ---- noise --------------------------------------------------------------------------------------------

float random(int x, int y, int z, uint32_t seed) { // 0 to 1, always the same for the same place
    uint32_t h = seed * 0x9E3779B9u ^ uint32_t(x) * 0x85EBCA6Bu ^ uint32_t(y) * 0xC2B2AE35u ^ uint32_t(z) * 0x27D4EB2Fu;
    h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
    h = (h ^ (h >> 12)) * 0x297A2D39u;
    return float((h ^ (h >> 15)) >> 8) / 16777216.0f;
}
float smooth(float t) { return t * t * (3.0f - 2.0f * t); }
float smoothstep(float from, float to, float x) { return smooth(std::clamp((x - from) / (to - from), 0.0f, 1.0f)); }
// `period`: after so many it begins again, so that images fit together. 0: never.
float noise(float x, float y, uint32_t seed, int period = 0) {
    const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
    const float fx = smooth(x - float(x0)), fy = smooth(y - float(y0));
    const auto at = [&](int i, int j) { return period ? random((i % period + period) % period, (j % period + period) % period, 0, seed) : random(i, j, 0, seed); };
    return glm::mix(glm::mix(at(x0, y0), at(x0 + 1, y0), fx), glm::mix(at(x0, y0 + 1), at(x0 + 1, y0 + 1), fx), fy);
}

// ---- images -------------------------------------------------------------------------------------------

constexpr int kImage = 32; // pixels; 16 voxels wide

io::ImageRgba8 paint(const std::function<glm::vec3(int x, int y)>& color) {
    io::ImageRgba8 image{uint32_t(kImage), uint32_t(kImage), {}};
    for (int y = 0; y < kImage; ++y)
        for (int x = 0; x < kImage; ++x) {
            const glm::vec3 c = glm::clamp(color(x, y), 0.0f, 1.0f) * 255.0f + 0.5f;
            image.pixels.insert(image.pixels.end(), {uint8_t(c.r), uint8_t(c.g), uint8_t(c.b), uint8_t(255)});
        }
    return image;
}
float grain(int x, int y, uint32_t seed) { return random(x, y, 0, seed) - 0.5f; }

glm::vec3 bricks(int x, int y) {
    const int row = y / 8, shifted = (x + (row % 2) * 8) % kImage, column = shifted / 16;
    if (y % 8 == 7 || shifted % 16 == 15) return glm::vec3(0.62f + 0.06f * grain(x, y, 1));
    return glm::vec3(0.86f + 0.12f * (random(column, row, 0, 2) - 0.5f) + 0.05f * grain(x, y, 3));
}
glm::vec3 slabs(int x, int y) {
    const int size = 16, column = x / size, row = y / size;
    if (x % size == 0 || y % size == 0) return glm::vec3(0.34f);
    const float light = x % size == 1 || y % size == 1 ? 0.08f : 0.0f;
    return glm::vec3(0.52f + light + 0.08f * (random(column, row, 0, 4) - 0.5f) + 0.06f * grain(x, y, 5));
}
glm::vec3 rock(int x, int y) {
    const float big = noise(float(x) / 8.0f, float(y) / 8.0f, 6, 4), small = noise(float(x) / 3.2f, float(y) / 3.2f, 7, 10);
    const float crack = std::abs(noise(float(x) / 10.67f, float(y) / 10.67f, 8, 3) - 0.5f) < 0.035f ? 0.16f : 0.0f;
    return glm::vec3(0.44f, 0.43f, 0.42f) + 0.22f * (big - 0.5f) + 0.12f * (small - 0.5f) - crack;
}
glm::vec3 grass(int x, int y) {
    const float patch = noise(float(x) / 8.0f, float(y) / 8.0f, 9, 4) - 0.5f;
    return glm::vec3(0.36f, 0.56f, 0.22f) * (1.0f + 0.35f * patch + 0.35f * grain(x, y, 10));
}
glm::vec3 dirt(int x, int y) {
    const float patch = noise(float(x) / 5.33f, float(y) / 5.33f, 11, 6) - 0.5f;
    return glm::vec3(0.45f, 0.33f, 0.22f) * (1.0f + 0.3f * patch + 0.3f * grain(x, y, 12));
}
glm::vec3 grassSide(int x, int y) { // two pixels are a voxel: the grass hangs down over the dirt
    return y % 2 == 0 || random(x, y, 0, 13) < 0.35f ? grass(x, y) * 0.92f : dirt(x, y);
}
glm::vec3 sand(int x, int y) {
    const float wave = 0.5f + 0.5f * std::sin(glm::two_pi<float>() * (float(y) / 16.0f + 0.35f * std::sin(glm::two_pi<float>() * float(x) / 32.0f)));
    return glm::vec3(0.86f, 0.76f, 0.56f) * (1.0f + 0.05f * (wave - 0.5f) + 0.14f * grain(x, y, 14));
}
glm::vec3 planks(int x, int y) {
    const int plank = y / 8;
    if (y % 8 == 7) return glm::vec3(0.22f, 0.14f, 0.08f);
    const float line = noise(float(x) / 8.0f, float(y) * 1.1f, 15 + uint32_t(plank), 0);
    return glm::vec3(0.52f, 0.36f, 0.2f) * (0.85f + 0.22f * random(plank, 0, 0, 16) + 0.25f * (line - 0.5f));
}

// The normal map of an image whose dark places are deep, as joints and cracks are.
template <glm::vec3 (*kPaint)(int, int)> glm::vec3 relief(int x, int y) {
    const auto height = [](int i, int j) { return 1.5f * kPaint((i + kImage) % kImage, (j + kImage) % kImage).g; };
    const glm::vec3 normal(height(x - 1, y) - height(x + 1, y), height(x, y + 1) - height(x, y - 1), 1.0f); // green is up
    return glm::normalize(normal) * 0.5f + 0.5f;
}

// ---- shapes -------------------------------------------------------------------------------------------

// Asks for every cell of the box, which has its corners at lo and hi.
std::vector<VoxelRun> shape(glm::ivec3 lo, glm::ivec3 hi, const std::function<MaterialNumber(glm::ivec3)>& materialAt) {
    std::vector<VoxelRun> runs;
    for (int z = lo.z; z < hi.z; ++z)
        for (int y = lo.y; y < hi.y; ++y)
            for (int x = lo.x; x < hi.x; ++x) {
                const MaterialNumber material = materialAt({x, y, z});
                if (material == kAir) continue;
                const int start = x;
                while (x + 1 < hi.x && materialAt({x + 1, y, z}) == material) ++x;
                runs.push_back(runAt({start, y, z}, material, x + 1 - start));
            }
    return runs;
}

struct Look { // the numbers of the materials
    MaterialNumber white, red, slabs, rock, grass, dirt, sand, planks, metal, glass, lamp, coat, skin, dark, hat;
};

// Where the ground is. The lighthouse stands at kTower; a beach is in the south and rocks are in the north.
constexpr glm::ivec3 kTower{0, 16, -30};
constexpr int kSeaFloor = -32;
constexpr float kInside = 20.5f, kShaft = 9.0f; // radius of its walls, and of the hole for the lift

struct Ground {
    float height;
    bool isRock, isPath;
};
Ground groundAt(int x, int z) {
    const glm::vec2 from((float(x) + 0.5f) / 1.15f, float(z) + 0.5f - float(kTower.z));
    const float distance = glm::length(from) + 10.0f * (noise(float(x) / 45.0f, float(z) / 45.0f, 21) - 0.5f);
    const float south = smoothstep(-0.35f, 0.5f, from.y / std::max(glm::length(from), 1.0f));
    const float slope = glm::mix(0.5f, 0.17f, south);
    const float outside = std::max(distance - glm::mix(56.0f, 50.0f, south), 0.0f);
    float height = 16.0f - slope * outside;
    const float rough = smoothstep(0.0f, 30.0f, outside);
    height += rough * (glm::mix(13.0f, 2.5f, south) * (noise(float(x) / 17.0f, float(z) / 17.0f, 22) - 0.5f) + glm::mix(5.0f, 0.8f, south) * (noise(float(x) / 5.0f, float(z) / 5.0f, 23) - 0.5f));
    if (height < -6.0f) height = -6.0f + (height + 6.0f) * 2.0f; // it gets deep soon
    const float path = 9.0f * std::sin(float(z) / 28.0f);
    return {std::max(height, float(kSeaFloor)), south < 0.45f && outside > 6.0f, z > kTower.z + 20 && height > 3.0f && std::abs(float(x) + 0.5f - path * smoothstep(0.0f, 40.0f, float(z))) < 5.0f};
}

std::vector<VoxelRun> terrain(const Look& look) {
    struct Boulder {
        glm::vec3 middle, radius;
    };
    std::vector<Boulder> boulders{{{250, -20, -190}, {34, 58, 28}}, {{215, -24, -225}, {20, 42, 22}}, {{-290, -22, -60}, {30, 50, 40}}, {{-215, -26, 235}, {26, 44, 24}}, {{300, -24, 120}, {24, 38, 30}}};
    for (int i = 0; i < 26; ++i) { // along the rocky side
        const float angle = glm::two_pi<float>() * (0.27f + 0.46f * random(i, 0, 0, 31)), distance = 82.0f + 45.0f * random(i, 1, 0, 31), size = 4.0f + 8.0f * random(i, 2, 0, 31);
        const glm::ivec2 at(int(1.15f * distance * std::sin(angle)), kTower.z + int(distance * std::cos(angle)));
        boulders.push_back({{at.x, groundAt(at.x, at.y).height + size * 0.2f, at.y}, {size * 1.2f, size, size}});
    }

    // The bottom of the sea: whole chunks, which take no memory.
    std::vector<VoxelRun> runs;
    for (int z = -512; z < 512; ++z)
        for (int y = kSeaFloor - 32; y < kSeaFloor; ++y) runs.push_back(runAt({-512, y, z}, look.sand, 1024));
    constexpr glm::ivec2 kLo(-256, -200), kHi(256, 230);
    std::vector<Ground> grounds;
    for (int z = kLo.y; z < kHi.y; ++z)
        for (int x = kLo.x; x < kHi.x; ++x) grounds.push_back(groundAt(x, z));
    const auto land = shape({kLo.x, kSeaFloor, kLo.y}, {kHi.x, 40, kHi.y}, [&](glm::ivec3 c) -> MaterialNumber {
        const Ground& ground = grounds[std::size_t(c.x - kLo.x + (kHi.x - kLo.x) * (c.z - kLo.y))];
        const int top = int(std::floor(ground.height));
        if (c.y >= top) return kAir;
        if (c.y >= kTower.y - 2 && glm::length(glm::vec2(float(c.x - kTower.x) + 0.5f, float(c.z - kTower.z) + 0.5f)) < kShaft) return kAir; // under the lift
        if (ground.isRock || c.y < top - 14) return look.rock;
        if (ground.isPath && c.y == top - 1) return look.slabs;
        const float edge = 7.5f + 3.0f * (noise(float(c.x) / 13.0f, float(c.z) / 13.0f, 24) - 0.5f);
        if (ground.height < edge) return look.sand;
        return c.y == top - 1 ? look.grass : look.dirt;
    });
    runs.insert(runs.end(), land.begin(), land.end());
    for (std::size_t i = 0; i < boulders.size(); ++i) {
        const Boulder& b = boulders[i];
        const auto stone = shape(glm::ivec3(glm::floor(b.middle - b.radius * 1.2f)), glm::ivec3(glm::ceil(b.middle + b.radius * 1.2f)), [&](glm::ivec3 c) -> MaterialNumber {
            const glm::vec3 p = (glm::vec3(c) + 0.5f - b.middle) / b.radius;
            const float bumps = 0.35f * (noise(float(c.x + c.y) / 6.0f, float(c.z - c.y) / 6.0f, 40 + uint32_t(i)) - 0.5f);
            return glm::length(p) + bumps < 1.0f && c.y >= kSeaFloor ? look.rock : kAir;
        });
        runs.insert(runs.end(), stone.begin(), stone.end());
    }
    return runs;
}

// ---- the lighthouse. Its origin is the middle of its floor; the door is in the south, at +z --------------

constexpr int kGallery = 120, kRoof = 148, kPerTurn = 30;
constexpr float kFirstStep = 50.0f; // degrees after the door

float around(glm::ivec3 c) { // degrees from the door, 0 to 360, against the clock seen from above
    const float degrees = glm::degrees(std::atan2(float(c.x) + 0.5f, float(c.z) + 0.5f));
    return degrees < 0.0f ? degrees + 360.0f : degrees;
}
float after(float degrees, float from) { return std::fmod(degrees - from + 720.0f, 360.0f); }
bool isBeside(float degrees, float middle, float half) { return after(degrees, middle) < half || after(middle, degrees) < half; }

MaterialNumber towerAt(glm::ivec3 c, const Look& look) {
    const float r = glm::length(glm::vec2(float(c.x) + 0.5f, float(c.z) + 0.5f)), angle = around(c), outside = 28.0f - 4.0f * float(c.y) / float(kGallery);
    const MaterialNumber wall = (c.y + 240) / 24 % 2 == 0 ? look.white : look.red;
    if (c.y < 0) { // the foundation, with a hollow that the lift fills
        if (r < kShaft && c.y >= -2) return kAir;
        return r < 31.0f ? look.slabs : kAir;
    }
    if (c.y < kGallery) {
        const bool isGalleryFloor = c.y >= kGallery - 2;
        if (r >= kInside) {
            if (r < 34.0f && isGalleryFloor) return look.slabs;
            if (r >= outside) return c.y >= kGallery - 10 && r < outside + float(c.y - (kGallery - 10)) * 1.1f ? look.slabs : kAir; // holds the balcony
            if (c.z > 0 && c.x >= -7 && c.x < 7 && c.y < 26) return c.x < -6 || c.x >= 6 || c.y >= 25 ? look.planks : kAir; // the door frame
            for (const auto& [middle, bottom] : {std::pair{180.0f, 32}, {90.0f, 54}, {270.0f, 76}, {0.0f, 92}}) // windows
                if (c.y >= bottom && c.y < bottom + 12 && isBeside(angle, middle, 7.0f)) return r < outside - 1.5f && r >= outside - 2.5f ? look.glass : kAir;
            return wall;
        }
        if (r < kShaft) return kAir;
        const float since = after(angle, kFirstStep);
        if (isGalleryFloor && since < 85.0f) return look.planks;
        for (int turn = 0; turn < kGallery / kPerTurn; ++turn) {
            const int top = turn * kPerTurn + 1 + int(since / 360.0f * float(kPerTurn));
            if (c.y < top && c.y >= top - 3) return look.slabs;
        }
        return kAir;
    }
    if (c.y < kRoof) { // the room at the top, with a way to the balcony
        if (r >= 32.5f && r < 34.0f) return c.y == kGallery + 7 || (c.y < kGallery + 7 && std::fmod(angle, 12.0f) < 3.0f) ? look.metal : kAir;
        if (r < kInside || r >= 24.0f) return kAir;
        if (isBeside(angle, 100.0f, 17.0f) && c.y < kGallery + 22) return kAir;
        for (const float middle : {10.0f, 190.0f, 280.0f})
            if (isBeside(angle, middle, 22.0f) && c.y >= kGallery + 8 && c.y < kGallery + 22) return r >= 22.0f && r < 23.0f ? look.glass : kAir;
        return look.white;
    }
    if (c.y < kRoof + 2) return r < 26.0f ? look.slabs : kAir;
    if (c.y < kRoof + 34) { // the lantern
        if (r >= 13.0f && r < 15.0f && std::fmod(angle + 26.5f, 45.0f) < 8.0f) return look.metal; // not in front of the lamp while it stands still
        return r >= 13.0f && r < 14.0f ? look.glass : kAir;
    }
    const int up = c.y - (kRoof + 34);
    if (float(up) < 17.0f) return r < 18.0f - float(up) * 1.05f ? look.red : kAir;
    return r < 1.5f ? look.metal : kAir;
}

MaterialNumber lampAt(glm::ivec3 c, const Look& look) { // turns around its origin; it shines towards -z and +z
    const float r = glm::length(glm::vec2(float(c.x) + 0.5f, float(c.z) + 0.5f));
    if (c.y < -5) return r < 2.0f ? look.metal : kAir;
    const bool isLens = std::abs(float(c.x) + 0.5f) < 3.6f && c.y >= -3 && c.y < 4;
    if (std::abs(float(c.z) + 0.5f) >= 5.0f) return isLens ? look.lamp : kAir;
    return r < 5.5f ? look.metal : kAir;
}

MaterialNumber walkerAt(glm::ivec3 c, const Look& look) { // 6 x 18 x 4, looks towards -z
    const bool isBody = c.x >= -3 && c.x < 3;
    if (!isBody) return kAir;
    if (c.y < 2) return c.x == -1 || c.x == 0 ? MaterialNumber(kAir) : look.dark; // boots
    if (c.y < 6) return (c.x == -1 || c.x == 0) || c.z < -1 || c.z > 0 ? MaterialNumber(kAir) : look.dark;
    if (c.y < 13) {
        const bool isArm = c.x == -3 || c.x == 2;
        if (isArm) return c.z < -1 || c.z > 0 ? MaterialNumber(kAir) : c.y == 6 ? look.skin : look.coat;
        return c.y == 11 && c.z == -2 ? look.white : look.coat;
    }
    if (c.x < -2 || c.x >= 2) return kAir;
    if (c.y < 16) return c.y == 15 && c.z == -2 && (c.x == -2 || c.x == 1) ? look.dark : c.y == 13 && c.z == -2 ? look.white : look.skin; // eyes and beard
    return look.hat;
}

} // namespace

void buildLighthouse(World& world) {
    const auto apply = [&](const Command& command) { mustApply(world, command); };
    uint64_t next = 100;
    const auto image = [&](const char* name, glm::vec3 (*paintAt)(int, int)) {
        const Uuid made = id(next++);
        apply(CreateImage{made, name, io::imageFrom(io::encodePng(paint(paintAt)))});
        return made;
    };
    const auto material = [&](const char* name, MaterialAsset look) {
        const MaterialNumber number = world.nextMaterialNumber();
        apply(CreateMaterial{id(next++), name, number, look});
        return number;
    };
    const auto textured = [&](const char* name, glm::vec3 tint, float roughness, Uuid all, Uuid bumps = {}) {
        MaterialAsset look{.albedo = tint, .roughness = roughness};
        look.images[std::size_t(Side::Top)] = all;
        look.bumps[std::size_t(Side::Top)] = bumps;
        return material(name, look);
    };
    next = 100;
    const Uuid brickImage = image("bricks.png", bricks), slabImage = image("slabs.png", slabs), rockImage = image("rock.png", rock), grassImage = image("grass top.png", grass),
               grassSideImage = image("grass side.png", grassSide), dirtImage = image("dirt.png", dirt), sandImage = image("sand.png", sand), plankImage = image("planks.png", planks),
               brickRelief = image("bricks relief.png", relief<bricks>), slabRelief = image("slabs relief.png", relief<slabs>), rockRelief = image("rock relief.png", relief<rock>),
               plankRelief = image("planks relief.png", relief<planks>);
    next = 1;
    Look look{};
    look.white = textured("White bricks", {0.95f, 0.93f, 0.9f}, 0.8f, brickImage, brickRelief);
    look.red = textured("Red bricks", {0.75f, 0.13f, 0.1f}, 0.8f, brickImage, brickRelief);
    look.slabs = textured("Stone", {0.85f, 0.85f, 0.88f}, 0.85f, slabImage, slabRelief);
    look.rock = textured("Rock", {0.8f, 0.8f, 0.82f}, 0.9f, rockImage, rockRelief);
    MaterialAsset meadow{.albedo = glm::vec3(1.0f), .roughness = 0.95f, .layout = TextureLayout::TopSidesBottom};
    meadow.images[std::size_t(Side::Top)] = grassImage;
    meadow.images[std::size_t(Side::South)] = grassSideImage;
    meadow.images[std::size_t(Side::Bottom)] = dirtImage;
    look.grass = material("Grass", meadow);
    look.dirt = textured("Dirt", glm::vec3(1.0f), 0.95f, dirtImage);
    look.sand = textured("Sand", glm::vec3(1.0f), 0.95f, sandImage);
    look.planks = textured("Planks", glm::vec3(1.0f), 0.7f, plankImage, plankRelief);
    look.metal = material("Metal", {.albedo = {0.12f, 0.13f, 0.15f}, .roughness = 0.4f, .metallic = 0.6f});
    look.glass = material("Glass", {.albedo = {0.85f, 0.95f, 0.95f}, .roughness = 0.05f, .transmission = 0.92f, .tintDistance = 20.0f, .bending = 1.5f, .castsCaustics = false});
    look.lamp = material("Lamp", {.albedo = {1.0f, 0.88f, 0.6f}, .roughness = 0.4f, .emission = 8.0f});
    look.coat = material("Coat", {.albedo = {0.9f, 0.62f, 0.06f}, .roughness = 0.6f});
    look.skin = material("Skin", {.albedo = {0.8f, 0.55f, 0.42f}, .roughness = 0.7f});
    look.dark = material("Boots", {.albedo = {0.05f, 0.05f, 0.07f}, .roughness = 0.5f});
    look.hat = material("Hat", {.albedo = {0.75f, 0.5f, 0.04f}, .roughness = 0.6f});
    const MaterialNumber water = material("Water", {.albedo = {0.07f, 0.32f, 0.4f}, .roughness = 0.12f, .transmission = 0.85f, .tintDistance = 26.0f, .bending = 1.33f});

    const auto script = [&](uint64_t n, const char* path) {
        apply(CreateScript{id(n), path});
        return id(n);
    };
    const Uuid lampScript = script(200, "lamp.lua"), playerScript = script(201, "player.lua"), doorScript = script(202, "door.lua"), liftScript = script(203, "lift.lua"), seaScript = script(204, "sea.lua"), dayScript = script(205, "day.lua");

    // ---- the groups ----------------------------------------------------------------------------
    const auto define = [&](uint64_t n, const char* name, const std::vector<VoxelRun>& runs) {
        VoxelVolume volume;
        applyRuns(volume, runs);
        apply(CreateDefinition{id(n), name, encodeVolume(volume), {}});
        return id(n);
    };
    const auto everywhere = [&](MaterialNumber (*at)(glm::ivec3, const Look&)) { return [&look, at](glm::ivec3 c) { return at(c, look); }; };
    const Uuid door = define(300, "Door", shape({-6, 0, -1}, {6, 25, 1}, [&](glm::ivec3 c) { return c.x >= 3 && c.x < 5 && c.y >= 11 && c.y < 13 ? look.metal : look.planks; }));
    const Uuid lift = define(301, "Lift", shape({-9, -2, -9}, {9, 0, 9}, [&](glm::ivec3 c) -> MaterialNumber {
        const float r = glm::length(glm::vec2(float(c.x) + 0.5f, float(c.z) + 0.5f));
        return r < 8.0f ? (r < 6.5f ? look.planks : look.metal) : kAir;
    }));
    const Uuid lamp = define(302, "Lamp", shape({-7, -20, -7}, {7, 6, 7}, everywhere(lampAt)));
    const Uuid tower = define(303, "Lighthouse", shape({-35, -14, -35}, {35, 205, 35}, everywhere(towerAt)));
    const Uuid walker = define(304, "Walker", shape({-3, 0, -2}, {3, 18, 2}, everywhere(walkerAt)));

    apply(SetComponent{door, Scripts{{{doorScript, {{"who", id(405)}}}}}, door});
    apply(SetComponent{lift, Scripts{{{liftScript, {}}}}, lift});
    apply(SetComponent{lamp, Scripts{{{lampScript, {}}}}, lamp});
    const SpotLight beam{.color = {1.0f, 0.86f, 0.6f}, .intensity = 14.0f, .range = 1100.0f, .innerAngle = glm::radians(6.0f), .outerAngle = glm::radians(9.0f), .important = true};
    const glm::quat down = glm::angleAxis(glm::radians(-14.0f), glm::vec3(1, 0, 0));
    apply(CreateEntity{id(310), {Name{"Beam"}, Transform{{0, 0, -7.5f}, down}, beam}, lamp});
    apply(CreateEntity{id(311), {Name{"Beam to the other side"}, Transform{{0, 0, 7.5f}, glm::angleAxis(glm::pi<float>(), glm::vec3(0, 1, 0)) * down}, beam}, lamp});

    apply(CreateEntity{id(320), {Name{"Door"}, at({0, 0, 24}), GroupRef{door}}, tower});
    apply(CreateEntity{id(321), {Name{"Lift"}, at({0, 0, 0}), GroupRef{lift}}, tower});
    apply(CreateEntity{id(322), {Name{"Lamp"}, at({0, kRoof + 22, 0}), GroupRef{lamp}}, tower});
    const PointLight warm{.color = {1.0f, 0.7f, 0.4f}, .intensity = 5.0f, .range = 70.0f};
    apply(CreateEntity{id(323), {Name{"Light at the door"}, at({0, 32, 32}), warm}, tower});
    apply(CreateEntity{id(324), {Name{"Light at the stairs"}, at({0, 30, 0}), warm}, tower});
    apply(CreateEntity{id(325), {Name{"Light further up"}, at({0, 82, 0}), warm}, tower});
    apply(CreateEntity{id(326), {Name{"Light at the top"}, at({0, 143, 0}), warm}, tower});

    // ---- the scene -------------------------------------------------------------------------------
    setVoxels(world, {}, terrain(look));
    apply(CreateEntity{id(400), {Name{"Scene settings"}, Environment{.skyTop = {0.08f, 0.13f, 0.3f}, .skyBottom = {0.62f, 0.4f, 0.32f}, .ambient = 0.55f, .visibility = 3500.0f,
                                                                                    .sky = SkyKind::Realistic, .skyBrightness = 2.0f, .timeOfDay = 17.4f},
                                      Scripts{{{dayScript, {}}}}}});
    apply(CreateEntity{id(401), {Name{"Camera"}, Transform{{42, 62, 214}, glm::angleAxis(glm::radians(12.0f), glm::vec3(0, 1, 0)) * glm::angleAxis(glm::radians(4.0f), glm::vec3(1, 0, 0))}, Camera{.fovY = 1.0f}, ActiveCamera{}, kNewCameraEffects,
                                      FollowCamera{.target = id(405), .distance = 55.0f, .height = 16.0f}}});
    apply(CreateEntity{id(402), {Name{"Sun"}, Transform{{}, glm::angleAxis(glm::radians(-62.0f), glm::vec3(0, 1, 0)) * glm::angleAxis(glm::radians(-13.0f), glm::vec3(1, 0, 0))}, SunLight{{1.0f, 0.95f, 0.88f}, 4.0f}}});
    apply(CreateEntity{id(403), {Name{"Lighthouse"}, at(kTower), GroupRef{tower}}});
    const int beach = 104;
    const int startX = int(9.0f * std::sin(float(beach) / 28.0f));
    apply(SetComponent{walker, Character{.width = 6.0f, .height = 18.0f, .jumpHeight = 12.0f, .stepHeight = 2.0f}, walker});
    apply(SetComponent{walker, Scripts{{{playerScript, {{"dust", id(407)}}}}}, walker});
    Water sea{.width = 1024, .length = 1024, .depth = 32, .material = world.materialId(water), .rippleStrength = 0.35f, .rippleSize = 9.0f};
    sea.waves[0] = {3.0f, 95.0f, 15.0f, glm::radians(-15.0f)};
    sea.waves[1] = {1.6f, 41.0f, 10.0f, glm::radians(28.0f)};
    sea.waves[2] = {1.0f, 23.0f, 7.0f, glm::radians(-50.0f)};
    sea.waves[3] = {0.0f, 32.0f, 8.0f, 0.0f};
    apply(CreateEntity{id(404), {Name{"Sea"}, Transform{}, sea, Scripts{{{seaScript, {}}}}}});
    apply(CreateEntity{id(405), {Name{"Walker"}, at({startX, int(groundAt(startX, beach).height) + 1, beach}), GroupRef{walker}}});
    apply(CreateEntity{id(406), {Name{"Spray"}, Transform{}, ParticleEmitter{.source = ParticleSource::Shore, .water = id(404), .rate = 1.2f, .lifetime = 0.9f, .size = 0.7f, .speed = 15.0f, .spread = 0.7f, .gravity = 0.6f,
                                                                            .startColor = {0.95f, 0.97f, 1.0f}, .endColor = {0.6f, 0.75f, 0.85f}, .contact = ParticleContact::Disappear}}});
    apply(CreateEntity{id(407), {Name{"Dust"}, at({startX, 12, beach - 20}), ParticleEmitter{.emitting = false, .rate = 0.0f, .lifetime = 1.2f, .size = 0.6f, .speed = 32.0f, .spread = 0.8f, .startColor = {0.86f, 0.74f, 0.52f},
                                                                                             .endColor = {0.6f, 0.5f, 0.36f}, .contact = ParticleContact::Stop}}});
}

} // namespace vxtest
