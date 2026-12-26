// Tests on a real Vulkan device, normally lavapipe. All of them run with synchronization validation
// and fail on any validation message (design 3.3).
//
// VX_REQUIRE_GPU=1     fail instead of skip when there is no usable device or validation layer (CI)
// VX_UPDATE_GOLDEN=1   write tests/golden/*.png instead of comparing
#include "render_stage.h"

#include "core/raycast.h"
#include "core/undo.h"
#include "core/volume_codec.h"
#include "core/voxel_ops.h"
#include "gpu/barrier.h"
#include "io/project_file.h"
#include "render/bvh.h"
#include "render/empty_space.h"
#include "temp_dir.h"

#if VX_HAS_EDITOR
#include "editor/actions.h"
#endif

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cstdio>
#include <random>

using namespace vx;
using namespace vxtest;

namespace {

Uuid definitionWithVoxels(const World& world) {
    Uuid id;
    world.assets().groups.forEach([&](AssetHandle<GroupDefinition>, const AssetInfo& info, const GroupDefinition& group) {
        if (!group.voxels.chunks.empty()) id = info.id;
    });
    return id;
}

} // namespace

// ---- the safety net itself (M4 exit criterion) ---------------------------------------------------

VX_TEST("gpu.sync_validation_catches_a_missing_barrier") {
    const std::unique_ptr<gpu::Context> context = makeContext(gpu::Validation::Sync);
    const auto stats = context->validationStats();
    const gpu::Buffer buffer(*context, {.size = 256, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT, .name = "hazard test"});
    const auto fillTwice = [&](bool withBarrier) {
        context->submitImmediate([&](VkCommandBuffer cmd) {
            constexpr gpu::Access kWrite{VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};
            vkCmdFillBuffer(cmd, buffer.handle(), 0, VK_WHOLE_SIZE, 1);
            if (withBarrier) gpu::memoryBarrier(cmd, kWrite, kWrite);
            vkCmdFillBuffer(cmd, buffer.handle(), 0, VK_WHOLE_SIZE, 2);
        });
    };
    fillTwice(true);
    CHECK(stats->messages == 0);
    std::puts("        (the next validation error is expected)");
    std::fflush(stdout);
    fillTwice(false);
    CHECK_MSG(stats->messages > 0, "a write-after-write hazard went unnoticed");
}

// ---- golden images -------------------------------------------------------------------------------

VX_TEST("golden.test_scene") {
    checkGolden(app::SceneKind::Test, "test_scene.png", {.extent = app::kGoldenExtent, .samples = app::kGoldenSamples});
}
VX_TEST("golden.test_scene_reflections") {
    checkGolden(app::SceneKind::Test, "test_scene_reflections.png",
                {.extent = app::kGoldenExtent, .samples = app::kGoldenSamples, .settings = classicReflections()});
}
VX_TEST("golden.default_scene") {
    checkGolden(app::SceneKind::Default, "default_scene.png", {.extent = app::kGoldenExtent, .samples = 4});
}

// ---- renderer behaviour --------------------------------------------------------------------------

VX_TEST("render.is_deterministic") {
    withGpu([](gpu::Context& context) {
        World world;
        app::buildScene(world, app::SceneKind::Test);
        const app::HeadlessDesc desc{.shaderDir = kShaderDir, .extent = kSmall, .samples = 5};
        CHECK(app::renderHeadless(context, world, desc).image.pixels == app::renderHeadless(context, world, desc).image.pixels);
    });
}

// After any sequence of edits, a renderer that uploaded only the dirty chunks must show exactly what a
// new renderer shows after uploading everything: no stale chunks (M3 exit criterion).
VX_TEST("render.incremental_uploads_equal_a_full_upload") {
    withGpu([](gpu::Context& context) {
        World world;
        app::buildScene(world, app::SceneKind::Test);
        const Uuid model = definitionWithVoxels(world);
        const MaterialNumber green = vxtest::addMaterial(world, "green", {.albedo = {0.1f, 0.9f, 0.2f}});
        const MaterialNumber pink = vxtest::addMaterial(world, "pink", {.albedo = {0.9f, 0.4f, 0.6f}});
        Session session(context, kSmall);
        constexpr uint32_t kSamples = 3;
        std::vector<uint8_t> previous = session.image(world, kSamples);

        // Cells are counted from the middle of the model, which reaches from -24 to 23 and up to 40.
        std::vector<VoxelRun> diagonal, slab, block, wall;
        for (int i = 0; i < 40; ++i) diagonal.push_back(runAt({i - 24, i, 27 - i}, green));
        for (int y = 0; y < 40; ++y) slab.push_back(runAt({-24, y, 2}, 0, 48));
        for (int z = 12; z < 60; ++z) block.push_back(runAt({16, 10, z}, pink, 40));
        for (int y = -3; y < 70; ++y) wall.push_back(runAt({-90, y, -40}, green, 180)); // many new chunks
        const auto wholeChunk = [](uint32_t material) { // next to the model
            std::vector<VoxelRun> runs;
            for (int z = -32; z < 0; ++z)
                for (int y = 0; y < 32; ++y) runs.push_back(runAt({-64, y, z}, material, 32));
            return runs;
        };
        struct Edit {
            Uuid volume;
            std::vector<VoxelRun> runs;
        };
        const Edit edits[]{
            {model, diagonal},
            {model, slab},
            {model, block},
            {{}, wall},
            {model, {runAt({26, 14, 34}, pink, 30)}},
            {{}, {runAt({-90, -3, -40}, 0, 180)}},
            {{}, wholeChunk(green)}, // needs no cells on the GPU
            {{}, wholeChunk(pink)},
            {{}, {runAt({-64, 20, -1}, green, 32), runAt({-64, 21, -1}, 0, 32)}}, // now it does
            {{}, wholeChunk(green)},
            {{}, wholeChunk(0)},
        };
        for (std::size_t i = 0; i < std::size(edits); ++i) {
            vxtest::setVoxels(world, edits[i].volume, edits[i].runs);
            const std::vector<uint8_t> incremental = session.image(world, kSamples);
            CHECK(session.renderer().problem().empty());
            const std::vector<uint8_t> fresh = Session(context, kSmall).image(world, kSamples);
            CHECK_MSG(incremental == fresh, "stale voxels after edit {}", i);
            CHECK_MSG(incremental != previous, "edit {} had no visible effect", i);
            previous = incremental;
        }
    });
}

VX_TEST("render.voxels_that_are_extremely_far_apart") { // they must not cost a table of everything between them
    withGpu([](gpu::Context& context) {
        World world;
        app::buildScene(world, app::SceneKind::Test);
        const Uuid model = definitionWithVoxels(world);
        const MaterialNumber pink = vxtest::addMaterial(world, "pink", {.albedo = {0.9f, 0.4f, 0.6f}});
        Session session(context, kSmall);
        constexpr uint32_t kSamples = 3;
        const std::vector<uint8_t> before = session.image(world, kSamples);
        // In a group and among the loose voxels, as far from each other as they can be, and out of sight.
        const std::vector<VoxelRun> corners{runAt(-kReach, pink), runAt(kReach - 1, pink)};
        vxtest::setVoxels(world, model, corners);
        vxtest::setVoxels(world, {}, {runAt(kWorldLo, pink), runAt(kWorldHi - 1, pink)});
        CHECK(session.image(world, kSamples) == before && session.renderer().problem().empty());

        // Changes in the middle and near a corner arrive, also in regions that were empty.
        std::vector<uint8_t> previous = before;
        for (const VoxelRun& run : {runAt({26, 14, 34}, pink, 30), runAt({-90, 20, -40}, pink, 180), runAt({26, 14, 34}, 0, 30), runAt({-4000, 0, -4000}, pink, 9)}) {
            vxtest::setVoxels(world, run.x == -90 ? Uuid{} : model, {run});
            const std::vector<uint8_t> now = session.image(world, kSamples);
            CHECK(now == Session(context, kSmall).image(world, kSamples));
            CHECK((now == previous) == (run.x == -4000));
            previous = now;
        }
        // A lone voxel at the end of the world can be seen and picked.
        mustApply(world, SetComponent{vxtest::addEntity(world, "Far camera", {vxtest::at(glm::vec3(kWorldHi) + glm::vec3(-0.5f, -0.5f, 30.0f)), Camera{}}), ActiveCamera{}});
        const render::Pick pick = session.pick(world, {80, 45});
        CHECK(pick.hit && pick.entity == kLooseVoxels && pick.cell == kWorldHi - 1 && pick.normal == glm::ivec3(0, 0, 1));
    });
}

