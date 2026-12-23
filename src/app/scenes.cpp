#include "app/scenes.h"

#include "core/voxel_ops.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <thread>
#include <vector>

namespace vx::app {
namespace {

// ---- palette ------------------------------------------------------------------------------------

enum Voxel : uint8_t {
    kAir, kGrass, kDirt, kStone, kSnow, kSand, kWater, kWood, kLeaves,
    kBrick, kGold, kSteel, kLamp, kWhite, kRed, kBlue
};

struct NamedMaterial {
    const char* name;
    MaterialAsset value;
};
// In the order of Voxel: material i fills palette slot i + 1.
const NamedMaterial kMaterials[]{
    //          albedo                 roughness metallic emission
    {"Grass", {{0.16f, 0.32f, 0.07f}, 0.95f, 0.0f, 0.0f}},
    {"Dirt", {{0.25f, 0.15f, 0.08f}, 1.0f, 0.0f, 0.0f}},
    {"Stone", {{0.30f, 0.30f, 0.31f}, 0.85f, 0.0f, 0.0f}},
    {"Snow", {{0.85f, 0.88f, 0.92f}, 0.6f, 0.0f, 0.0f}},
    {"Sand", {{0.60f, 0.48f, 0.28f}, 0.9f, 0.0f, 0.0f}},
    {"Water", {{0.03f, 0.14f, 0.24f}, 0.08f, 0.0f, 0.0f}},
    {"Wood", {{0.22f, 0.12f, 0.06f}, 0.8f, 0.0f, 0.0f}},
    {"Leaves", {{0.08f, 0.24f, 0.05f}, 0.9f, 0.0f, 0.0f}},
    {"Brick", {{0.48f, 0.16f, 0.10f}, 0.8f, 0.0f, 0.0f}},
    {"Gold", {{1.00f, 0.72f, 0.29f}, 0.25f, 1.0f, 0.0f}},
    {"Steel", {{0.56f, 0.57f, 0.58f}, 0.35f, 1.0f, 0.0f}},
    {"Lamp", {{1.00f, 0.62f, 0.25f}, 1.0f, 0.0f, 6.0f}},
    {"White", {{0.80f, 0.80f, 0.80f}, 0.7f, 0.0f, 0.0f}},
    {"Red", {{0.60f, 0.05f, 0.05f}, 0.4f, 0.0f, 0.0f}},
    {"Blue", {{0.06f, 0.14f, 0.55f}, 0.4f, 0.0f, 0.0f}},
};
const NamedMaterial kGlass{"Glass", {.albedo = {0.75f, 0.9f, 0.85f}, .roughness = 0.05f, .transmission = 0.95f, .tintDistance = 16.0f}};

// ---- shapes --------------------------------------------------------------------------------------

// A grid of a fixed size to build something in, with cells from (0, 0, 0) on. What sticks out is cut off.
class Canvas {
public:
    // Cell `pivot` ends up at the position of the entity.
    explicit Canvas(glm::ivec3 size, glm::ivec3 pivot = {}) : size_(size), pivot_(pivot) {}

    glm::ivec3 size() const { return size_; }
    void put(int x, int y, int z, uint8_t material) {
        const glm::ivec3 p(x, y, z);
        if (glm::any(glm::lessThan(p, glm::ivec3(0))) || glm::any(glm::greaterThanEqual(p, size_))) return;
        const glm::ivec3 cell = p - pivot_;
        if (const ChunkCoord coord = chunkOf(cell); !chunk_ || coord != coord_) {
            coord_ = coord;
            chunk_ = &model_.chunks[coord];
        }
        chunk_->cells[indexInChunk(cell)] = material;
    }
    void box(glm::ivec3 lo, glm::ivec3 size, uint8_t material) {
        for (int z = 0; z < size.z; ++z)
            for (int y = 0; y < size.y; ++y)
                for (int x = 0; x < size.x; ++x) put(lo.x + x, lo.y + y, lo.z + z, material);
    }
    void sphere(glm::vec3 center, float radius, uint8_t material) {
        const glm::ivec3 lo(glm::floor(center - radius)), hi(glm::ceil(center + radius));
        for (int z = lo.z; z <= hi.z; ++z)
            for (int y = lo.y; y <= hi.y; ++y)
                for (int x = lo.x; x <= hi.x; ++x)
                    if (glm::distance(glm::vec3(x, y, z) + 0.5f, center) <= radius) put(x, y, z, material);
    }
    void join(Canvas& other) { // no chunk may exist in both
        model_.chunks.merge(other.model_.chunks);
    }
    VoxelModel take() {
        rebuildDerived(model_);
        return std::move(model_);
    }

private:
    VoxelModel model_;
    glm::ivec3 size_, pivot_;
    ChunkCoord coord_{};
    Chunk* chunk_ = nullptr;
};

// ---- terrain ------------------------------------------------------------------------------------

float hash01(int x, int z) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(z) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xFFFFFFu) / 16777215.0f;
}

