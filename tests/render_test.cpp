// Tests on a real Vulkan device, normally lavapipe. All of them run with synchronization validation
// and fail on any validation message (design 3.3).
//
// VX_REQUIRE_GPU=1     fail instead of skip when there is no usable device or validation layer (CI)
// VX_UPDATE_GOLDEN=1   write tests/golden/*.png instead of comparing
#include "test.h"

#include "app/headless.h"
#include "app/scenes.h"
#include "app/self_test.h"
#include "core/raycast.h"
#include "core/systems.h"
#include "core/voxel_ops.h"
#include "gpu/barrier.h"
#include "gpu/frame_ring.h"
#include "io/project_file.h"
#include "render/extract.h"
#include "render/renderer.h"
#include "temp_dir.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <optional>
#include <random>

using namespace vx;

namespace {

constexpr VkExtent2D kSmall{160, 90};
const std::filesystem::path kShaderDir = VX_SHADER_DIR;

bool environmentFlag(const char* name) {
    const char* value = std::getenv(name);
    return value && *value && *value != '0';
}

[[noreturn]] void skipOrFail(const std::string& reason) {
    if (environmentFlag("VX_REQUIRE_GPU")) throw vxtest::Failure(reason);
    throw vxtest::Skipped(reason);
}

std::unique_ptr<gpu::Context> makeContext(gpu::Validation validation) {
    std::unique_ptr<gpu::Context> context;
    try {
        context = std::make_unique<gpu::Context>(gpu::ContextDesc{.validation = validation});
        context->selectDevice(VK_NULL_HANDLE, "");
    } catch (const gpu::Error& error) {
        skipOrFail(error.what());
    }
    if (!context->validationActive()) skipOrFail("the validation layer is not installed");
    return context;
}

// Runs `body` with a context of its own; afterwards nothing may be leaked or reported.
void withGpu(const std::function<void(gpu::Context&)>& body, gpu::Validation validation = gpu::Validation::Sync) {
    std::unique_ptr<gpu::Context> context = makeContext(validation);
    const auto stats = context->validationStats();
    body(*context);
    CHECK_MSG(context->liveAllocations() == 0, "{} GPU allocations leaked", context->liveAllocations());
    context.reset();
    CHECK_MSG(stats->messages == 0, "{} validation messages, see above", stats->messages.load());
}

// A renderer that stays alive between edits, like in the windowed app.
class Session {
public:
    Session(gpu::Context& context, VkExtent2D extent)
        : context_(context), renderer_(context, {.shaderDir = kShaderDir, .extent = extent}), frames_(context), timer_(context) {}
    ~Session() { context_.waitIdle(); }

    render::Renderer& renderer() { return renderer_; }

    void frame(World& world, std::optional<render::PickRequest> pick = {}) {
        propagateTransforms(world);
        render::SceneView view = render::extract(world);
        renderer_.prepare(view);
        gpu::FrameSlot& slot = frames_.waitForSlot();
        timer_.collect(slot.index);
        if (const auto answer = renderer_.collectPick(slot.index)) lastPick_ = answer;
        frames_.begin(slot);
        timer_.begin(slot.cmd, slot.index);
        renderer_.record(slot.cmd, slot.index, view, timer_, pick);
        frames_.submit(slot, VK_NULL_HANDLE);
    }
    // What is under this pixel?
    render::Pick pick(World& world, glm::uvec2 pixel) {
        static uint64_t id = 0;
        frame(world, render::PickRequest{pixel, ++id});
        for (int i = 0; !lastPick_ || lastPick_->request.id != id; ++i) {
            CHECK(i < 10);
            frame(world);
        }
        CHECK(lastPick_->request.pixel == pixel);
        return *lastPick_;
    }
    RenderSettings settings;