VX_TEST("render.large_edits_and_growing_memory") {
    withGpu([](gpu::Context& context) {
        World world;
        mustApply(world, CreateEntity{generateUuid(), {Name{"Camera"}, Transform{{0, 0, 300}, {1, 0, 0, 0}}, Camera{}, ActiveCamera{}}});
        mustApply(world, CreateEntity{generateUuid(), {Name{"Sky"}, Environment{{0.2f, 0.4f, 0.9f}, {0.9f, 0.9f, 0.9f}, 0.5f}}});
        Session session(context, kSmall);
        const std::vector<uint8_t> empty = session.image(world, 2);
        const VkDeviceSize memory = session.renderer().voxelMemory();

        for (int i = 0; i < 2; ++i) vxtest::addMaterial(world, "m", {.albedo = glm::vec3(0.3f * float(i))});
        const auto oneInEachChunk = [&](uint32_t material, int perAxis) {
            std::vector<VoxelRun> runs;
            for (int i = 0; i < perAxis * perAxis * perAxis; ++i)
                runs.push_back(runAt({(i % perAxis - perAxis / 2) * 32 + 9, (i / perAxis % perAxis - perAxis / 2) * 32 + 9, (i / perAxis / perAxis - perAxis / 2) * 32 + 9}, material));
            vxtest::setVoxels(world, {}, runs);
        };
        oneInEachChunk(1, 4);
        session.frame(world);
        CHECK(session.renderer().voxelMemory() == memory); // there is room for these
        oneInEachChunk(2, 8); // 512 chunks, 32 MiB
        session.frame(world);
        CHECK(session.renderer().voxelMemory() > memory && session.renderer().problem().empty());
        const VkDeviceSize grown = session.renderer().voxelMemory();
        const std::vector<uint8_t> incremental = session.image(world, 2);
        CHECK(incremental != empty);
        CHECK(incremental == Session(context, kSmall).image(world, 2));

        for (int i = 0; i < 6; ++i) { // memory of chunks that are gone is used again
            oneInEachChunk(0, 8);
            session.frame(world);
            oneInEachChunk(3, 8);
            session.frame(world);
        }
        CHECK(session.renderer().voxelMemory() == grown);
        CHECK(session.image(world, 2) == Session(context, kSmall).image(world, 2));
    });
}

// When not everything fits, the rest is drawn, and there is a message.
VX_TEST("render.too_many_voxels_for_the_device") {
    withGpu([](gpu::Context& context) {
        const uint64_t most = context.limits().maxStorageBufferRange / (kChunkCells * sizeof(MaterialNumber));
        if (most > 5000) throw vxtest::Skipped("this device has room for more than this test can fill");
        World world;
        mustApply(world, CreateEntity{generateUuid(), {Name{"Camera"}, Transform{{0, 0, 60}, {1, 0, 0, 0}}, Camera{}, ActiveCamera{}}});
        std::vector<VoxelRun> many;
        for (uint64_t i = 0; i < most + 100; ++i)
            many.push_back(runAt({int(i % 100) * 32 - 1600, int(i / 100) * 32 - 1000, -200}, 1));
        const Command undo = [&] {
            const ApplyResult result = world.apply(voxelEdit(world, {}, many));
            CHECK_MSG(result.ok, "{}", result.error);
            return result.inverse;
        }();
        Session session(context, kSmall);
        CHECK(session.renderer().maxChunks() <= most && world.mixedChunks() > session.renderer().maxChunks());
        session.frame(world);
        CHECK(!session.renderer().problem().empty());
        mustApply(world, undo);
        session.frame(world);
        CHECK_MSG(session.renderer().problem().empty(), "{}", session.renderer().problem());
        CHECK(session.image(world, 1) == Session(context, kSmall).image(world, 1));
    });
}

VX_TEST("render.solid_chunks_take_no_memory") { // design v2.5 7.1: they are one entry in a table
    withGpu([](gpu::Context& context) {
        const uint32_t some = 2500;
        World solid, hollow; // hollow: with another voxel inside each chunk, where it cannot be seen
        VoxelVolume block, blockWithCore;
        vxtest::fillBox(block, {-64, -64, -64}, {64, 64, 0}, 1);
        for (World* world : {&solid, &hollow}) {
            mustApply(*world, CreateEntity{generateUuid(), {Name{"Camera"}, Transform{{0, 0, 200}, {1, 0, 0, 0}}, Camera{}, ActiveCamera{}}});
            mustApply(*world, CreateEntity{generateUuid(), {Name{"Sky"}, Environment{{0.2f, 0.4f, 0.9f}, {0.9f, 0.9f, 0.9f}, 0.8f}}});
            vxtest::setVoxels(*world, {}, allRuns(block));
        }
        vxtest::addMaterial(hollow, "core");
        std::vector<VoxelRun> cores;
        for (int i = 0; i < 32; ++i) cores.push_back(runAt({(i % 4 - 2) * 32 + 16, (i / 4 % 4 - 2) * 32 + 16, (i / 16 - 2) * 32 + 16}, 2));
        vxtest::setVoxels(hollow, {}, cores);
        CHECK(solid.mixedChunks() == 0 && hollow.mixedChunks() == 32);
        CHECK(Session(context, kSmall).image(solid, 2) == Session(context, kSmall).image(hollow, 2));

        EditVolume large{{}, {}}; // more than a small device has room for
        for (uint32_t i = 0; i < some; ++i) {
            Chunk chunk;
            chunk.uniform = 1;
            settle(chunk);
            large.chunks.push_back({{int(i % 50) - 25, -5 - int(i / 2500), -int(i / 50) - 3}, encodeChunk(chunk)});
        }
        std::ranges::sort(large.chunks, {}, &ChunkChange::coord);
        mustApply(solid, large);
        Session session(context, kSmall);
        const VkDeviceSize memory = session.renderer().voxelMemory();
        session.frame(solid);
        CHECK(session.renderer().problem().empty() && session.renderer().voxelMemory() == memory);
    });
}

