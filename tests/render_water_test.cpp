// What water looks like: like the same shape made of voxels (design v3 8).
#include "render_stage.h"

#include "core/raycast.h"
#include "core/water.h"

#include <algorithm>
#include <cmath>
#include <random>

using namespace vxtest;

namespace {

struct Shore : Stage { // a sea with waves and some land that rises from it, seen from above
    explicit Shore(const MaterialAsset& look) {
        set(materials[0], look);
        mustApply(world, SetComponent{world.registry().get<PersistentId>(camera()).value, Transform{{3, 26, 58}, glm::angleAxis(-0.42f, glm::vec3(1, 0, 0)) }});
        addEntity(world, "Sun", {Transform{{}, glm::quat(glm::vec3(-0.8f, 0.7f, 0.0f))}, SunLight{glm::vec3(1.0f), 2.0f}});
        VoxelVolume land;
        for (int z = -40; z < 40; ++z)
            for (int x = -40; x < 40; ++x)
                if (const int top = (x * 2 + z) / 9 + 2; top > -9) fillBox(land, {x, -10, z}, {x + 1, std::min(top, 9), z + 1}, materials[(x + z) / 5 % 2 == 0 ? 1 : 2]);
        landId = addDefinition(world, land, "land");
        place(landId, {0, 0, 0});
        Water water{.width = 90, .length = 83, .depth = 9, .material = world.materialId(materials[0]), .waves = {}};
        water.waves[0] = {5.0f, 27.0f, 8.0f, 0.6f};
        water.waves[1] = {2.0f, 11.0f, 5.0f, 2.1f};
        sea = addEntity(world, "Sea", {Transform{{0, 3, 0}, {1, 0, 0, 0}}, water});
        moveWaves(world, 1.7f);
        updateDerived(world);
    }
    Entity camera() const { return *world.registry().view<const ActiveCamera>().begin(); }
    VoxelVolume asVoxels() const { // the water as it is now
        const WaterSurface& surface = world.registry().get<WaterSurface>(world.find(sea));
        VoxelVolume volume;
        for (int z = 0; z < surface.size.y; ++z)
            for (int x = 0; x < surface.size.x; ++x) {
                const glm::ivec3 from = surface.corner + glm::ivec3(x, 0, z);
                fillBox(volume, from, {from.x + 1, surface.top({from.x, from.z}), from.z + 1}, materials[0]);
            }
        return volume;
    }
    Uuid sea, landId;
};

} // namespace

// Design v3 12.2: the height of the water on the CPU and in the image are the same.
VX_TEST("render.water_is_where_the_cpu_says") {
    withGpu([](gpu::Context& context) {
        Shore stage({.albedo = {0.1f, 0.3f, 0.6f}});
        VoxelVolume all = stage.asVoxels();
        const VoxelVolume& land = *stage.world.volume(stage.landId);
        applyRuns(all, allRuns(land)); // where both are, the land is seen
        constexpr VkExtent2D kExtent{640, 360}; // a pixel is smaller than a voxel
        Session session(context, kExtent);
        std::mt19937 rng(8);
        std::vector<glm::uvec2> pixels;
        for (int i = 0; i < 250; ++i) pixels.push_back({rng() % kExtent.width, rng() % kExtent.height});
        const std::vector<render::Pick> picks = session.picks(stage.world, pixels);
        const Transform eye = stage.world.registry().get<Transform>(stage.camera());
        int water = 0, voxels = 0, sky = 0, differences = 0;
        for (const render::Pick& pick : picks) {
            bool agrees = false; // the image is jittered within a pixel: one of these rays has to agree
            for (const glm::vec2 jitter : {glm::vec2(0.5f), {0.05f, 0.05f}, {0.95f, 0.05f}, {0.05f, 0.95f}, {0.95f, 0.95f}}) {
                const Ray ray = cameraRay(toMatrix(eye), Camera{}.fovY, float(kExtent.width) / float(kExtent.height), (glm::vec2(pick.request.pixel) + jitter) / glm::vec2(kExtent.width, kExtent.height));
                const std::optional<VoxelHit> hit = raycast(all, ray);
                if (!hit) agrees |= !pick.hit;
                else agrees |= pick.hit && pick.cell == hit->cell && pick.normal == hit->normal && (pick.entity == stage.sea) == (cellAt(land, hit->cell) == kAir);
            }
            differences += !agrees;
            ++(!pick.hit ? sky : pick.entity == stage.sea ? water : voxels);
        }
        CHECK_MSG(differences <= 3, "{} of {} differ", differences, picks.size());
        CHECK_MSG(water > 60 && voxels > 60 && sky > 10, "{} {} {}", water, voxels, sky);
    });
}