float valueNoise(float x, float z) {
    const float fx = std::floor(x), fz = std::floor(z);
    const int ix = static_cast<int>(fx), iz = static_cast<int>(fz);
    const auto smooth = [](float t) { return t * t * (3.0f - 2.0f * t); };
    const float tx = smooth(x - fx), tz = smooth(z - fz);
    const float a = std::lerp(hash01(ix, iz), hash01(ix + 1, iz), tx);
    const float b = std::lerp(hash01(ix, iz + 1), hash01(ix + 1, iz + 1), tx);
    return std::lerp(a, b, tz);
}

constexpr int kWaterLevel = 52;

int terrainHeight(int x, int z) {
    const auto fx = static_cast<float>(x), fz = static_cast<float>(z);
    float height = 0.0f, amplitude = 1.0f, frequency = 1.0f / 160.0f, total = 0.0f;
    for (int octave = 0; octave < 5; ++octave) {
        height += amplitude * valueNoise(fx * frequency + 17.3f, fz * frequency + 5.1f);
        total += amplitude;
        amplitude *= 0.48f;
        frequency *= 2.03f;
    }
    height /= total;
    const float distance = glm::length(glm::vec2(fx - 256.0f, fz - 256.0f)) / 256.0f;
    const float rim = glm::smoothstep(0.45f, 1.0f, distance); // mountains around a valley
    const float valley = 34.0f + height * 58.0f;
    const float mountains = 60.0f + height * height * 330.0f;
    return static_cast<int>(std::lerp(valley, mountains, rim));
}