VX_TEST("render.accumulation_restarts_when_anything_changes") {
    withGpu([](gpu::Context& context) {
        World world;
        app::buildScene(world, app::SceneKind::Test);
        Session session(context, kSmall);
        const auto settle = [&] { session.image(world, 4); };
        const auto restarts = [&] {
            session.frame(world);
            const bool restarted = session.renderer().samples() == 1;
            while (session.renderer().samples() < 4) session.frame(world);
            return restarted;
        };
        settle();
        session.frame(world);
        CHECK(session.renderer().samples() == 5); // nothing changed

        const auto with = [&](const char* name, std::size_t type, auto&& edit) {
            for (const auto [entity, id, n] : world.registry().view<const PersistentId, const Name>().each()) {
                if (n.value != name) continue;
                AnyComponent component = *getComponent(world.registry(), entity, type);
                edit(component);
                const EntityKey key = keyOf(world.registry(), entity);
                mustApply(world, SetComponent{key.id, component, key.owner});
                return;
            }
            CHECK_MSG(false, "no entity {}", name);
        };
        with("Camera", componentIndex<Transform>(), [](AnyComponent& c) { std::get<Transform>(c).position.x += 0.5f; });
        CHECK(restarts());
        with("Sun", componentIndex<SunLight>(), [](AnyComponent& c) { std::get<SunLight>(c).intensity = 1.0f; });
        CHECK(restarts());
        with("Red light", componentIndex<PointLight>(), [](AnyComponent& c) { std::get<PointLight>(c).range = 9.0f; });
        CHECK(restarts());
        with("Rig", componentIndex<Transform>(), [](AnyComponent& c) { std::get<Transform>(c).position.y += 1.0f; });
        CHECK(restarts());
        with("Sun", componentIndex<Name>(), [](AnyComponent& c) { std::get<Name>(c).value = "Star"; });
        CHECK(!restarts()); // a rename is not visible
    });
}

VX_TEST("render.resolution_changes") { // F9
    withGpu([](gpu::Context& context) {
        World world;
        app::buildScene(world, app::SceneKind::Test);
        Session session(context, kSmall);
        const std::vector<uint8_t> first = session.image(world, 2);
        for (const VkExtent2D extent : {VkExtent2D{17, 200}, VkExtent2D{640, 33}}) {
            session.renderer().setExtent(extent);
            CHECK(session.image(world, 2).size() == std::size_t(extent.width) * extent.height * 4);
        }
        session.renderer().setExtent(kSmall);
        CHECK(session.image(world, 2) == first);
    });
}

VX_TEST("render.empty_space_is_empty") { // design v4 11.3
    std::mt19937 rng(5);
    for (const auto& [size, percent] : {std::pair(glm::uvec3(4), 40u), {glm::uvec3(8), 3u}, {glm::uvec3(8), 20u}, {glm::uvec3(8), 0u}, {glm::uvec3(8), 100u}, {glm::uvec3(70, 1, 2), 2u}, {glm::uvec3(20, 20, 20), 1u}}) {
        std::vector<uint32_t> before(std::size_t(size.x) * size.y * size.z);
        for (uint32_t& block : before) block = rng() % 100 < percent ? 7 : gpu::kEmpty;
        std::vector<uint32_t> after = before;
        render::findEmptySpace(size, after);
        const glm::ivec3 end(size);
        const auto isEmptyAt = [&](glm::ivec3 p) { return before[std::size_t(p.x + end.x * (p.y + end.y * p.z))] == gpu::kEmpty; };
        const auto isEmptyIn = [&](glm::ivec3 lo, glm::ivec3 hi) { // both are part of it
            if (glm::any(glm::lessThan(lo, glm::ivec3(0))) || glm::any(glm::greaterThanEqual(hi, end))) return false;
            for (int z = lo.z; z <= hi.z; ++z)
                for (int y = lo.y; y <= hi.y; ++y)
                    for (int x = lo.x; x <= hi.x; ++x)
                        if (!isEmptyAt({x, y, z})) return false;
            return true;
        };
        int wrong = 0, small = 0;
        for (int i = 0; i < int(after.size()); ++i) {
            const glm::ivec3 self(i % end.x, i / end.x % end.y, i / end.x / end.y);
            const uint32_t code = after[std::size_t(i)];
            if (!isEmptyAt(self)) {
                wrong += code != 7;
                continue;
            }
            const glm::ivec3 below(code & 31u, code >> 10 & 31u, code >> 20 & 31u), above(code >> 5 & 31u, code >> 15 & 31u, code >> 25 & 31u);
            wrong += (code & (gpu::kEmpty | gpu::kUniform)) != gpu::kEmpty || !isEmptyIn(self - below, self + above);
            const int most = after.size() > 4096 ? 3 : 31; // no side can go on
            for (int axis = 0; axis < 3; ++axis) {
                glm::ivec3 one(0);
                one[axis] = 1;
                small += (below[axis] < most && isEmptyIn(self - below - one, self + above)) || (above[axis] < most && isEmptyIn(self - below, self + above + one));
            }
        }
        CHECK_MSG(wrong == 0 && small == 0, "{} x {} x {}: {} wrong, {} too small", size.x, size.y, size.z, wrong, small);
    }
}

// Rays cross empty blocks at once, and which blocks there are depends on where the voxels are in their volume. In 0.5.0, a
// ray very near an edge could get between two voxels at the border of a block.
VX_TEST("render.how_voxels_are_divided_does_not_change_the_image") {
    withGpu([](gpu::Context& context) {
        Stage stage;
        std::mt19937 rng(3);
        std::vector<VoxelRun> hills; // one voxel thick, so that every hole would show the sky
        for (int x = -160; x < 160; ++x)
            for (int z = -200; z < 40; ++z) {
                const auto height = [](int a, int b) { return int(std::floor(9.0f * std::sin(float(a) * 0.07f) + 7.0f * std::cos(float(b) * 0.09f))) - 20; };
                const int top = height(x, z), below = std::min({height(x - 1, z), height(x + 1, z), height(x, z - 1), height(x, z + 1), top});
                for (int y = below; y <= top; ++y) hills.push_back(runAt({x, y, z}, stage.materials[rng() % 3]));
            }
        const auto shifted = [&](glm::ivec3 by) {
            std::vector<VoxelRun> runs = hills;
            for (VoxelRun& run : runs) run = runAt(run.cell() + by, run.material);
            VoxelVolume volume;
            applyRuns(volume, runs);
            return volume;
        };
        Session session(context, {640, 360});
        const Uuid first = stage.place(vxtest::addDefinition(stage.world, shifted({0, 0, 0})), {0, 0, 0});
        const std::vector<uint8_t> expected = session.image(stage.world, 1);
        mustApply(stage.world, DestroyEntity{first});
        for (const glm::ivec3 by : {glm::ivec3(1, 2, 3), {3, 5, 6}, {4, 4, 4}, {7, 7, 1}, {13, 6, 21}}) {
            const Uuid group = stage.place(vxtest::addDefinition(stage.world, shifted(by)), -by);
            const std::vector<uint8_t> image = session.image(stage.world, 1);
            int different = 0;
            for (std::size_t i = 0; i < image.size(); i += 4) different += !std::equal(&image[i], &image[i] + 4, &expected[i]);
            CHECK_MSG(different == 0, "{} pixels differ after moving it by {} {} {}", different, by.x, by.y, by.z);
            mustApply(stage.world, DestroyEntity{group});
        }
    });
}

// In 0.5.0, rays went cell by cell over a floor that ends inside of a brick, and a strip of sky was seen below the wall.
VX_TEST("render.a_wall_far_away_over_flat_ground") {
    withGpu([](gpu::Context& context) {
        Stage stage;
        VoxelVolume room;
        vxtest::fillBox(room, {-300, 0, -900}, {300, 3, 60}, stage.materials[1]);
        vxtest::fillBox(room, {-300, 3, -904}, {300, 60, -900}, stage.materials[0]);
        vxtest::setVoxels(stage.world, {}, allRuns(room));
        const Uuid camera = idOf(stage.world.registry(), stage.world.registry().view<const ActiveCamera>().front());
        Session session(context, kSmall);
        for (const float height : {3.0f, 6.0f, 20.0f}) {
            mustApply(stage.world, SetComponent{camera, Transform{{0.3f, 3.0f + height, 50.2f}, {1, 0, 0, 0}}});
            session.settings.maxSteps = 4096;
            const std::vector<uint8_t> expected = session.image(stage.world, 1);
            session.settings.maxSteps = app::plainSettings().maxSteps;
            CHECK_MSG(session.image(stage.world, 1) == expected, "{} voxels above the ground", height);
        }
    });
}