VX_TEST("render.water_looks_like_voxels") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        for (const float transmission : {0.0f, 0.8f}) {
            Shore stage({.albedo = {0.2f, 0.5f, 0.6f}, .roughness = 0.2f, .transmission = transmission, .tintDistance = 6.0f});
            VoxelVolume lamp;
            fillBox(lamp, {-30, 2, -5}, {-22, 6, 3}, vxtest::addMaterial(stage.world, "glass", {.albedo = {0.9f, 0.3f, 0.3f}, .transmission = 0.6f, .tintDistance = 5.0f}));
            const Uuid glass = addDefinition(stage.world, lamp, "glass");
            if (transmission > 0.0f) stage.place(glass, {0, 0, 0}); // opaque voxels cast shadows also where glass replaces them
            for (const bool reflections : {false, true}) {
                session.settings.reflections = reflections;
                const std::vector<uint8_t> water = session.image(stage.world, 1);
                VoxelVolume shape = stage.asVoxels(); // where something else is, there is no water
                for (const PlacedVolume& other : placedVolumes(stage.world))
                    for (VoxelRun run : allRuns(*other.volume)) applyRuns(shape, std::vector{runAt(run.cell(), kAir, run.length)});
                const std::vector<VoxelRun> runs = allRuns(shape);
                setVoxels(stage.world, {}, runs); // the loose voxels are behind everything else, too
                mustApply(stage.world, SetComponent{stage.sea, Disabled{}});
                const std::vector<uint8_t> voxels = session.image(stage.world, 1);
                std::size_t different = 0;
                for (std::size_t i = 0; i < water.size(); ++i) different += std::abs(int(water[i]) - int(voxels[i])) > 6;
                CHECK_MSG(different < 20, "transmission {}, reflections {}: {} values differ", transmission, reflections, different);
                mustApply(stage.world, RemoveComponent{stage.sea, componentIndex<Disabled>()});
                std::vector<VoxelRun> none = runs;
                for (VoxelRun& run : none) run.material = kAir;
                setVoxels(stage.world, {}, none);
            }
        }
    });
}

VX_TEST("render.under_water_everything_has_its_colour") {
    withGpu([](gpu::Context& context) {
        Stage stage;
        stage.darken();
        const glm::vec3 tint(0.3f, 0.6f, 0.8f);
        stage.set(stage.materials[0], {.albedo = tint, .transmission = 0.9f, .tintDistance = 40.0f});
        stage.set(stage.materials[1], {.albedo = glm::vec3(0.0f), .emission = 1.0f});
        stage.set(stage.materials[2], {.albedo = glm::vec3(0.4f), .roughness = 1.0f, .emission = 1.0f});
        stage.place(stage.box({200, 200, 2}, stage.materials[2]), {0, 0, -1}); // its front is at z = 0, so 60 voxels away
        Session session(context, kSmall);
        const auto middle = [&] {
            const std::vector<uint8_t> image = session.image(stage.world, 1);
            const std::size_t at = (45 * kSmall.width + 80) * 4;
            return glm::vec3(image[at], image[at + 1], image[at + 2]);
        };
        const glm::vec3 dry = middle();
        Water water{.width = 150, .length = 150, .depth = 40, .material = stage.world.materialId(stage.materials[0]), .waves = {}};
        const Uuid sea = addEntity(stage.world, "Sea", {Transform{{0, 20, 60}, {1, 0, 0, 0}}, water});
        const glm::vec3 wet = middle();
        mustApply(stage.world, SetComponent{sea, Transform{{0, -1, 60}, {1, 0, 0, 0}}}); // below the camera
        const glm::vec3 above = middle();
        CHECK(above == dry);
        CHECK_MSG(wet.x < wet.y && wet.y < wet.z && wet.z < dry.z && wet.x > 5.0f, "({} {} {}) instead of ({} {} {})", wet.x, wet.y, wet.z, dry.x, dry.y, dry.z);
        // The same as if the wall had the colour that is left: tint ^ (60 / 40).
        mustApply(stage.world, SetComponent{sea, Disabled{}});
        stage.set(stage.materials[2], {.albedo = glm::vec3(0.4f) * glm::pow(tint, glm::vec3(1.5f)), .roughness = 1.0f, .emission = 1.0f});
        const glm::vec3 expected = middle();
        CHECK_MSG(glm::all(glm::lessThanEqual(glm::abs(wet - expected), glm::vec3(2.0f))), "({} {} {}) instead of ({} {} {})", wet.x, wet.y, wet.z, expected.x, expected.y, expected.z);
    });
}
