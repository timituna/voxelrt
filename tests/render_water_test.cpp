// What water looks like: like the same shape made of voxels (design v3 8).
#include "render_stage.h"

#include "core/raycast.h"
#include "core/water.h"

#include <algorithm>
#include <array>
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
                for (const PlacedVolume& other : placedVolumes(stage.world)) {
                    std::vector<VoxelRun> taken = allRuns(*other.volume);
                    for (VoxelRun& run : taken) run.material = kAir;
                    applyRuns(shape, taken);
                }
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

// Rays look for the end of the water first and for everything else only up to there. That must not hide what goes on
// behind it: blocks of the same material that touch the water or are partly in it, and glass in both.
VX_TEST("render.water_and_blocks_of_the_same_material_are_one") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Shore stage({.albedo = {0.2f, 0.5f, 0.6f}, .roughness = 0.2f, .transmission = 0.8f, .tintDistance = 12.0f});
        const MaterialNumber red = vxtest::addMaterial(stage.world, "glass", {.albedo = {0.9f, 0.3f, 0.3f}, .transmission = 0.6f, .tintDistance = 5.0f});
        const auto block = [&](glm::ivec3 lo, glm::ivec3 hi, MaterialNumber material) {
            VoxelVolume voxels;
            fillBox(voxels, lo, hi, material);
            stage.place(addDefinition(stage.world, voxels, "block"), {0, 0, 0});
        };
        block({-34, -4, -8}, {-20, 9, 6}, stage.materials[0]); // out of the water
        block({-26, -2, 0}, {-14, 7, 12}, stage.materials[0]); // and one in the same place as that
        block({-14, -5, 0}, {-8, 8, 12}, stage.materials[0]);  // touches it
        block({-30, -3, 8}, {-12, 5, 16}, red);
        for (const bool reflections : {false, true}) {
            session.settings.reflections = reflections;
            const std::vector<uint8_t> apart = session.image(stage.world, 1);

            VoxelVolume merged = stage.asVoxels();
            for (const PlacedVolume& placed : placedVolumes(stage.world)) applyRuns(merged, allRuns(*placed.volume)); // from the lowest to the highest
            World& world = stage.world;
            std::vector<Uuid> hidden{stage.sea};
            for (const Uuid id : world.sceneEntities())
                if (world.registry().all_of<GroupRef>(world.find(id))) hidden.push_back(id);
            for (const Uuid id : hidden) mustApply(world, SetComponent{id, Disabled{}});
            const std::vector<VoxelRun> runs = allRuns(merged);
            setVoxels(world, {}, runs);
            const std::vector<uint8_t> together = session.image(world, 1);
            std::size_t different = 0;
            for (std::size_t i = 0; i < apart.size(); ++i) different += std::abs(int(apart[i]) - int(together[i])) > 6;
            CHECK_MSG(different < 20, "reflections {}: {} values differ", reflections, different);

            std::vector<VoxelRun> none = runs;
            for (VoxelRun& run : none) run.material = kAir;
            setVoxels(world, {}, none);
            for (const Uuid id : hidden) mustApply(world, RemoveComponent{id, componentIndex<Disabled>()});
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

// Particles look like voxels in the same place, also under water and behind glass, but only the camera sees them: they
// have no shadow and are not in reflections (design v3 9).
VX_TEST("render.particles_look_like_voxels_without_a_shadow") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Shore stage({.albedo = {0.2f, 0.5f, 0.6f}, .roughness = 0.05f, .transmission = 0.8f, .tintDistance = 20.0f});
        VoxelVolume pane;
        fillBox(pane, {-14, 6, 8}, {4, 24, 9}, vxtest::addMaterial(stage.world, "glass", {.albedo = {0.9f, 0.3f, 0.3f}, .transmission = 0.6f, .tintDistance = 5.0f}));
        stage.place(addDefinition(stage.world, pane, "glass"), {0, 0, 0});
        const std::array<glm::vec3, 3> colors{{{1.0f, 1.0f, 1.0f}, {0.9f, 0.5f, 0.05f}, {0.02f, 0.02f, 0.02f}}};
        std::array<MaterialNumber, 3> materials;
        for (std::size_t i = 0; i < 3; ++i) materials[i] = vxtest::addMaterial(stage.world, "particle", {.albedo = colors[i], .roughness = 0.9f});

        std::vector<VisibleParticle> particles;
        VoxelVolume same;
        std::mt19937 rng(3);
        for (int i = 0; i < 90; ++i) {
            const glm::ivec3 cell(int(rng() % 70) - 35, int(rng() % 24) - 6, int(rng() % 60) - 30);
            if (cellAt(*stage.world.volume(stage.landId), cell) != kAir || cellAt(same, cell) != kAir) continue;
            particles.push_back({glm::vec3(cell) + 0.5f, 1.0f, colors[std::size_t(i % 3)]});
            fillBox(same, cell, cell + 1, materials[std::size_t(i % 3)]);
        }
        const Uuid group = stage.place(addDefinition(stage.world, same, "the same"), {0, 0, 0});
        mustApply(stage.world, SetComponent{group, Disabled{}});
        for (const bool reflections : {false, true}) {
            session.settings.reflections = reflections;
            session.options = {};
            mustApply(stage.world, RemoveComponent{group, componentIndex<Disabled>()});
            const std::vector<uint8_t> voxels = session.image(stage.world, 1);
            mustApply(stage.world, SetComponent{group, Disabled{}});
            const std::vector<uint8_t> without = session.image(stage.world, 1);
            session.options.particles = particles;
            const std::vector<uint8_t> image = session.image(stage.world, 1);

            const auto differs = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, std::size_t i, int limit) {
                return std::abs(int(a[i]) - int(b[i])) > limit || std::abs(int(a[i + 1]) - int(b[i + 1])) > limit || std::abs(int(a[i + 2]) - int(b[i + 2])) > limit;
            };
            int seen = 0, wrong = 0, shadows = 0;
            for (std::size_t i = 0; i < image.size(); i += 4) {
                if (differs(image, without, i, 0)) {
                    ++seen;
                    wrong += differs(image, voxels, i, 6);
                } else {
                    shadows += differs(voxels, without, i, 6);
                }
            }
            CHECK_MSG(seen > 150 && wrong * 20 < seen, "reflections {}: {} of {} differ", reflections, wrong, seen);
            CHECK_MSG(shadows > 20, "only {}", shadows); // the voxels do have some, so that there is something to compare
        }
    });
}