VX_TEST("render.empty_world") { // no camera, no groups, no lights: sky only, no errors
    withGpu([](gpu::Context& context) {
        World world;
        Session session(context, kSmall);
        CHECK(session.image(world, 2).size() == std::size_t(kSmall.width) * kSmall.height * 4);
    });
}

// ---- several groups (design v2.5 7) --------------------------------------------------------------

VX_TEST("golden.models_scene") { // 19 groups that share 4 definitions, some overlapping
    checkGolden(app::SceneKind::Models, "models_scene.png", {.extent = app::kGoldenExtent, .samples = 4});
}

VX_TEST("render.linked_copies_share_their_voxels") {
    withGpu([](gpu::Context& context) {
        Stage stage;
        const Uuid box = stage.box({8, 8, 8}, stage.materials[0]);
        const Uuid left = stage.place(box, {-14, 0, 0}), right = stage.place(box, {14, 0, 0});
        Session session(context, kSmall);
        const glm::uvec2 leftPixel(56, 45), rightPixel(103, 45);
        CHECK(session.pick(stage.world, leftPixel).entity == left && session.pick(stage.world, rightPixel).entity == right);
        const std::vector<uint8_t> before = session.image(stage.world, 2);
        const MaterialNumber green = stage.materials[1];
        vxtest::setVoxels(stage.world, box, {{-4, -1, 3, 0, 8}, {-4, 0, 3, 0, 8}, {-4, -1, 2, green, 8}, {-4, 0, 2, green, 8}}); // one edit changes both
        const std::vector<uint8_t> after = session.image(stage.world, 2);
        const auto differsAt = [&](glm::uvec2 p) { return !std::equal(&before[(p.y * kSmall.width + p.x) * 4], &before[(p.y * kSmall.width + p.x) * 4] + 3, &after[(p.y * kSmall.width + p.x) * 4]); };
        CHECK(session.pick(stage.world, leftPixel).cell.z == 2 && session.pick(stage.world, rightPixel).cell.z == 2);
        CHECK(differsAt(leftPixel) && differsAt(rightPixel));
    });
}

VX_TEST("render.pick_names_entity_cell_and_face") {
    withGpu([](gpu::Context& context) {
        Stage stage;
        const Uuid back = stage.place(stage.box({40, 40, 4}, stage.materials[0]), {0, 0, -20});
        const Uuid front = stage.place(stage.box({8, 8, 8}, stage.materials[1]), {0, 0, 10});
        Session session(context, {200, 200});
        render::Pick pick = session.pick(stage.world, {100, 100});
        CHECK(pick.entity == front && pick.cell == glm::ivec3(0, -1, 13) && pick.normal == glm::ivec3(0, 0, 1));
        pick = session.pick(stage.world, {65, 65});
        CHECK(pick.entity == back && pick.cell.z == -19 && pick.normal == glm::ivec3(0, 0, 1));
        CHECK(!session.pick(stage.world, {2, 2}).hit); // sky

        mustApply(stage.world, SetComponent{front, Disabled{}});
        CHECK(session.pick(stage.world, {100, 100}).entity == back);
        mustApply(stage.world, SetComponent{back, Transform{{0, 30, -20}, {1, 0, 0, 0}}});
        pick = session.pick(stage.world, {100, 77});
        CHECK(pick.entity == back && pick.cell.y == 10);
        const Uuid below = stage.place(stage.box({8, 8, 40}, stage.materials[2]), {0, -10, 0});
        pick = session.pick(stage.world, {100, 117});
        CHECK(pick.entity == below && pick.cell.y == -7 && pick.normal == glm::ivec3(0, 1, 0));
    });
}

// The editor continues a stroke with its own rays: they have to agree with the image.
VX_TEST("render.cpu_rays_agree_with_the_image") {
    withGpu([](gpu::Context& context) {
        World world;
        app::buildScene(world, app::SceneKind::Test);
        Session session(context, {161, 90}); // an odd width, on purpose
        const VoxelVolume& model = *world.volume(definitionWithVoxels(world));
        updateDerived(world);
        glm::mat4 camera(1.0f);
        float fovY = 0.0f;
        for (const auto [entity, c, pose] : world.registry().view<const Camera, const WorldTransform>().each()) {
            camera = pose.worldFromLocal;
            fovY = c.fovY;
        }
        int hits = 0, differences = 0, count = 0;
        for (uint32_t y = 3; y < 90; y += 12) {
            for (uint32_t x = 2; x < 161; x += 13) {
                const render::Pick pick = session.pick(world, {x, y});
                const Ray ray = cameraRay(camera, fovY, 161.0f / 90.0f, {(float(x) + 0.5f) / 161.0f, (float(y) + 0.5f) / 90.0f}); // the model stands at the origin
                const std::optional<VoxelHit> hit = raycast(model, ray);
                ++count;
                hits += hit.has_value();
                // The image is jittered within a pixel, so the neighbouring voxel or the other side of an edge is fine.
                const bool agrees = hit.has_value() == pick.hit &&
                                    (!hit || glm::all(glm::lessThanEqual(glm::abs(hit->cell - pick.cell), glm::ivec3(1))));
                differences += !agrees;
            }
        }
        CHECK_MSG(hits > 30 && differences * 20 < count, "{} of {} rays differ, {} hits", differences, count, hits);
    });
}

VX_TEST("render.groups_come_and_go") { // memory is reused; the image is always that of a new renderer
    withGpu([](gpu::Context& context) {
        Stage stage;
        Session session(context, kSmall);
        std::mt19937 rng(23);
        std::vector<Uuid> definitions, entities;
        for (int step = 0; step < 60; ++step) {
            for (int i = 0; i < 3; ++i) {
                const glm::ivec3 position(int(rng() % 60) - 30, int(rng() % 30) - 15, int(rng() % 40) - 40);
                switch (rng() % 6) {
                case 0:
                case 1: definitions.push_back(stage.box({1 + int(rng() % 40), 1 + int(rng() % 40), 1 + int(rng() % 20)}, stage.materials[rng() % 3])); break;
                case 2:
                case 3:
                    if (!definitions.empty()) entities.push_back(stage.place(definitions[rng() % definitions.size()], position));
                    break;
                case 4:
                    if (entities.empty()) break;
                    mustApply(stage.world, DestroyEntity{entities.back()});
                    entities.pop_back();
                    break;
                default:
                    if (definitions.empty()) break;
                    if (stage.world.apply(DestroyDefinition{definitions.front()}).ok) definitions.erase(definitions.begin()); // unless it is in use
                    else vxtest::setVoxels(stage.world, definitions.front(), {{0, 0, 0, uint8_t(rng() % 2)}});
                }
            }
            session.frame(stage.world);
            if (step % 10 != 9) continue;
            CHECK(session.image(stage.world, 1) == Session(context, kSmall).image(stage.world, 1));
            CHECK(session.renderer().problem().empty());
        }
        CHECK(definitions.size() > 5 && entities.size() > 5);
    });
}