VoxelModel buildTerrain() {
    constexpr int kSide = 512;
    std::vector<int> heights(std::size_t(kSide) * kSide);
    std::vector<Canvas> layers; // one chunk thick each, so that threads can fill them side by side
    constexpr int kLayer = int(gpu::kChunk);
    for (int z = 0; z < kSide; z += kLayer) layers.emplace_back(glm::ivec3(kSide), glm::ivec3(kSide / 2, 0, kSide / 2));
    const auto buildLayers = [&](std::size_t begin, std::size_t end) {
        std::vector<int> rowTop(kSide);
        for (int z = int(begin) * kLayer; z < int(end) * kLayer; ++z) {
            int tallest = kWaterLevel;
            for (int x = 0; x < kSide; ++x) {
                rowTop[std::size_t(x)] = std::min(terrainHeight(x, z), kSide - 40);
                heights[std::size_t(x + kSide * z)] = rowTop[std::size_t(x)];
                tallest = std::max(tallest, rowTop[std::size_t(x)]);
            }
            for (int y = 0; y <= tallest; ++y) {
                for (int x = 0; x < kSide; ++x) {
                    const int top = rowTop[std::size_t(x)], depth = top - y;
                    uint8_t material = kAir;
                    if (depth < 0) material = y <= kWaterLevel ? kWater : kAir;
                    else if (depth > 4) material = kStone;
                    else if (top <= kWaterLevel + 2) material = kSand;
                    else if (top > 190) material = kSnow;
                    else if (top > 140) material = kStone;
                    else material = depth == 0 ? kGrass : kDirt;
                    if (material != kAir) layers[std::size_t(z / kLayer)].put(x, y, z, material);
                }
            }
        }
    };
    const uint32_t workers = std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    std::vector<std::thread> threads;
    for (uint32_t i = 0; i < workers; ++i) threads.emplace_back(buildLayers, layers.size() * i / workers, layers.size() * (i + 1) / workers);
    for (std::thread& thread : threads) thread.join();
    Canvas m(glm::ivec3(kSide), glm::ivec3(kSide / 2, 0, kSide / 2));
    for (Canvas& layer : layers) m.join(layer);

    const auto ground = [&](int x, int z) { return heights[std::size_t(x + kSide * z)]; };

    // Trees on grass, on a jittered grid.
    for (int gz = 1; gz < kSide / 18 - 1; ++gz) {
        for (int gx = 1; gx < kSide / 18 - 1; ++gx) {
            if (hash01(gx * 7 + 1, gz * 13 + 5) < 0.45f) continue;
            const int x = gx * 18 + int(hash01(gx, gz) * 12.0f);
            const int z = gz * 18 + int(hash01(gz, gx) * 12.0f);
            const int y = ground(x, z);
            const bool clearing = std::abs(x - 256) < 60 && std::abs(z - 256) < 60;
            if (y <= kWaterLevel + 2 || y > 130 || clearing) continue;
            const int trunk = 7 + int(hash01(x, z) * 7.0f);
            const float crown = 4.0f + hash01(z, x) * 3.0f;
            m.box({x, y, z}, {2, trunk, 2}, kWood);
            m.sphere(glm::vec3(x + 1, y + trunk + 1, z + 1), crown, kLeaves);
            m.sphere(glm::vec3(x + 1, float(y + trunk) + crown * 0.8f, z + 1), crown * 0.7f, kLeaves);
        }
    }

    // A small shrine in the clearing: shows metals, emission and sharp shadows.
    const int base = std::max(ground(256, 256), kWaterLevel) + 4;
    for (int z = 212; z < 300; ++z)
        for (int x = 212; x < 300; ++x)
            for (int y = std::min(ground(x, z), base); y < base; ++y) m.put(x, y, z, kStone);
    m.box({212, base, 212}, {88, 2, 88}, kWhite);
    m.box({216, base + 2, 216}, {80, 1, 80}, kStone);
    m.box({228, base + 3, 228}, {56, 2, 56}, kWhite);
    for (const glm::ivec2 corner : {glm::ivec2{230, 230}, {276, 230}, {230, 276}, {276, 276}}) {
        m.box({corner.x, base + 5, corner.y}, {6, 34, 6}, kBrick);
        m.box({corner.x - 1, base + 5, corner.y - 1}, {8, 2, 8}, kWhite);
        m.box({corner.x - 1, base + 37, corner.y - 1}, {8, 2, 8}, kWhite);
        m.box({corner.x + 2, base + 2, corner.y + (corner.y < 256 ? -8 : 12)}, {2, 9, 2}, kSteel);
        m.box({corner.x + 1, base + 11, corner.y + (corner.y < 256 ? -9 : 11)}, {4, 4, 4}, kLamp);
    }
    m.box({226, base + 39, 226}, {60, 3, 60}, kWhite);
    for (int step = 0; step < 14; ++step)
        m.box({226 + step * 2, base + 42 + step, 226 + step * 2}, {60 - step * 4, 1, 60 - step * 4}, kBrick);
    m.box({248, base + 5, 248}, {16, 6, 16}, kSteel);
    m.sphere({256.0f, float(base) + 20.0f, 256.0f}, 9.5f, kGold);

    return m.take();
}

// Small, quick to render, and touches every feature the golden images should guard.
VoxelModel buildTestModel() {
    Canvas m({48, 40, 56}, {24, 0, 28});
    m.box({0, 0, 0}, {48, 2, 56}, kWhite);
    for (int i = 0; i < 12; ++i)
        for (int k = 0; k < 14; ++k)
            if ((i + k) % 2 == 0) m.box({i * 4, 1, k * 4}, {4, 1, 4}, kStone);
    for (int material = 1; material < 16; ++material) { // one post per palette entry
        const int column = (material - 1) % 5, row = (material - 1) / 5;
        m.box({4 + column * 9, 2, 6 + row * 9}, {4, 4 + row * 5, 4}, uint8_t(material));
    }
    m.sphere({13.0f, 10.0f, 43.0f}, 8.0f, kGold);
    m.sphere({35.0f, 9.0f, 44.0f}, 7.0f, kRed);
    m.box({0, 2, 0}, {48, 24, 2}, kBlue);
    m.box({18, 10, 0}, {10, 8, 2}, kAir); // a window in the back wall
    m.put(24, 2, 45, kSteel);             // a single voxel
    return m.take();
}

// ---- entities and assets ------------------------------------------------------------------------

// Fills a World through commands. Built-in scenes get fixed ids, so that they look exactly the same every
// time (overlapping models are ordered by id); real projects get random ones.
class SceneBuilder {
public:
    explicit SceneBuilder(World& world, bool fixedIds = true) : world_(world), fixedIds_(fixedIds) {}