VX_TEST("render.particles_can_be_anywhere_and_clicks_go_through") {
    withGpu([](gpu::Context& context) {
        Stage stage;
        const Uuid wall = stage.place(stage.box({40, 40, 2}, stage.materials[0]), {0, 0, 0});
        Session session(context, kSmall);
        const glm::uvec2 middle(80, 45);
        const std::vector<uint8_t> before = session.image(stage.world, 1);
        const auto isChanged = [&](const std::vector<uint8_t>& image, glm::uvec2 at) { return image[(at.y * kSmall.width + at.x) * 4 + 1] != before[(at.y * kSmall.width + at.x) * 4 + 1]; };

        std::vector<VisibleParticle> particles{{{0.0f, 0.0f, 30.0f}, 2.5f, {0.0f, 1.0f, 0.0f}}};
        session.options.particles = particles;
        CHECK(isChanged(session.image(stage.world, 1), middle));
        const render::Pick pick = session.pick(stage.world, middle);
        CHECK(pick.hit && pick.entity == wall);

        particles[0].position.z = -30.0f; // behind the wall
        CHECK(!isChanged(session.image(stage.world, 1), middle));
        particles[0] = {{0.0f, 0.0f, 60.0f}, 10.0f, {0.0f, 1.0f, 0.0f}}; // the camera is in it
        CHECK(!isChanged(session.image(stage.world, 1), middle));

        // As many as there can be, in one place and far away.
        particles.assign(kMostParticles + 10, {{0.0f, 0.0f, 30.0f}, 2.5f, {0.0f, 1.0f, 0.0f}});
        for (std::size_t i = 100; i < particles.size(); ++i) particles[i].position = glm::vec3(float(i % 97) * 1e3f, float(i % 89) * -1e3f, float(i % 83) * 1e2f);
        session.options.particles = particles;
        CHECK(isChanged(session.image(stage.world, 1), middle));
        session.options.particles = {};
        CHECK(session.image(stage.world, 1) == before);
    });
}