VX_TEST("render.all_orders_of_the_tree_find_the_same") {
    std::mt19937 rng(11);
    std::uniform_real_distribution<float> place(-500.0f, 500.0f), size(1.0f, 60.0f), direction(-1.0f, 1.0f);
    for (const std::size_t count : {std::size_t(1), std::size_t(2), std::size_t(300)}) {
        std::vector<render::Box> boxes;
        for (std::size_t i = 0; i < count; ++i) {
            const glm::vec3 lo = i % 7 == 6 ? boxes.back().lo : glm::vec3(place(rng), place(rng), place(rng)); // some in the same place
            boxes.push_back({lo, lo + glm::vec3(size(rng), size(rng), size(rng))});
        }
        const std::size_t waters = count > 2 ? 3 : 0;
        const std::vector<gpu::Node> trees = render::buildTree(boxes, waters, gpu::kTreeOrders);
        const std::size_t nodes = trees.size() / gpu::kTreeOrders;
        std::size_t visited = 0, visitedInWrongOrder = 0;
        for (int i = 0; i < 400; ++i) {
            const glm::vec3 from(place(rng), place(rng), place(rng)), dir(direction(rng), direction(rng), direction(rng));
            const auto reach = [&](glm::vec3 lo, glm::vec3 hi) { // where the ray enters the box; a large number if it does not
                const glm::vec3 a = (lo - from) / dir, b = (hi - from) / dir, near = glm::min(a, b), far = glm::max(a, b);
                const float begin = std::max({near.x, near.y, near.z, 0.0f});
                return begin <= std::min({far.x, far.y, far.z}) ? begin : 1e30f;
            };
            float expected = 1e30f;
            for (const render::Box& box : boxes) expected = std::min(expected, reach(box.lo, box.hi));
            const uint32_t right = (dir.x > 0 ? 1u : 0u) + (dir.y > 0 ? 2u : 0u) + (dir.z > 0 ? 4u : 0u);
            for (uint32_t order = 0; order < gpu::kTreeOrders; ++order) {
                const std::span<const gpu::Node> tree = std::span(trees).subspan(order * nodes, nodes);
                CHECK(count < 3 || tree[0].instance == gpu::kNone);
                float found = 1e30f;
                for (uint32_t n = 0; n < nodes;) {
                    ++(order == right ? visited : visitedInWrongOrder);
                    if (reach(tree[n].lo, tree[n].hi) >= found) {
                        n = tree[n].next;
                        continue;
                    }
                    if (tree[n].instance != gpu::kNone) found = std::min(found, reach(tree[n].lo, tree[n].hi));
                    ++n;
                }
                CHECK(found == expected);
            }
        }
        CHECK(count < 3 || visited * 7 < visitedInWrongOrder); // what is near comes first, so less has to be looked at
    }
}

VX_TEST("render.many_groups") { // the tree over them must not lose or swap any
    withGpu([](gpu::Context& context) {
        Stage stage;
        std::mt19937 rng(77);
        std::vector<Uuid> definitions;
        for (int i = 0; i < 12; ++i) definitions.push_back(stage.box({1 + int(rng() % 9), 1 + int(rng() % 9), 1 + int(rng() % 9)}, stage.materials[std::size_t(i % 3)]));
        for (int i = 0; i < 700; ++i)
            stage.place(definitions[rng() % definitions.size()], {int(rng() % 130) - 65, int(rng() % 80) - 40, int(rng() % 70) - 50});
        for (int x = -90; x < 90; x += 45) vxtest::setVoxels(stage.world, {}, {runAt({x, -40, -60}, 1, 30)}); // loose ones take part
        constexpr VkExtent2D kExtent{401, 225}; // voxels are larger than pixels
        Session session(context, kExtent);
        updateDerived(stage.world);
        const render::SceneView view = render::extract(stage.world);
        CHECK(view.instances.size() == 701);
        int hits = 0, differences = 0;
        std::vector<glm::uvec2> pixels;
        for (uint32_t y = 10; y < kExtent.height; y += 25)
            for (uint32_t x = 10; x < kExtent.width; x += 32) pixels.push_back({x, y});
        for (const render::Pick& pick : session.picks(stage.world, pixels)) {
            // The image is jittered within a pixel: one of these rays has to agree.
            bool agrees = false;
            for (const glm::vec2 jitter : {glm::vec2(0.5f), {0.05f, 0.05f}, {0.95f, 0.05f}, {0.05f, 0.95f}, {0.95f, 0.95f}}) {
                const Ray ray = cameraRay(glm::translate(glm::mat4(1.0f), glm::vec3(0, 0, 60)), Camera{}.fovY, float(kExtent.width) / float(kExtent.height),
                                          (glm::vec2(pick.request.pixel) + jitter) / glm::vec2(kExtent.width, kExtent.height));
                float nearest = 1e9f;
                Uuid seen;
                glm::ivec3 cell(0);
                uint32_t priority = 0;
                for (const render::InstanceView& instance : view.instances) {
                    const auto hit = raycast(*view.volumes[instance.volume].volume, {ray.origin - glm::vec3(instance.worldFromLocal[3]), ray.direction});
                    if (!hit || hit->distance > nearest + 1e-3f) continue;
                    if (hit->distance > nearest - 1e-3f && instance.priority < priority) continue; // the last of several in the same place
                    priority = instance.priority;
                    nearest = hit->distance;
                    seen = instance.entity;
                    cell = hit->cell + glm::ivec3(instance.worldFromLocal[3]);
                }
                agrees |= seen == pick.entity && (seen.isNull() || cell == pick.cell);
            }
            hits += !pick.entity.isNull();
            differences += !agrees;
        }
        CHECK_MSG(hits > 60 && differences <= 3, "{} hits, {} differences", hits, differences); // 117 rays
    });
}

VX_TEST("render.groups_that_overlap") { // design v2.5 3.3: the later one in the Scene panel is seen, loose voxels last
    withGpu([](gpu::Context& context) {
        Stage stage;
        const Uuid a = stage.place(stage.box({8, 8, 8}, stage.materials[0]), {0, 0, 0});
        const Uuid b = stage.place(stage.box({8, 8, 8}, stage.materials[1]), {0, 0, 0});
        VoxelVolume loose;
        vxtest::fillBox(loose, {-4, -4, -4}, {4, 4, 4}, stage.materials[2]);
        vxtest::setVoxels(stage.world, {}, allRuns(loose));
        Session session(context, kSmall);
        const glm::uvec2 middlePixel(80, 45);
        CHECK(session.pick(stage.world, middlePixel).entity == b);
        const std::vector<uint8_t> image = session.image(stage.world, 2);
        for (const Uuid open : {a, b}) { // the open group is seen first
            session.options.openGroup = open;
            CHECK(session.pick(stage.world, middlePixel).entity == open);
        }
        session.options = {};
        CHECK(session.image(stage.world, 2) == image);
        mustApply(stage.world, MoveEntity{b, 0});
        CHECK(session.pick(stage.world, middlePixel).entity == a);
        CHECK(session.image(stage.world, 2) != image);
        mustApply(stage.world, SetComponent{a, vxtest::at({0, 0, -400})}); // what was below it is unharmed
        CHECK(session.pick(stage.world, middlePixel).entity == b);
        CHECK(session.image(stage.world, 2) == image);
        mustApply(stage.world, SetComponent{b, Disabled{}});
        CHECK(session.pick(stage.world, middlePixel).entity == kLooseVoxels);
    });
}