    Uuid add(const char* name, std::vector<AnyComponent> components, Uuid parent = {}) {
        const Uuid id = nextId();
        components.insert(components.begin(), {Name{name}, Hierarchy{parent, order_++}});
        apply(CreateEntity{id, std::move(components)});
        return id;
    }
    Uuid material(const NamedMaterial& material) {
        const Uuid id = nextId();
        apply(CreateMaterial{id, material.name, material.value});
        return id;
    }
    void addMaterial(const NamedMaterial& m) { materials_.push_back(material(m)); } // in the next palette slot
    void addAllMaterials() {
        for (const NamedMaterial& m : kMaterials) addMaterial(m);
    }
    Uuid model(VoxelModel model, const char* name) { // with material i in slot i + 1
        const Uuid id = nextId();
        create(id, std::move(model), name);
        return id;
    }
    void looseVoxels(VoxelModel model) { create(kLooseModel, std::move(model), "Loose voxels"); }

private:
    void create(Uuid id, VoxelModel model, const char* name) {
        for (std::size_t i = 0; i < materials_.size(); ++i) model.palette[i + 1] = materials_[i];
        apply(CreateModel{id, name, encodeModel(model)});
    }
    Uuid nextId() { return fixedIds_ ? Uuid{0x5ce9e00000004000ull, 0x8000000000000000ull + ++lastId_} : generateUuid(); }
    void apply(const Command& command) {
        const ApplyResult result = world_.apply(command);
        if (!result.ok) throw std::logic_error("built-in scene: " + result.error);
    }

    World& world_;
    bool fixedIds_;
    uint64_t lastId_ = 0;
    uint32_t order_ = 0;
    std::vector<Uuid> materials_;
};

Transform lookingAt(glm::vec3 position, glm::vec3 target) {
    return {position, glm::quatLookAt(glm::normalize(target - position), glm::vec3(0, 1, 0))};
}
Transform at(glm::vec3 position) {
    return {position, {1, 0, 0, 0}};
}

void buildDefaultScene(World& world) {
    SceneBuilder scene(world);
    scene.addAllMaterials();
    scene.looseVoxels(buildTerrain());
    scene.add("Scene settings", {Environment{{0.20f, 0.42f, 0.85f}, {0.75f, 0.78f, 0.80f}, 0.9f}});
    scene.add("Camera", {lookingAt({96.0f, 142.0f, 138.0f}, {0.0f, 84.0f, 0.0f}), Camera{}, ActiveCamera{}});
    scene.add("Sun", {lookingAt({140.0f, 170.0f, 60.0f}, {0.0f, 0.0f, 0.0f}), SunLight{{1.0f, 0.93f, 0.82f}, 4.0f}});
    scene.add("Shrine light", {at({0.0f, 102.0f, 18.0f}), PointLight{{1.0f, 0.65f, 0.35f}, 12.0f, 90.0f}});
}

void buildTestScene(World& world) {
    SceneBuilder scene(world);
    scene.addAllMaterials();
    const Uuid model = scene.model(buildTestModel(), "Test model");
    scene.add("Scene settings", {Environment{{0.20f, 0.42f, 0.85f}, {0.75f, 0.78f, 0.80f}, 0.8f}});
    scene.add("Camera", {lookingAt({4.0342f, 42.4000f, 54.2738f}, {0.4772f, 4.0000f, 1.0258f}), Camera{0.8f, 800.0f}, ActiveCamera{}});
    scene.add("Sun", {lookingAt({20.4012f, 96.0000f, 84.0939f}, {0.0f, 0.0f, 0.0f}), SunLight{{1.0f, 0.95f, 0.88f}, 2.5f}});
    const Uuid rig = scene.add("Rig", {at({3.0f, 0.0f, -2.0f})}); // so that the image covers parents too
    scene.add("Model", {at({-3.0f, 0.0f, 2.0f}), VoxelModelRef{model}}, rig);
    scene.add("Red light", {at({-17.4f, 14.4f, 8.4f}), PointLight{{1.0f, 0.2f, 0.1f}, 10.0f, 48.0f}}, rig);
    scene.add("Blue light", {at({13.0f, 11.2f, -7.6f}), PointLight{{0.1f, 0.3f, 1.0f}, 10.0f, 48.0f}}, rig);
}

