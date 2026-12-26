// What the tests of the renderer have in common: a device, a renderer that stays alive, a small scene.
#pragma once

#include "test.h"
#include "world_state.h"

#include "app/headless.h"
#include "app/scenes.h"
#include "app/self_test.h"
#include "core/systems.h"
#include "gpu/frame_ring.h"
#include "render/extract.h"
#include "render/renderer.h"

#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vxtest {
using namespace vx;

inline constexpr VkExtent2D kSmall{160, 90};
inline const std::filesystem::path kShaderDir = VX_SHADER_DIR;

[[noreturn]] inline void skipOrFail(const std::string& reason) {
    if (environmentFlag("VX_REQUIRE_GPU")) throw vxtest::Failure(reason);
    throw vxtest::Skipped(reason);
}

inline std::unique_ptr<gpu::Context> makeContext(gpu::Validation validation) {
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
inline void withGpu(const std::function<void(gpu::Context&)>& body, gpu::Validation validation = gpu::Validation::Sync) {
    std::unique_ptr<gpu::Context> context = makeContext(validation);
    const auto stats = context->validationStats();
    body(*context);
    CHECK_MSG(context->liveAllocations() == 0, "{} GPU allocations leaked", context->liveAllocations());
    context.reset();
    CHECK_MSG(stats->messages == 0, "{} validation messages, see above", stats->messages.load());
}

inline RenderSettings classicReflections() {
    RenderSettings settings = app::plainSettings();
    settings.reflections = true;
    return settings;
}

// A renderer that stays alive between edits, like in the windowed app.
class Session {
public:
    Session(gpu::Context& context, VkExtent2D extent)
        : context_(context), renderer_(context, {.shaderDir = kShaderDir, .extent = extent, .settings = app::plainSettings(), .decodeImage = io::decodeImage}), frames_(context), timer_(context) {}
    ~Session() { context_.waitIdle(); }

    render::Renderer& renderer() { return renderer_; }

    void frame(World& world, std::optional<render::PickRequest> pick = {}) {
        updateDerived(world);
        const render::SceneView view = render::extract(world, options);
        renderer_.prepare(view);
        gpu::FrameSlot& slot = frames_.waitForSlot();
        timer_.collect(slot.index);
        if (const auto answer = renderer_.collectPick(slot.index)) lastPick_ = answer;
        frames_.begin(slot);
        timer_.begin(slot.cmd, slot.index);
        renderer_.record(slot.cmd, slot.index, view, timer_, pick);
        frames_.submit(slot, VK_NULL_HANDLE);
    }
    // What is under these pixels? One question per frame; the answers come a few frames later.
    std::vector<render::Pick> picks(World& world, const std::vector<glm::uvec2>& pixels) {
        std::vector<render::Pick> answers;
        const uint64_t first = nextPick_;
        nextPick_ += pixels.size();
        for (std::size_t i = 0; answers.size() < pixels.size(); ++i) {
            CHECK(i < pixels.size() + 10);
            lastPick_.reset();
            frame(world, i < pixels.size() ? std::optional(render::PickRequest{pixels[i], first + i}) : std::nullopt);
            if (!lastPick_ || lastPick_->request.id < first) continue;
            CHECK(lastPick_->request.id == first + answers.size() && lastPick_->request.pixel == pixels[answers.size()]);
            answers.push_back(*lastPick_);
        }
        return answers;
    }
    render::Pick pick(World& world, glm::uvec2 pixel) { return picks(world, {pixel}).front(); }
    RenderSettings settings = app::plainSettings();
    render::ViewOptions options;

    // Renders the current world until it has accumulated exactly `samples`.
    std::vector<uint8_t> image(World& world, uint32_t samples) {
        renderer_.apply(settings);
        renderer_.restartSequence(); // also if nothing has changed
        frame(world);
        for (int i = 0; renderer_.samples() < samples; ++i) {
            CHECK_MSG(i < 1000, "the image never settles");
            frame(world);
        }
        CHECK(renderer_.samples() == samples);
        return shown();
    }
    // The picture of the last frame.
    std::vector<uint8_t> shown() {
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
    uint64_t nextPick_ = 1;
};

inline void checkGolden(World& world, const char* name, app::HeadlessDesc desc) {
    withGpu([&](gpu::Context& context) {
        desc.shaderDir = kShaderDir;
        if (desc.settings == RenderSettings{}) desc.settings = app::plainSettings();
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

inline void checkGolden(app::SceneKind kind, const char* name, const app::HeadlessDesc& desc) {
    World world;
    app::buildScene(world, kind);
    checkGolden(world, name, desc);
}

// Of the bytes of two pictures of the same size.
inline double meanDifference(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    CHECK(a.size() == b.size());
    double sum = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) sum += std::abs(int(a[i]) - int(b[i]));
    return sum / double(a.size());
}

struct Stage { // a camera at (0, 0, 60) looking along -z, a sky, and three materials
    Stage() {
        mustApply(world, CreateEntity{generateUuid(), {Name{"Camera"}, Transform{{0, 0, 60}, {1, 0, 0, 0}}, Camera{}, ActiveCamera{}}});
        mustApply(world, CreateEntity{sky, {Name{"Sky"}, Environment{{0.2f, 0.4f, 0.9f}, {0.9f, 0.9f, 0.9f}, 0.8f}}});
        for (const glm::vec3 colour : {glm::vec3(0.8f, 0.1f, 0.1f), {0.1f, 0.8f, 0.1f}, {0.1f, 0.1f, 0.8f}})
            materials.push_back(vxtest::addMaterial(world, "m", {.albedo = colour}));
    }
    Uuid box(glm::ivec3 size, MaterialNumber material) { // its position is in the middle
        VoxelVolume voxels;
        vxtest::fillBox(voxels, -(size / 2), size - size / 2, material);
        return vxtest::addDefinition(world, voxels, "box");
    }
    Uuid place(Uuid definition, glm::ivec3 position) { return vxtest::addGroup(world, definition, position); }
    void set(MaterialNumber material, const MaterialAsset& value) { mustApply(world, SetMaterial{world.materialId(material), value}); }
    void darken() { mustApply(world, SetComponent{sky, Environment{glm::vec3(0.0f), glm::vec3(0.0f), 0.0f}}); }

    World world;
    Uuid sky = generateUuid();
    std::vector<MaterialNumber> materials;
};

} // namespace vxtest