// In 0.5.0, solid voxels were seen inside of glass that was in the same cells, and disappeared when both became one volume.
VX_TEST("render.of_all_voxels_in_a_cell_one_is_seen_also_through_glass") {
    withGpu([](gpu::Context& context) {
        for (const unsigned seed : {1u, 2u, 3u, 4u, 5u}) {
            Stage stage;
            stage.set(stage.materials[0], {.albedo = {0.8f, 0.2f, 0.4f}, .roughness = 0.1f, .transmission = 0.9f, .tintDistance = 10.0f});
            stage.set(stage.materials[1], {.albedo = {0.3f, 0.4f, 0.9f}, .roughness = 0.1f, .transmission = 0.7f, .tintDistance = 5.0f});
            std::mt19937 rng(seed);
            const auto someBoxes = [&](int count) {
                VoxelVolume volume;
                for (int i = 0; i < count; ++i) {
                    const glm::ivec3 lo(int(rng() % 40) - 22, int(rng() % 24) - 14, int(rng() % 20) - 12), size(2 + int(rng() % 18), 2 + int(rng() % 14), 1 + int(rng() % 12));
                    vxtest::fillBox(volume, lo, lo + size, stage.materials[rng() % 3]);
                }
                return volume;
            };
            vxtest::setVoxels(stage.world, {}, allRuns(someBoxes(6)));
            for (int i = 0; i < 6; ++i) {
                const glm::ivec3 position(int(rng() % 9) - 4, int(rng() % 9) - 4, int(rng() % 9) - 4);
                stage.place(vxtest::addDefinition(stage.world, someBoxes(3)), glm::vec3(position));
            }
            Session session(context, kSmall);
            const std::vector<uint8_t> apart = session.image(stage.world, 2);

            VoxelVolume merged;
            for (const PlacedVolume& placed : placedVolumes(stage.world)) { // from the lowest to the highest
                std::vector<VoxelRun> runs = allRuns(*placed.volume);
                for (VoxelRun& run : runs) run = runAt(run.cell() + placed.origin, run.material, run.length);
                applyRuns(merged, runs);
            }
            const std::vector<Uuid> all = stage.world.sceneEntities();
            for (const Uuid id : all)
                if (stage.world.registry().all_of<GroupRef>(stage.world.find(id))) mustApply(stage.world, DestroyEntity{id});
            vxtest::setVoxels(stage.world, {}, allRuns(merged));
            const std::vector<uint8_t> together = session.image(stage.world, 2);
            int worst = 0;
            for (std::size_t i = 0; i < apart.size(); ++i) worst = std::max(worst, std::abs(int(apart[i]) - int(together[i])));
            CHECK_MSG(worst <= 2, "seed {}: {}", seed, worst); // the tint is rounded where one group ends
        }
    });
}

VX_TEST("render.many_volumes_in_one_cell_have_one_winner") { // whatever the tree over them looks like
    withGpu([](gpu::Context& context) {
        Stage stage;
        std::mt19937 rng(5);
        std::vector<Uuid> groups;
        for (int i = 0; i < 40; ++i) { // of different sizes, but all have the face at z = 4 in the middle of the image
            const glm::ivec3 lo(-1 - int(rng() % 9), -1 - int(rng() % 9), -1 - int(rng() % 9)), hi(1 + int(rng() % 9), 1 + int(rng() % 9), 4);
            VoxelVolume voxels;
            vxtest::fillBox(voxels, lo, hi, stage.materials[std::size_t(i % 3)]);
            groups.push_back(stage.place(vxtest::addDefinition(stage.world, voxels), {0, 0, 0}));
        }
        Session session(context, kSmall);
        while (!groups.empty()) {
            const render::Pick pick = session.pick(stage.world, {80, 45});
            CHECK(pick.entity == groups.back() && pick.cell.z == 3);
            mustApply(stage.world, DestroyEntity{groups.back()});
            groups.pop_back();
        }
    });
}

#if VX_HAS_EDITOR
VX_TEST("render.grouping_does_not_change_the_image") { // design v2.5 3.4 and 9.2
    withGpu([](gpu::Context& context) {
        World world;
        app::buildScene(world, app::SceneKind::Models);
        Session session(context, kSmall);
        const std::vector<uint8_t> before = session.image(world, 2);
        UndoStack history;
        const auto perform = [&](editor::Plan plan) {
            CHECK_MSG(plan.problem.empty(), "{}", plan.problem);
            CHECK(history.perform(world, {"step", plan.commands, 0, true}).empty());
            updateDerived(world);
            return plan.result;
        };
        // Every second group, the lights, and the loose voxels on one side.
        editor::Selection selection;
        for (std::size_t i = 0; i < world.sceneEntities().size(); i += 2) {
            const Uuid id = world.sceneEntities()[i];
            if (!world.registry().any_of<ActiveCamera, Environment>(world.find(id))) selection.entities.push_back(id);
        }
        CellBox half = *solidBounds(world.looseVoxels());
        half.hi.x = (half.lo.x + half.hi.x) / 2;
        selection.cells = solidCells(world.looseVoxels(), half);
        CHECK(selection.entities.size() > 5 && selection.cells.count() > 1000);

        const editor::Selection group = perform(editor::groupSelection(world, *editor::levelOf(world, {}), selection));
        CHECK_MSG(session.image(world, 2) == before, "grouped");
        const editor::Selection outer = perform(editor::groupSelection(world, *editor::levelOf(world, {}), group)); // deeper
        CHECK_MSG(session.image(world, 2) == before, "grouped twice");
        perform(editor::ungroup(world, *editor::levelOf(world, {}), outer.entities));
        perform(editor::ungroup(world, *editor::levelOf(world, {}), group.entities));
        CHECK_MSG(session.image(world, 2) == before, "ungrouped");
        while (history.canUndo()) history.undo(world);
        CHECK_MSG(session.image(world, 2) == before, "undone");
    });
}

// A pool and a wall in the same place, as after moving the pool there.
VX_TEST("render.grouping_glass_does_not_change_the_image") {
    withGpu([](gpu::Context& context) {
        Stage stage;
        World& world = stage.world;
        stage.set(stage.materials[0], {.albedo = {0.3f, 0.6f, 0.9f}, .roughness = 0.1f, .transmission = 0.9f, .tintDistance = 12.0f});
        VoxelVolume loose;
        vxtest::fillBox(loose, {-30, -14, -20}, {30, -8, 14}, stage.materials[1]);
        vxtest::fillBox(loose, {-6, -8, -6}, {6, 8, 0}, stage.materials[2]);
        vxtest::setVoxels(world, {}, allRuns(loose));
        const Uuid pool = stage.place(stage.box({30, 14, 16}, stage.materials[0]), {0, -4, 2});
        updateDerived(world);
        Session session(context, kSmall);
        const std::vector<uint8_t> before = session.image(world, 2);
        const auto isSame = [&] {
            const std::vector<uint8_t> now = session.image(world, 2);
            int worst = 0;
            for (std::size_t i = 0; i < now.size(); ++i) worst = std::max(worst, std::abs(int(now[i]) - int(before[i])));
            return worst <= 1;
        };
        UndoStack history;
        const auto perform = [&](editor::Plan plan) {
            CHECK_MSG(plan.problem.empty(), "{}", plan.problem);
            CHECK(history.perform(world, {"step", plan.commands, 0, true}).empty());
            updateDerived(world);
            return plan.result;
        };
        const auto level = [&](Uuid group = {}) { return *editor::levelOf(world, group); };
        perform(editor::ungroup(world, level(), std::array{pool}));
        CHECK_MSG(isSame(), "ungrouped");
        history.undo(world);
        updateDerived(world);
        const CellBox wall{{-6, -8, -6}, {6, 8, 0}};
        perform(editor::addToGroup(world, level(), {solidCells(world.looseVoxels(), wall), {}}, pool));
        CHECK_MSG(isSame(), "the wall joined the pool");
        const editor::Level inside = level(pool);
        perform(editor::takeOut(world, inside, {solidCells(*inside.voxels, *solidBounds(*inside.voxels)), {}}));
        CHECK_MSG(isSame(), "all of it was taken out");
        while (history.canUndo()) history.undo(world);
        updateDerived(world);
        CHECK_MSG(session.image(world, 2) == before, "undone");
    });
}
#endif