// ---- several groups: 19 entities that share 4 models (the performance target of design v2 2) -------

Canvas standing(glm::ivec3 size) { // on the position of the entity
    return Canvas(size, {size.x / 2, 0, size.z / 2});
}
VoxelModel buildGround(glm::ivec3 size, uint8_t top, uint8_t below) {
    Canvas m(size, {size.x / 2, size.y, size.z / 2}); // its surface is at height 0
    m.box({0, 0, 0}, {size.x, size.y - 1, size.z}, below);
    m.box({0, size.y - 1, 0}, {size.x, 1, size.z}, top);
    return m.take();
}
VoxelModel buildTree() {
    Canvas m = standing({40, 64, 40});
    m.box({18, 0, 18}, {4, 34, 4}, kWood);
    m.sphere({20.0f, 42.0f, 20.0f}, 16.0f, kLeaves);
    m.sphere({20.0f, 54.0f, 20.0f}, 9.5f, kLeaves);
    return m.take();
}
VoxelModel buildHouse() {
    Canvas m = standing({80, 72, 64});
    m.box({4, 0, 4}, {72, 40, 56}, kBrick);
    m.box({8, 2, 8}, {64, 38, 48}, kAir);
    m.box({4, 0, 4}, {72, 2, 56}, kWood);
    m.box({34, 2, 56}, {12, 24, 4}, kAir);                                          // door
    for (const int x : {12, 54}) m.box({x, 14, 56}, {14, 12, 4}, kAir);             // windows
    for (int i = 0; i < 30; ++i) m.box({i, 40 + i, 0}, {80 - 2 * i, 1, 64}, kRed);  // roof
    m.box({38, 34, 28}, {4, 4, 4}, kLamp);
    return m.take();
}
VoxelModel buildLamp() {
    Canvas m = standing({12, 48, 12});
    m.box({3, 0, 3}, {6, 2, 6}, kSteel);
    m.box({5, 2, 5}, {2, 36, 2}, kSteel);
    m.box({2, 38, 2}, {8, 8, 8}, kLamp);
    return m.take();
}
VoxelModel buildRock() {
    Canvas m = standing({32, 20, 32});
    m.sphere({15.0f, 5.0f, 15.0f}, 13.0f, kStone);
    m.sphere({22.0f, 4.0f, 20.0f}, 8.0f, kStone);
    return m.take();
}

void buildModelsScene(World& world) {
    SceneBuilder scene(world);
    scene.addAllMaterials();
    scene.looseVoxels(buildGround({384, 16, 384}, kGrass, kDirt));
    const Uuid tree = scene.model(buildTree(), "Tree"), house = scene.model(buildHouse(), "House");
    const Uuid lamp = scene.model(buildLamp(), "Street lamp"), rock = scene.model(buildRock(), "Rock");
    scene.add("Scene settings", {Environment{{0.20f, 0.42f, 0.85f}, {0.75f, 0.78f, 0.80f}, 0.9f}});
    scene.add("Camera", {lookingAt({120.0f, 110.0f, 230.0f}, {-10.0f, 14.0f, 0.0f}), Camera{}, ActiveCamera{}});
    scene.add("Sun", {lookingAt({120.0f, 190.0f, 90.0f}, {0.0f, 0.0f, 0.0f}), SunLight{{1.0f, 0.93f, 0.82f}, 4.0f}});
    const auto place = [&](const char* name, Uuid model, std::initializer_list<glm::vec3> positions) {
        for (const glm::vec3 position : positions) scene.add(name, {at(position), VoxelModelRef{model}});
    };
    place("House", house, {{-70, 0, -40}, {50, 0, -60}, {-60, 0, 80}});
    place("Tree", tree, {{-140, 0, -120}, {-100, 0, -150}, {0, 0, -130}, {120, 0, -140}, {150, 0, -20}, {110, 0, 60},
                         {-150, 0, 30}, {-20, 0, 130}, {122, 0, 50}}); // the last one overlaps another
    place("Street lamp", lamp, {{-10, 0, 0}, {-10, 0, 70}, {70, 0, 10}});
    place("Rock", rock, {{30, 0, 90}, {60, 0, 130}, {-120, 0, 140}, {40, -4, 80}}); // two overlap, one is sunk in
    scene.add("Lamp light", {at({-10.0f, 42.0f, 8.0f}), PointLight{{1.0f, 0.7f, 0.4f}, 14.0f, 90.0f}});
}

