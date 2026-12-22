#include "app/gui_test.h"

#include "core/log.h"
#include "core/voxel_ops.h"

#include <array>

namespace vx::app {
namespace {

constexpr uint32_t kFramesPerStep = 6; // enough for a change to pass through both frames in flight

std::size_t entityCount(const World& world) {
    return world.registry().view<const PersistentId>().size();
}

} // namespace

GuiTest::GuiTest(present::Window& window, const World& world, const render::Renderer& renderer, const present::Display& display)
    : window_(window), world_(world), renderer_(renderer), display_(display), entitiesAtStart_(entityCount(world)) {
    world.assets().forEach([&](AssetHandle<VoxelModel>, const AssetInfo& info, const VoxelModel&) { model_ = info.id; });
}

void GuiTest::expect(bool condition, const char* what) {
    log::info("gui-test: {} {}", condition ? "ok    " : "FAILED", what);
    if (!condition) failures_.push_back(what);
}

bool GuiTest::step(const Actions& a) {
    if (++frame_ % kFramesPerStep != 0) return true;
    const auto model = [&]() -> const VoxelModel& { return *world_.assets().get(world_.assets().find(model_)); };
    const auto isExtent = [](VkExtent2D e, uint32_t w, uint32_t h) { return e.width == w && e.height == h; };
    const auto swapchainFitsWindow = [&] {
        const VkExtent2D size = window_.pixelSize();
        return isExtent(display_.extent(), size.width, size.height);
    };

    GraphicsSettings& settings = settings_;

    // Each step checks the effect of the one before it.
    const std::array<std::function<void()>, 13> steps{
        [&] { window_.resize(900, 700); },
        [&] {
            expect(swapchainFitsWindow(), "swapchain follows a smaller window");
            window_.resize(1400, 800);
        },
        [&] {
            expect(swapchainFitsWindow(), "swapchain follows a larger window");
            settings.render.resolution = RenderResolution::R720p;
            a.changeSettings(settings);
        },
        [&] {
            expect(isExtent(renderer_.extent(), 1280, 720), "render resolution is independent of the window");
            settings.render.resolution = RenderResolution::MatchViewport;
            settings.render.reflections = true;
            a.changeSettings(settings);
        },
        [&] {
            expect(!isExtent(renderer_.extent(), 1280, 720), "render resolution can match the viewport");
            settings.display.vsync = !settings.display.vsync;
            settings.render.reflections = false;
            a.changeSettings(settings);
        },
        [&] {
            expect(renderer_.samples() > 1, "the image accumulates while nothing changes");
            lamp_ = generateUuid();
            a.commands.push_back(CreateEntity{lamp_, {Name{"Lamp"}, Transform{{0, 20, 0}, {1, 0, 0, 0}, 1.0f}, PointLight{{1, 1, 1}, 5.0f, 100.0f}}});
        },
        [&] {
            expect(world_.find(lamp_) != entt::null, "an entity can be added");
            std::vector<VoxelEdit> edits;
            for (uint16_t i = 0; i < 20; ++i) edits.push_back({i, uint16_t(i + 3), i, 11});
            a.commands.push_back(SetVoxels{model_, edits});
        },
        [&] {
            expect(cellAt(model(), 5, 8, 5) == 11 && model().dirtyChunks.empty(), "voxel edits are applied and uploaded");
            expect(renderer_.samples() <= kFramesPerStep, "an edit restarts accumulation");
            a.commands.push_back(ResizeModel{model_, {30, 30, 30}, {}});
        },
        [&] {
            expect(model().dims == glm::uvec3(30), "a model can be shrunk");
            a.commands.push_back(ResizeModel{model_, {70, 40, 56}, {}}); // more than the allocated 64
        },
        [&] {
            expect(model().capacity.x == 128 && renderer_.problem().empty(), "a model can grow beyond its capacity");
            a.commands.push_back(DestroyEntity{lamp_});
            a.commands.push_back(SetComponent{lamp_, Transform{}}); // rejected: it is gone by then
        },
        [&] {
            expect(entityCount(world_) == entitiesAtStart_, "an entity can be deleted");
            settings.render.resolution = RenderResolution::R720p;
            a.changeSettings(settings);
        },
        [&] {
            expect(isExtent(renderer_.extent(), 1280, 720), "back to 720p");
            window_.resize(320, 240);
        },
        [&] { expect(swapchainFitsWindow(), "the smallest window works"); },
    };
    steps[nextStep_++]();
    return nextStep_ < steps.size();
}

} // namespace vx::app