VX_TEST("render.everything_outside_the_open_group_is_dimmed") { // design v2.5 3.2
    withGpu([](gpu::Context& context) {
        Stage stage;
        const Uuid inner = stage.box({8, 8, 8}, stage.materials[0]);
        const Uuid outer = vxtest::addDefinition(stage.world, vxtest::solidBox({8, 8, 8}, stage.materials[1]), "outer",
                                                 {{generateUuid(), {Name{"inner"}, vxtest::at({-14, 4, 4}), GroupRef{inner}}}});
        const Uuid open = stage.place(outer, {-4, -4, -4});
        stage.place(inner, {18, 0, 0});
        Session session(context, kSmall);
        const std::vector<uint8_t> plain = session.image(stage.world, 2);
        session.options.openGroup = open;
        const std::vector<uint8_t> image = session.image(stage.world, 2);
        const auto brightness = [](const std::vector<uint8_t>& pixels, uint32_t x, uint32_t y) {
            const uint8_t* pixel = &pixels[(y * kSmall.width + x) * 4];
            return int(pixel[0]) + pixel[1] + pixel[2];
        };
        const auto differs = [&](uint32_t x, uint32_t y) { return brightness(image, x, y) != brightness(plain, x, y); };
        CHECK(session.pick(stage.world, {80, 45}).entity == open);
        CHECK(!differs(80, 45) && !differs(55, 45)); // the group itself and what is in it
        CHECK(brightness(image, 111, 45) < brightness(plain, 111, 45) - 20); // the other group
        CHECK(brightness(image, 80, 3) < brightness(plain, 80, 3) - 20);     // the sky
        session.options = {};
        CHECK(session.image(stage.world, 2) == plain); // never without the editor
    });
}

VX_TEST("render.floating_voxels_are_over_everything_and_highlighted") { // design v2.5 7.3
    withGpu([](gpu::Context& context) {
        Stage stage;
        stage.place(stage.box({40, 8, 8}, stage.materials[2]), {0, 0, 0});
        Session session(context, kSmall);
        const std::vector<uint8_t> plain = session.image(stage.world, 2);
        const auto changedIn = [&](const std::vector<uint8_t>& image, uint32_t fromX, uint32_t toX) {
            int count = 0;
            for (uint32_t y = 0; y < kSmall.height; ++y)
                for (uint32_t x = fromX; x < toX; ++x) count += !std::equal(&image[(y * kSmall.width + x) * 4], &image[(y * kSmall.width + x) * 4] + 3, &plain[(y * kSmall.width + x) * 4]);
            return count;
        };
        VoxelVolume floating = vxtest::solidBox({20, 8, 8}, stage.materials[2]); // in the same cells as the left half
        session.options.selection = &floating;
        session.options.selectionOrigin = {-20, -4, -4};
        const std::vector<uint8_t> selected = session.image(stage.world, 2);
        CHECK(changedIn(selected, 0, 78) > 100 && changedIn(selected, 83, 160) == 0);
        const render::Pick pick = session.pick(stage.world, {60, 45});
        CHECK(pick.hit && pick.entity.isNull() && pick.cell.z == 3);
        CHECK(!session.pick(stage.world, {100, 45}).entity.isNull());

        session.options.selectionOrigin = {0, -4, -4};
        const std::vector<uint8_t> moved = session.image(stage.world, 2);
        CHECK(changedIn(moved, 0, 78) == 0 && changedIn(moved, 83, 160) > 100);
        applyRuns(floating, std::vector{runAt({10, 0, 7}, stage.materials[0], 10)}); // edits arrive as well
        CHECK(session.image(stage.world, 2) != moved);
        session.options = {};
        CHECK(session.image(stage.world, 2) == plain);
    });
}

VX_TEST("render.changing_a_material_changes_all_its_voxels") {
    withGpu([](gpu::Context& context) {
        Stage stage;
        stage.place(stage.box({8, 8, 8}, stage.materials[0]), {-14, 0, 0});
        stage.place(stage.box({8, 8, 8}, stage.materials[0]), {14, 0, 0});
        Session session(context, kSmall);
        session.image(stage.world, 2);
        stage.set(stage.materials[0], {.albedo = {0.0f, 1.0f, 0.0f}});
        const std::vector<uint8_t> image = session.image(stage.world, 2);
        for (const std::size_t x : {56u, 103u}) {
            const uint8_t* pixel = &image[(45 * kSmall.width + x) * 4];
            CHECK_MSG(pixel[1] > pixel[0] + 40 && pixel[1] > pixel[2] + 40, "{} {} {}", pixel[0], pixel[1], pixel[2]);
        }
    });
}

VX_TEST("render.voxel_size_does_not_change_the_image") { // design v2 4.4
    withGpu([](gpu::Context& context) {
        World world;
        app::buildScene(world, app::SceneKind::Test);
        const app::HeadlessDesc desc{.shaderDir = kShaderDir, .extent = kSmall, .samples = 2};
        const std::vector<uint8_t> before = app::renderHeadless(context, world, desc).image.pixels;
        mustApply(world, SetVoxelSize{3.0f});
        CHECK(app::renderHeadless(context, world, desc).image.pixels == before);
    });
}

VX_TEST("render.a_reopened_project_looks_the_same") { // E3
    withGpu([](gpu::Context& context) {
        const vxtest::TempDir dir;
        World world;
        app::buildScene(world, app::SceneKind::Test);
        io::SavedFiles saved;
        io::Storage storage;
        io::saveProject(dir.path(), world, "p", saved, storage);
        const app::HeadlessDesc desc{.shaderDir = kShaderDir, .extent = kSmall, .samples = 2};
        const std::vector<uint8_t> before = app::renderHeadless(context, world, desc).image.pixels;
        CHECK(app::renderHeadless(context, *io::loadProject(dir.path()).world, desc).image.pixels == before);
    });
}

// ---- transparency (design v2 7) -------------------------------------------------------------------

VX_TEST("golden.glass_scene") { // thickness, coloured shadows, glass next to glass, a pool
    checkGolden(app::SceneKind::Glass, "glass_scene.png", {.extent = app::kGoldenExtent, .samples = 4});
}
VX_TEST("golden.glass_scene_reflections") {
    checkGolden(app::SceneKind::Glass, "glass_scene_reflections.png",
                {.extent = app::kGoldenExtent, .samples = 8, .settings = classicReflections()});
}

namespace {
constexpr MaterialAsset kRedGlass{.albedo = {0.8f, 0.2f, 0.4f}, .roughness = 0.1f, .transmission = 0.9f, .tintDistance = 10.0f};
constexpr MaterialAsset kBlueGlass{.albedo = {0.3f, 0.4f, 0.9f}, .roughness = 0.1f, .transmission = 0.7f, .tintDistance = 5.0f};
constexpr float kNotReflected = 0.96f; // looking straight at glass

glm::vec3 throughGlass(const MaterialAsset& glass, float thickness) {
    return glm::pow(glass.albedo, glm::vec3(thickness / glass.tintDistance)) * glass.transmission;
}

// A glowing wall in the dark, with glass in front of it: only light that went through arrives.
struct DarkStage : Stage {
    DarkStage() {
        darken();
        set(materials[0], kRedGlass);
        set(materials[1], kBlueGlass);
        setWall(glm::vec3(1.0f));
        place(box({60, 40, 2}, materials[2]), {0, 0, -20});
    }
    void setWall(glm::vec3 colour) { set(materials[2], {.albedo = colour, .roughness = 1.0f, .emission = 0.8f}); }
};

std::array<int, 3> middle(const std::vector<uint8_t>& image) {
    const uint8_t* pixel = &image[(kSmall.height / 2 * kSmall.width + kSmall.width / 2) * 4];
    return {pixel[0], pixel[1], pixel[2]};
}
bool isClose(const std::array<int, 3>& a, const std::array<int, 3>& b) {
    return std::abs(a[0] - b[0]) <= 1 && std::abs(a[1] - b[1]) <= 1 && std::abs(a[2] - b[2]) <= 1;
}

// The middle of the image has to look as if the wall itself had this colour.
void checkWallSeenAs(gpu::Context& context, World& withGlass, glm::vec3 colour, const char* what) {
    DarkStage expected;
    expected.setWall(colour);
    Session a(context, kSmall), b(context, kSmall);
    const std::array<int, 3> actual = middle(a.image(withGlass, 2)), wanted = middle(b.image(expected.world, 2));
    CHECK_MSG(isClose(actual, wanted), "{}: {} {} {} instead of {} {} {}", what, actual[0], actual[1], actual[2], wanted[0], wanted[1], wanted[2]);
}
} // namespace

