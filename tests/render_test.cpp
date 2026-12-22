// Tests on a real Vulkan device, normally lavapipe. All of them run with synchronization validation
// and fail on any validation message (design 3.3).
//
// VX_REQUIRE_GPU=1     fail instead of skip when there is no usable device or validation layer (CI)
// VX_UPDATE_GOLDEN=1   write tests/golden/*.png instead of comparing
#include "test.h"

#include "app/headless.h"
#include "app/scenes.h"
#include "app/self_test.h"
#include "core/systems.h"
#include "core/voxel_ops.h"
#include "gpu/barrier.h"
#include "gpu/frame_ring.h"
#include "render/extract.h"
#include "render/renderer.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>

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

    void frame(World& world) {
        propagateTransforms(world);
        render::SceneView view = render::extract(world);
        renderer_.prepare(view);
        gpu::FrameSlot& slot = frames_.waitForSlot();
        timer_.collect(slot.index);
        frames_.begin(slot);
        timer_.begin(slot.cmd, slot.index);
        renderer_.record(slot.cmd, slot.index, view, timer_);
        frames_.submit(slot, VK_NULL_HANDLE);
    }
    // Renders the current world until it has accumulated exactly `samples`.
    std::vector<uint8_t> image(World& world, uint32_t samples) {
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
};

Uuid findModel(const World& world) {
    Uuid id;
    world.assets().forEach([&](AssetHandle<VoxelModel>, const AssetInfo& info, const VoxelModel&) { id = info.id; });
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

        std::vector<VoxelEdit> diagonal, slab, block;
        for (uint16_t i = 0; i < 40; ++i) diagonal.push_back({i, i, uint16_t(55 - i), 12});
        for (uint16_t x = 0; x < 48; ++x)
            for (uint16_t y = 0; y < 40; ++y) slab.push_back({x, y, 30, 0});
        for (uint16_t x = 40; x < 64; ++x)
            for (uint16_t z = 40; z < 64; ++z) block.push_back({x, 10, z, 14});
        const Command commands[]{
            SetVoxels{model, diagonal},
            SetVoxels{model, slab},
            ResizeModel{model, {40, 24, 56}, {}}, // shrink
            ResizeModel{model, {64, 40, 64}, {}}, // grow within the capacity
            SetVoxels{model, block},
            ResizeModel{model, {70, 40, 64}, {}}, // reallocate
            SetVoxels{model, {{69, 10, 62, 15}, {68, 10, 62, 15}, {67, 10, 62, 15}, {66, 10, 62, 15}}},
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
        world.assets().create(makeVoxelModel(glm::uvec3(256)), {.id = model, .name = "big", .source = {}, .modified = false});
        apply(world, CreateEntity{generateUuid(), {Name{"Camera"}, Transform{{0, 0, 300}, {1, 0, 0, 0}, 1.0f}, Camera{}, ActiveCamera{}}});
        apply(world, CreateEntity{generateUuid(), {Name{"Model"}, Transform{{-128, -128, -128}, {1, 0, 0, 0}, 1.0f}, VoxelModelRef{model}}});
        apply(world, CreateEntity{generateUuid(), {Name{"Sky"}, Environment{{0.2f, 0.4f, 0.9f}, {0.9f, 0.9f, 0.9f}, 0.5f}}});
        Session session(context, kSmall);
        const std::vector<uint8_t> empty = session.image(world, 2);

        std::vector<VoxelEdit> edits; // one voxel in each of the 8^3 chunks: 16 MiB to upload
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

// A model the GPU cannot hold must be reported, not crash, and must not affect the next one (design 7.1).
VX_TEST("render.unsupported_model_is_reported") {
    withGpu([](gpu::Context& context) {
        World world;
        const auto show = [&](glm::uvec3 dims) {
            const Uuid model = generateUuid(), entity = generateUuid();
            VoxelModel voxels = makeVoxelModel(dims);
            applySetVoxels(voxels, std::vector<VoxelEdit>{{4, 4, 4, 1}, {5, 4, 4, 1}, {4, 5, 4, 1}});
            world.assets().create(std::move(voxels), {.id = model, .name = "model", .source = {}, .modified = false});
            apply(world, CreateEntity{entity, {Name{"Model"}, Transform{}, VoxelModelRef{model}}});
            return entity;
        };
        apply(world, CreateEntity{generateUuid(), {Name{"Camera"}, Transform{{5, 5, 15}, {1, 0, 0, 0}, 1.0f}, Camera{}, ActiveCamera{}}});
        apply(world, CreateEntity{generateUuid(), {Name{"Sky"}, Environment{{0.2f, 0.4f, 0.9f}, {0.9f, 0.9f, 0.9f}, 0.5f}}});
        Session session(context, kSmall);
        const std::vector<uint8_t> empty = session.image(world, 2);

        const Uuid tooLarge = show({context.limits().maxImageDimension3D + 1, 32, 32});
        std::puts("        (the next error is expected)");
        std::fflush(stdout);
        CHECK(session.image(world, 2) == empty);
        CHECK(!session.renderer().problem().empty());

        apply(world, DestroyEntity{tooLarge});
        show(glm::uvec3(32));
        CHECK(session.image(world, 2) != empty);
        CHECK(session.renderer().problem().empty());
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