    // Renders the current world until it has accumulated exactly `samples`.
    std::vector<uint8_t> image(World& world, uint32_t samples) {
        renderer_.apply({.maxSteps = 1}); // start again, even if nothing has changed
        renderer_.apply(settings);
        frame(world);
        for (int i = 0; renderer_.uploadsPending() || renderer_.samples() < samples; ++i) {
            CHECK_MSG(i < 1000, "the image never settles");
            frame(world);
        }
        CHECK(renderer_.samples() == samples);
        context_.waitIdle();
        const std::vector<std::byte> bytes = gpu::readImage(context_, renderer_.output(), 4);
        const auto* first = reinterpret_cast<const uint8_t*>(bytes.data());
        return {first, first + bytes.size()};
    }

private:
    gpu::Context& context_;
    render::Renderer renderer_;
    gpu::FrameRing frames_;
    gpu::GpuTimer timer_;
    std::optional<render::Pick> lastPick_;
};

Uuid findModel(const World& world) {
    Uuid id;
    world.assets().models.forEach([&](AssetHandle<VoxelModel>, const AssetInfo& info, const VoxelModel&) { id = info.id; });
    return id;
}

void apply(World& world, const Command& command) {
    const ApplyResult result = world.apply(command);
    CHECK_MSG(result.ok, "{}", result.error);
}

void checkGolden(app::SceneKind kind, const char* name, app::HeadlessDesc desc) {
    withGpu([&](gpu::Context& context) {
        World world;
        app::buildScene(world, kind);
        desc.shaderDir = kShaderDir;
        const io::ImageRgba8 image = app::renderHeadless(context, world, desc).image;

        const std::filesystem::path golden = std::filesystem::path(VX_SOURCE_DIR) / "tests/golden" / name;
        if (environmentFlag("VX_UPDATE_GOLDEN")) {
            io::writePng(golden, image);
            return;
        }
        const io::ImageDifference difference = io::compare(image, io::readPng(golden));
        if (io::isWithinGoldenTolerance(difference)) return;
        const std::filesystem::path actual = std::filesystem::path(VX_TEST_OUTPUT_DIR) / name;
        std::filesystem::create_directories(actual.parent_path());
        io::writePng(actual, image);
        CHECK_MSG(false, "mean difference {:.3f}/255, {:.2f}% outliers, largest {}: compare {} with {}", difference.meanAbsolute,
                  difference.fractionOutliers * 100.0, difference.largest, actual.string(), golden.string());
    });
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
                {.extent = app::kGoldenExtent, .samples = app::kGoldenSamples, .settings = {.reflections = true}});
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
        const Uuid model = findModel(world);
        Session session(context, kSmall);
        constexpr uint32_t kSamples = 3;
        std::vector<uint8_t> previous = session.image(world, kSamples);

        std::vector<VoxelRun> diagonal, slab, block;
        for (uint16_t i = 0; i < 40; ++i) diagonal.push_back({i, i, uint16_t(55 - i), 12});
        for (uint16_t x = 0; x < 48; ++x)
            for (uint16_t y = 0; y < 40; ++y) slab.push_back({x, y, 30, 0});
        for (uint16_t x = 40; x < 64; ++x)
            for (uint16_t z = 40; z < 64; ++z) block.push_back({x, 10, z, 14});
        const Command commands[]{
            SetVoxels{model, diagonal},
            SetVoxels{model, slab},
            ResizeModel{.model = model, .dims = {40, 24, 56}}, // shrink
            ResizeModel{.model = model, .dims = {64, 40, 64}}, // grow within the capacity
            SetVoxels{model, block},
            ResizeModel{.model = model, .dims = {80, 40, 64}, .offset = {10, 0, 0}}, // reallocate
            SetVoxels{model, {{50, 10, 62, 15, 30}}},
        };
        for (std::size_t i = 0; i < std::size(commands); ++i) {
            apply(world, commands[i]);
            const std::vector<uint8_t> incremental = session.image(world, kSamples);
            CHECK(session.renderer().problem().empty());
            const std::vector<uint8_t> fresh = Session(context, kSmall).image(world, kSamples);
            CHECK_MSG(incremental == fresh, "stale voxels after command {}", i);
            CHECK_MSG(i == 3 || i == 5 || incremental != previous, "command {} had no visible effect", i);
            previous = incremental;
        }
    });
}