VX_TEST("render.glass_tints_with_its_thickness") {
    withGpu([](gpu::Context& context) {
        for (const int thickness : {1, 8, 24}) {
            DarkStage stage;
            stage.place(stage.box({40, 30, thickness}, stage.materials[0]), {0, 0, 0});
            checkWallSeenAs(context, stage.world, throughGlass(kRedGlass, float(thickness)) * kNotReflected, "one pane");
        }
    });
}

VX_TEST("render.touching_glass") {
    withGpu([](gpu::Context& context) {
        const glm::vec3 one = throughGlass(kRedGlass, 8.0f) * kNotReflected;
        DarkStage groups; // the same material in two groups that touch
        const Uuid pane = groups.box({40, 30, 4}, groups.materials[0]);
        groups.place(pane, {0, 0, 0});
        groups.place(pane, {0, 0, 4});
        checkWallSeenAs(context, groups.world, one, "two groups of one material");

        const glm::vec3 both = throughGlass(kRedGlass, 4.0f) * throughGlass(kBlueGlass, 4.0f) * kNotReflected * kNotReflected;
        DarkStage half;
        const Uuid definition = half.box({40, 30, 8}, half.materials[0]);
        VoxelVolume other;
        vxtest::fillBox(other, {-20, -15, -4}, {20, 15, 0}, half.materials[1]);
        vxtest::setVoxels(half.world, definition, allRuns(other));
        half.place(definition, {0, 0, 0});
        checkWallSeenAs(context, half.world, both, "two materials in one group");

        DarkStage different;
        different.place(different.box({40, 30, 4}, different.materials[0]), {0, 0, 4});
        different.place(different.box({40, 30, 4}, different.materials[1]), {0, 0, 0});
        checkWallSeenAs(context, different.world, both, "two materials in two groups");
        mustApply(different.world, SetComponent{different.place(different.box({4, 4, 4}, different.materials[1]), {0, 0, 14}), Disabled{}});
        checkWallSeenAs(context, different.world, both, "with a hidden pane");

        // One group ends in the middle of the other one and has something further back: the glass goes on up to that.
        DarkStage inside;
        inside.place(inside.box({40, 30, 24}, inside.materials[0]), {0, 0, 0}); // z from -12 to 12
        VoxelVolume parts;
        vxtest::fillBox(parts, {-20, -15, 8}, {20, 15, 12}, inside.materials[0]);
        vxtest::fillBox(parts, {-20, -15, -6}, {20, 15, -4}, inside.materials[2]);
        inside.place(vxtest::addDefinition(inside.world, parts, "pane and wall"), {0, 0, 0});
        checkWallSeenAs(context, inside.world, throughGlass(kRedGlass, 16.0f) * kNotReflected, "a wall inside of glass");
    });
}

VX_TEST("render.rays_pass_a_limited_number_of_surfaces") {
    withGpu([](gpu::Context& context) {
        DarkStage stage;
        stage.set(stage.materials[0], {.albedo = glm::vec3(1.0f), .roughness = 0.1f, .transmission = 1.0f});
        const Uuid pane = stage.box({30, 20, 1}, stage.materials[0]);
        for (int i = 0; i < 4; ++i) stage.place(pane, {0, 0, i * 3});
        Session session(context, kSmall);
        session.settings.maxTransparentSurfaces = 4;
        const std::array<int, 3> visible = middle(session.image(stage.world, 2));
        session.settings.maxTransparentSurfaces = 3;
        const std::array<int, 3> hidden = middle(session.image(stage.world, 2));
        CHECK_MSG(visible[0] > 100 && hidden[0] == 0, "{} and {}", visible[0], hidden[0]);
    });
}

VX_TEST("render.glass_colours_the_light_behind_it") {
    withGpu([](gpu::Context& context) {
        const auto lit = [&](std::optional<MaterialAsset> glass, glm::vec3 sunColour) {
            Stage stage;
            stage.darken();
            const Transform fromAbove{{0, 100, 0}, glm::angleAxis(glm::radians(-90.0f), glm::vec3(1, 0, 0))};
            mustApply(stage.world, CreateEntity{generateUuid(), {Name{"Sun"}, fromAbove, SunLight{sunColour, 3.0f}}});
            stage.set(stage.materials[1], {.albedo = glm::vec3(0.8f), .roughness = 1.0f});
            stage.place(stage.box({40, 4, 40}, stage.materials[1]), {0, -8, 0});
            if (glass) {
                stage.set(stage.materials[0], *glass);
                stage.place(stage.box({40, 5, 40}, stage.materials[0]), {0, 40, 0});
            }
            Session session(context, kSmall);
            const std::vector<uint8_t> image = session.image(stage.world, 2);
            const uint8_t* pixel = &image[(53 * kSmall.width + kSmall.width / 2) * 4];
            return std::array<int, 3>{pixel[0], pixel[1], pixel[2]};
        };
        const std::array<int, 3> actual = lit(kRedGlass, glm::vec3(1.0f)), expected = lit({}, throughGlass(kRedGlass, 5.0f));
        CHECK_MSG(isClose(actual, expected) && actual[0] > actual[1] + 20, "{} {} {} instead of {} {} {}", actual[0], actual[1], actual[2],
                  expected[0], expected[1], expected[2]);
        MaterialAsset opaque = kRedGlass;
        opaque.transmission = 0.0f;
        CHECK(lit(opaque, glm::vec3(1.0f))[0] == 0);

        // Light too weak to be seen is not looked for. What counts is what arrives, not which part of the light that is.
        const MaterialAsset dark{.albedo = glm::vec3(0.01f), .roughness = 0.1f, .transmission = 0.9f, .tintDistance = 2.5f}; // a 10,000th
        const std::array<int, 3> strong = lit(dark, glm::vec3(1e4f)), weak = lit({}, glm::vec3(0.9f));
        CHECK_MSG(isClose(strong, weak) && strong[0] > 50, "{} instead of {}", strong[0], weak[0]);
        CHECK(lit(dark, glm::vec3(1.0f))[0] == 0);
    });
}

VX_TEST("render.glass_can_be_picked") {
    withGpu([](gpu::Context& context) {
        DarkStage stage;
        const Uuid pane = stage.place(stage.box({40, 30, 1}, stage.materials[0]), {0, 0, 0});
        Session session(context, kSmall);
        CHECK(session.pick(stage.world, {kSmall.width / 2, kSmall.height / 2}).entity == pane);
    });
}

VX_TEST("gpu_assisted.test_scene") { // slow: checks shader accesses on the GPU as well
    withGpu(
        [](gpu::Context& context) {
            World world;
            app::buildScene(world, app::SceneKind::Test);
            app::renderHeadless(context, world, {.shaderDir = kShaderDir, .extent = kSmall, .samples = 2, .settings = classicReflections()});
        },
        gpu::Validation::GpuAssisted);
}
VX_TEST("gpu_assisted.glass_scene") {
    withGpu(
        [](gpu::Context& context) {
            World world;
            app::buildScene(world, app::SceneKind::Glass);
            app::renderHeadless(context, world, {.shaderDir = kShaderDir, .extent = kSmall, .samples = 2, .settings = classicReflections()});
        },
        gpu::Validation::GpuAssisted);
}
