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

GuiTest::GuiTest(present::Window& window, Session& session, const render::Renderer& renderer, const present::Display& display)
    : window_(window), session_(session), world_(session.world()), renderer_(renderer), display_(display), entitiesAtStart_(entityCount(world_)) {
    world_.assets().models.forEach([&](AssetHandle<VoxelModel>, const AssetInfo& info, const VoxelModel&) { model_ = info.id; });
}

void GuiTest::expect(bool condition, const char* what) {
    log::info("gui-test: {} {}", condition ? "ok    " : "FAILED", what);
    if (!condition) failures_.push_back(what);
}

void GuiTest::whileHidden() {
    if (waitsWhileHidden_++ == 0) samplesWhenHidden_ = renderer_.samples();
    if (waitsWhileHidden_ < 4) return;
    expect(renderer_.samples() == samplesWhenHidden_, "nothing is rendered while the window is hidden");
    window_.setVisible(true);
}

bool GuiTest::step(const Actions& a) {
    if (++frame_ % kFramesPerStep != 0) return true;
    const auto model = [&]() -> const VoxelModel& { return *world_.assets().models.get(model_); };
    const auto isExtent = [](VkExtent2D e, uint32_t w, uint32_t h) { return e.width == w && e.height == h; };
    const auto swapchainFitsWindow = [&] {
        const VkExtent2D size = window_.pixelSize();
        return isExtent(display_.extent(), size.width, size.height);
    };
    const auto edit = [&](std::vector<Command> commands) { a.edits.push_back({"Test", std::move(commands), 0, true}); };

    // Each step checks the effect of the one before it.
    const std::array<std::function<void()>, 17> steps{
        [&] { window_.resize(900, 700); },
        [&] {
            expect(swapchainFitsWindow(), "swapchain follows a smaller window");
            window_.resize(1400, 800);
        },
        [&] {
            expect(swapchainFitsWindow(), "swapchain follows a larger window");
            settings_.render.resolution = RenderResolution::R720p;
            a.changeSettings(settings_);
        },
        [&] {
            expect(isExtent(renderer_.extent(), 1280, 720), "render resolution is independent of the window");
            settings_.render.resolution = RenderResolution::MatchViewport;
            settings_.render.reflections = true;
            a.changeSettings(settings_);
        },
        [&] {
            expect(!isExtent(renderer_.extent(), 1280, 720), "render resolution can match the viewport");
            settings_.display.vsync = !settings_.display.vsync;
            settings_.render.reflections = false;
            a.changeSettings(settings_);
        },
        [&] {
            expect(renderer_.samples() > 1, "the image accumulates while nothing changes");
            lamp_ = generateUuid();
            edit({CreateEntity{lamp_, {Name{"Lamp"}, Transform{{0, 30, 0}, {1, 0, 0, 0}}, PointLight{{1, 1, 1}, 5.0f, 160.0f}}}});
        },
        [&] {
            expect(world_.find(lamp_) != entt::null, "an entity can be added");
            std::vector<VoxelRun> runs;
            for (uint16_t i = 0; i < 20; ++i) runs.push_back({i, uint16_t(i + 3), i, 11});
            edit({SetVoxels{model_, runs}});
        },
        [&] {
            expect(cellAt(model(), 5, 8, 5) == 11 && model().dirtyChunks.empty(), "voxel edits are applied and uploaded");
            expect(renderer_.samples() <= kFramesPerStep, "an edit restarts accumulation");
            edit({ResizeModel{.model = model_, .dims = {30, 30, 30}}});
        },
        [&] {
            expect(model().dims == glm::uvec3(30), "a model can be shrunk");
            edit({ResizeModel{.model = model_, .dims = {70, 40, 56}, .offset = {4, 0, 0}}});
        },
        [&] {
            expect(model().capacity.x == 96 && renderer_.problem().empty(), "a model can grow");
            pick_ = render::PickRequest{{renderer_.extent().width / 2, renderer_.extent().height / 2}, 7};
        },
        [&] {
            expect(picked_ && picked_->request.id == 7 && !picked_->entity.isNull(), "the pixel in the middle shows an entity");
            pick_.reset();
            edit({DestroyEntity{lamp_}});
            edit({DestroyEntity{lamp_}}); // rejected: it is gone by then
        },
        [&] {
            expect(entityCount(world_) == entitiesAtStart_, "an entity can be deleted");
            while (session_.history().canUndo()) session_.history().undo(session_.world());
        },
        [&] {
            expect(model().dims == glm::uvec3(48, 40, 56) && cellAt(model(), 24, 2, 45) != 0, "everything can be undone");
            settings_.render.resolution = RenderResolution::R720p;
            a.changeSettings(settings_);
        },
        [&] {
            expect(isExtent(renderer_.extent(), 1280, 720), "back to 720p");
            window_.setVisible(false);
        },
        [&] { window_.setVisible(true); }, // in case it was never reported as hidden
        [&] {
            expect(waitsWhileHidden_ >= 4, "a hidden window is noticed");
            window_.resize(320, 240);
        },
        [&] { expect(swapchainFitsWindow(), "the smallest window works"); },
    };
    steps[nextStep_++]();
    return nextStep_ < steps.size();
}

} // namespace vx::app