VX_TEST("render.large_edits_are_spread_over_frames") { // the 8 MiB upload budget (design 9)
    withGpu([](gpu::Context& context) {
        World world;
        const Uuid model = generateUuid();
        apply(world, CreateModel{model, "big", encodeModel(makeVoxelModel(glm::uvec3(256)))});
        apply(world, CreateEntity{generateUuid(), {Name{"Camera"}, Transform{{0, 0, 300}, {1, 0, 0, 0}}, Camera{}, ActiveCamera{}}});
        apply(world, CreateEntity{generateUuid(), {Name{"Model"}, Transform{{-128, -128, -128}, {1, 0, 0, 0}}, VoxelModelRef{model}}});
        apply(world, CreateEntity{generateUuid(), {Name{"Sky"}, Environment{{0.2f, 0.4f, 0.9f}, {0.9f, 0.9f, 0.9f}, 0.5f}}});
        Session session(context, kSmall);
        const std::vector<uint8_t> empty = session.image(world, 2);

        std::vector<VoxelRun> edits; // one voxel in each of the 8^3 chunks: 16 MiB to upload
        for (uint16_t i = 0; i < 512; ++i)
            edits.push_back({uint16_t(i % 8 * 32 + 9), uint16_t(i / 8 % 8 * 32 + 9), uint16_t(i / 64 * 32 + 9), 1});
        apply(world, SetVoxels{model, edits});
        session.frame(world);
        CHECK(session.renderer().uploadsPending());
        const std::vector<uint8_t> incremental = session.image(world, 2);
        CHECK(incremental != empty);
        CHECK(incremental == Session(context, kSmall).image(world, 2));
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
                apply(world, SetComponent{id.value, component});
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

VX_TEST("render.empty_world") { // no camera, no model, no lights: sky only, no errors
    withGpu([](gpu::Context& context) {
        World world;
        Session session(context, kSmall);
        CHECK(session.image(world, 2).size() == std::size_t(kSmall.width) * kSmall.height * 4);
    });
}

// ---- several models (design v2 6.1) --------------------------------------------------------------

namespace {
struct Stage { // a camera at (0, 0, 60) looking along -z, a sky, and three materials
    Stage() {
        apply(world, CreateEntity{generateUuid(), {Name{"Camera"}, Transform{{0, 0, 60}, {1, 0, 0, 0}}, Camera{}, ActiveCamera{}}});
        apply(world, CreateEntity{sky, {Name{"Sky"}, Environment{{0.2f, 0.4f, 0.9f}, {0.9f, 0.9f, 0.9f}, 0.8f}}});
        for (const glm::vec3 colour : {glm::vec3(0.8f, 0.1f, 0.1f), {0.1f, 0.8f, 0.1f}, {0.1f, 0.1f, 0.8f}}) {
            materials.push_back(generateUuid());
            apply(world, CreateMaterial{materials.back(), "m", {.albedo = colour}});
        }
    }
    Uuid box(glm::uvec3 dims, Uuid material) { // pivot in the middle
        VoxelModel voxels = makeVoxelModel(dims);
        voxels.pivot = glm::ivec3(dims) / 2;
        voxels.palette[1] = material;
        std::vector<VoxelRun> runs;
        for (uint32_t z = 0; z < dims.z; ++z)
            for (uint32_t y = 0; y < dims.y; ++y) runs.push_back({0, uint16_t(y), uint16_t(z), 1, uint16_t(dims.x)});
        applySetVoxels(voxels, runs);
        const Uuid id = generateUuid();
        apply(world, CreateModel{id, "box", encodeModel(voxels)});
        return id;
    }
    Uuid place(Uuid model, glm::vec3 position) {
        const Uuid id = generateUuid();
        apply(world, CreateEntity{id, {Name{"Box"}, Transform{position, {1, 0, 0, 0}}, VoxelModelRef{model}}});
        return id;
    }
    void darken() { apply(world, SetComponent{sky, Environment{glm::vec3(0.0f), glm::vec3(0.0f), 0.0f}}); }

    World world;
    Uuid sky = generateUuid();
    std::vector<Uuid> materials;
};
} // namespace

VX_TEST("golden.models_scene") { // 20 entities that share 5 models, some overlapping
    checkGolden(app::SceneKind::Models, "models_scene.png", {.extent = app::kGoldenExtent, .samples = 4});
}

VX_TEST("render.instances_share_their_model") {
    withGpu([](gpu::Context& context) {
        Stage stage;
        const Uuid box = stage.box({8, 8, 8}, stage.materials[0]);
        const Uuid left = stage.place(box, {-14, 0, 0}), right = stage.place(box, {14, 0, 0});
        Session session(context, kSmall);
        const glm::uvec2 leftPixel(56, 45), rightPixel(103, 45);
        CHECK(session.pick(stage.world, leftPixel).entity == left && session.pick(stage.world, rightPixel).entity == right);
        const std::vector<uint8_t> before = session.image(stage.world, 2);
        apply(stage.world, SetPaletteSlot{box, 2, stage.materials[1]});
        apply(stage.world, SetVoxels{box, {{0, 3, 7, 0, 8}, {0, 4, 7, 0, 8}, {0, 3, 6, 2, 8}, {0, 4, 6, 2, 8}}}); // one edit changes both
        const std::vector<uint8_t> after = session.image(stage.world, 2);
        const auto differsAt = [&](glm::uvec2 p) { return !std::equal(&before[(p.y * kSmall.width + p.x) * 4], &before[(p.y * kSmall.width + p.x) * 4] + 3, &after[(p.y * kSmall.width + p.x) * 4]); };
        CHECK(session.pick(stage.world, leftPixel).voxel.z == 6 && session.pick(stage.world, rightPixel).voxel.z == 6);
        CHECK(differsAt(leftPixel) && differsAt(rightPixel));
    });
}

VX_TEST("render.pick_names_entity_voxel_and_face") {
    withGpu([](gpu::Context& context) {
        Stage stage;
        const Uuid back = stage.place(stage.box({40, 40, 4}, stage.materials[0]), {0, 0, -20});
        const Uuid front = stage.place(stage.box({8, 8, 8}, stage.materials[1]), {0, 0, 10});
        Session session(context, {200, 200});
        render::Pick pick = session.pick(stage.world, {100, 100});
        CHECK(pick.entity == front && pick.voxel == glm::ivec3(4, 3, 7) && pick.normal == glm::ivec3(0, 0, 1));
        pick = session.pick(stage.world, {65, 65});
        CHECK(pick.entity == back && pick.voxel.z == 3 && pick.normal == glm::ivec3(0, 0, 1));
        CHECK(session.pick(stage.world, {2, 2}).entity.isNull()); // sky

        apply(stage.world, SetComponent{front, Disabled{}});
        CHECK(session.pick(stage.world, {100, 100}).entity == back);
        apply(stage.world, SetComponent{back, Transform{{0, 30, -20}, {1, 0, 0, 0}}});
        pick = session.pick(stage.world, {100, 77});
        CHECK(pick.entity == back && pick.voxel.y == 0);
        const Uuid below = stage.place(stage.box({8, 8, 40}, stage.materials[2]), {0, -10, 0});
        pick = session.pick(stage.world, {100, 117});
        CHECK(pick.entity == below && pick.voxel.y == 7 && pick.normal == glm::ivec3(0, 1, 0));
    });
}

// The editor continues a stroke with its own rays: they have to agree with the image.
VX_TEST("render.cpu_rays_agree_with_the_image") {
    withGpu([](gpu::Context& context) {
        World world;
        app::buildScene(world, app::SceneKind::Test);
        Session session(context, {161, 90}); // an odd width, on purpose
        const VoxelModel& model = *world.assets().models.get(findModel(world));
        propagateTransforms(world);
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
                Ray ray = cameraRay(camera, fovY, 161.0f / 90.0f, {(float(x) + 0.5f) / 161.0f, (float(y) + 0.5f) / 90.0f});
                ray.origin += glm::vec3(model.pivot); // the model stands at the origin
                const std::optional<VoxelHit> hit = raycast(model, ray);
                ++count;
                hits += hit.has_value();
                // The image is jittered within a pixel, so the neighbouring voxel or the other side of an edge is fine.
                const bool agrees = hit.has_value() != pick.entity.isNull() &&
                                    (!hit || glm::all(glm::lessThanEqual(glm::abs(hit->cell - pick.voxel), glm::ivec3(1))));
                differences += !agrees;
            }
        }
        CHECK_MSG(hits > 30 && differences * 20 < count, "{} of {} rays differ, {} hits", differences, count, hits);
    });
}

VX_TEST("render.models_come_and_go") { // GPU volumes are reused; the image is always that of a new renderer
    withGpu([](gpu::Context& context) {
        Stage stage;
        Session session(context, kSmall);
        std::mt19937 rng(23);
        std::vector<Uuid> models, entities;
        for (int step = 0; step < 60; ++step) {
            for (int i = 0; i < 3; ++i) {
                const glm::vec3 position(float(rng() % 60) - 30.0f, float(rng() % 30) - 15.0f, float(rng() % 40) - 40.0f);
                switch (rng() % 6) {
                case 0:
                case 1: models.push_back(stage.box({1 + rng() % 40, 1 + rng() % 40, 1 + rng() % 20}, stage.materials[rng() % 3])); break;
                case 2:
                case 3:
                    if (!models.empty()) entities.push_back(stage.place(models[rng() % models.size()], position));
                    break;
                case 4:
                    if (entities.empty()) break;
                    apply(stage.world, DestroyEntity{entities.back()});
                    entities.pop_back();
                    break;
                default:
                    if (models.empty()) break;
                    if (stage.world.apply(DestroyModel{models.front()}).ok) models.erase(models.begin()); // unless it is in use
                    else apply(stage.world, SetVoxels{models.front(), {{0, 0, 0, uint8_t(rng() % 2)}}});
                }
            }
            session.frame(stage.world);
            if (step % 10 != 9) continue;
            CHECK(session.image(stage.world, 1) == Session(context, kSmall).image(stage.world, 1));
            CHECK(session.renderer().problem().empty());
        }
        CHECK(models.size() > 5 && entities.size() > 5);
    });
}

VX_TEST("render.more_models_than_fit_at_once") { // 50 models, of which the nearest 32 are drawn
    withGpu([](gpu::Context& context) {
        Stage stage;
        std::vector<Uuid> entities;
        for (int i = 0; i < 50; ++i)
            entities.push_back(stage.place(stage.box({6, 6, 6}, stage.materials[std::size_t(i % 3)]), {i % 10 * 8 - 36, i / 10 * 8 - 16, -i}));
        Session session(context, kSmall);
        for (int round = 0; round < 3; ++round) {
            session.image(stage.world, 1);
            CHECK(session.renderer().problem().empty());
            for (int i = 0; i < 20; ++i) { // hide the nearest ones: others take their place
                const Uuid id = entities[std::size_t(round * 10 + i) % 50];
                if (stage.world.registry().all_of<Disabled>(stage.world.find(id))) apply(stage.world, RemoveComponent{id, componentIndex<Disabled>()});
                else apply(stage.world, SetComponent{id, Disabled{}});
            }
            CHECK(session.image(stage.world, 1) == Session(context, kSmall).image(stage.world, 1));
        }
    });
}

VX_TEST("render.changing_a_material_changes_every_model") {
    withGpu([](gpu::Context& context) {
        Stage stage;
        stage.place(stage.box({8, 8, 8}, stage.materials[0]), {-14, 0, 0});
        stage.place(stage.box({8, 8, 8}, stage.materials[0]), {14, 0, 0});
        Session session(context, kSmall);
        session.image(stage.world, 2);
        apply(stage.world, SetMaterial{stage.materials[0], {.albedo = {0.0f, 1.0f, 0.0f}}});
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
        apply(world, SetVoxelSize{3.0f});
        CHECK(app::renderHeadless(context, world, desc).image.pixels == before);
    });
}

VX_TEST("render.a_reopened_project_looks_the_same") { // E3
    withGpu([](gpu::Context& context) {
        const vxtest::TempDir dir;
        World world;
        app::buildScene(world, app::SceneKind::Test);
        io::SavedModels saved;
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
                {.extent = app::kGoldenExtent, .samples = 8, .settings = {.reflections = true}});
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
        apply(world, SetMaterial{materials[0], kRedGlass});
        apply(world, SetMaterial{materials[1], kBlueGlass});
        setWall(glm::vec3(1.0f));
        place(box({60, 40, 2}, materials[2]), {0, 0, -20});
    }
    void setWall(glm::vec3 colour) { apply(world, SetMaterial{materials[2], {.albedo = colour, .roughness = 1.0f, .emission = 0.8f}}); }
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
        for (const uint32_t thickness : {1u, 8u, 24u}) {
            DarkStage stage;
            stage.place(stage.box({40, 30, thickness}, stage.materials[0]), {0, 0, 0});
            checkWallSeenAs(context, stage.world, throughGlass(kRedGlass, float(thickness)) * kNotReflected, "one pane");
        }
    });
}