// ---- transparent materials: thickness, coloured shadows, glass next to glass (design v2 11) ---------

void buildGlassScene(World& world) {
    SceneBuilder scene(world);
    scene.addAllMaterials();
    enum : uint8_t { kClear = std::size(kMaterials) + 1, kRedGlass, kGreenGlass, kSea };
    scene.addMaterial({"Clear glass", {.albedo = {0.75f, 0.9f, 0.85f}, .roughness = 0.05f, .transmission = 0.95f, .tintDistance = 24.0f}});
    scene.addMaterial({"Red glass", {.albedo = {0.9f, 0.08f, 0.06f}, .roughness = 0.1f, .transmission = 0.9f, .tintDistance = 6.0f}});
    scene.addMaterial({"Green glass", {.albedo = {0.1f, 0.7f, 0.15f}, .roughness = 0.1f, .transmission = 0.9f, .tintDistance = 6.0f}});
    scene.addMaterial({"Sea", {.albedo = {0.1f, 0.45f, 0.6f}, .roughness = 0.05f, .transmission = 0.9f, .tintDistance = 10.0f}});

    Canvas m = standing({96, 40, 72});
    for (int z = 0; z < 72; ++z)
        for (int x = 0; x < 96; ++x) m.box({x, 0, z}, {1, 1, 1}, (x / 6 + z / 6) % 2 ? kWhite : kStone);
    for (int i = 0; i < 5; ++i) m.box({4 + i * 9, 1, 50}, {7, 12, 1 << i}, kClear); // 1 to 16 voxels thick
    m.box({56, 1, 48}, {3, 26, 20}, kRedGlass);                                     // casts red light
    m.box({66, 1, 40}, {8, 8, 8}, kRedGlass);                                       // touches the next one
    m.box({74, 1, 40}, {8, 8, 8}, kGreenGlass);
    m.box({4, 1, 6}, {40, 12, 30}, kStone);                                         // a pool
    m.box({6, 2, 8}, {36, 11, 26}, kSea);
    for (int i = 0; i < 6; ++i) m.box({8 + i * 6, 2, 12 + i * 3}, {3, 2 + i * 2, 3}, i % 2 ? kGold : kRed); // some reach out of it
    const Uuid model = scene.model(m.take(), "Glass");
    scene.add("Scene settings", {Environment{{0.20f, 0.42f, 0.85f}, {0.75f, 0.78f, 0.80f}, 0.8f}});
    scene.add("Camera", {lookingAt({30.0f, 40.0f, 66.0f}, {2.0f, 2.0f, 0.0f}), Camera{0.8f, 1000.0f}, ActiveCamera{}});
    scene.add("Sun", {lookingAt({-70.0f, 90.0f, 40.0f}, {0.0f, 0.0f, 0.0f}), SunLight{{1.0f, 0.95f, 0.88f}, 3.0f}});
    scene.add("Glass", {Transform{}, VoxelModelRef{model}});
}

} // namespace

void buildScene(World& world, SceneKind kind) {
    switch (kind) {
    case SceneKind::Test: buildTestScene(world); break;
    case SceneKind::Models: buildModelsScene(world); break;
    case SceneKind::Glass: buildGlassScene(world); break;
    case SceneKind::Default: buildDefaultScene(world); break;
    }
}

void buildNewProject(World& world, float voxelSize) {
    if (const ApplyResult result = world.apply(SetVoxelSize{voxelSize}); !result.ok) throw std::invalid_argument(result.error);
    SceneBuilder scene(world, false);
    scene.addAllMaterials();
    scene.material(kGlass); // to use, but not in the palette of the ground
    scene.looseVoxels(buildGround({128, 8, 128}, kGrass, kDirt));
    scene.add("Scene settings", {Environment{{0.20f, 0.42f, 0.85f}, {0.75f, 0.78f, 0.80f}, 0.9f}});
    scene.add("Camera", {lookingAt({88.0f, 72.0f, 138.0f}, {0.0f, 4.0f, 0.0f}), Camera{}, ActiveCamera{}});
    scene.add("Sun", {lookingAt({120.0f, 170.0f, 80.0f}, {0.0f, 0.0f, 0.0f}), SunLight{{1.0f, 0.95f, 0.88f}, 4.0f}});
}

} // namespace vx::app