VX_TEST("render.touching_glass") {
    withGpu([](gpu::Context& context) {
        const glm::vec3 one = throughGlass(kRedGlass, 8.0f) * kNotReflected;
        DarkStage models; // the same material in two models that touch
        const Uuid pane = models.box({40, 30, 4}, models.materials[0]);
        models.place(pane, {0, 0, 0});
        models.place(pane, {0, 0, 4});
        checkWallSeenAs(context, models.world, one, "two models of one material");

        DarkStage slots; // the same material in two palette slots
        const Uuid model = slots.box({40, 30, 8}, slots.materials[0]);
        apply(slots.world, SetPaletteSlot{model, 2, slots.materials[0]});
        SetVoxels half{model, {}};
        for (int z = 0; z < 4; ++z)
            for (int y = 0; y < 30; ++y) half.runs.push_back({0, uint16_t(y), uint16_t(z), 2, 40});
        apply(slots.world, half);
        slots.place(model, {0, 0, 0});
        checkWallSeenAs(context, slots.world, one, "two slots of one material");

        const glm::vec3 both = throughGlass(kRedGlass, 4.0f) * throughGlass(kBlueGlass, 4.0f) * kNotReflected * kNotReflected;
        apply(slots.world, SetPaletteSlot{model, 2, slots.materials[1]});
        checkWallSeenAs(context, slots.world, both, "two materials in one model");

        DarkStage different;
        different.place(different.box({40, 30, 4}, different.materials[0]), {0, 0, 4});
        different.place(different.box({40, 30, 4}, different.materials[1]), {0, 0, 0});
        checkWallSeenAs(context, different.world, both, "two materials in two models");
        apply(different.world, SetComponent{different.place(different.box({4, 4, 4}, different.materials[1]), {0, 0, 14}), Disabled{}});
        checkWallSeenAs(context, different.world, both, "with a hidden pane");
    });
}

VX_TEST("render.rays_pass_a_limited_number_of_surfaces") {
    withGpu([](gpu::Context& context) {
        DarkStage stage;
        apply(stage.world, SetMaterial{stage.materials[0], {.albedo = glm::vec3(1.0f), .roughness = 0.1f, .transmission = 1.0f}});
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
            apply(stage.world, CreateEntity{generateUuid(), {Name{"Sun"}, fromAbove, SunLight{sunColour, 3.0f}}});
            apply(stage.world, SetMaterial{stage.materials[1], {.albedo = glm::vec3(0.8f), .roughness = 1.0f}});
            stage.place(stage.box({40, 4, 40}, stage.materials[1]), {0, -8, 0});
            if (glass) {
                apply(stage.world, SetMaterial{stage.materials[0], *glass});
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
            app::renderHeadless(context, world, {.shaderDir = kShaderDir, .extent = kSmall, .samples = 2, .settings = {.reflections = true}});
        },
        gpu::Validation::GpuAssisted);
}
VX_TEST("gpu_assisted.glass_scene") {
    withGpu(
        [](gpu::Context& context) {
            World world;
            app::buildScene(world, app::SceneKind::Glass);
            app::renderHeadless(context, world, {.shaderDir = kShaderDir, .extent = kSmall, .samples = 2, .settings = {.reflections = true}});
        },
        gpu::Validation::GpuAssisted);
}
