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
    : window_(window), session_(session), world_(session.world()), renderer_(renderer), display_(display), material_(world_.nextMaterialNumber()), entitiesAtStart_(entityCount(world_)) {
    world_.assets().groups.forEach([&](AssetHandle<GroupDefinition>, const AssetInfo& info, const GroupDefinition& group) {
        if (!group.voxels.chunks.empty()) group_ = info.id;
    });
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
    const auto group = [&]() -> const VoxelVolume& { return *world_.volume(group_); };
    const auto isExtent = [](VkExtent2D e, uint32_t w, uint32_t h) { return e.width == w && e.height == h; };
    const auto swapchainFitsWindow = [&] {
        const VkExtent2D size = window_.pixelSize();
        return isExtent(display_.extent(), size.width, size.height);
    };
    const auto edit = [&](std::vector<Command> commands) { a.edits.push_back({"Test", std::move(commands), 0, true}); };

    // Each step checks the effect of the one before it.
    const std::array<std::function<void()>, 24> steps{
        [&] { window_.resize(900, 700); },
        [&] {
            expect(swapchainFitsWindow(), "swapchain follows a smaller window");
            window_.resize(1400, 800);
        },
        [&] {
            expect(swapchainFitsWindow(), "swapchain follows a larger window");
            settings_.fast.resolution = RenderResolution::R720p;
            a.changeSettings(settings_);
        },
        [&] {
            expect(isExtent(renderer_.extent(), 1280, 720), "render resolution is independent of the window");
            settings_.fast.resolution = RenderResolution::MatchViewport;
            settings_.fast.reflections = true;
            a.changeSettings(settings_);
        },
        [&] {
            expect(!isExtent(renderer_.extent(), 1280, 720), "render resolution can match the viewport");
            settings_.display.vsync = !settings_.display.vsync;
            settings_.fast.reflections = false;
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
            for (int i = 0; i < 20; ++i) runs.push_back(runAt({i, i + 3, i}, material_));
            edit({CreateMaterial{generateUuid(), "Test", material_, {}}});
            a.edits.push_back({"Test", {voxelEdit(world_, group_, runs)}, 0, true});
        },
        [&] {
            expect(cellAt(group(), {5, 8, 5}) == material_ && group().dirtyChunks.empty(), "voxel edits are applied and uploaded");
            expect(renderer_.samples() <= kFramesPerStep, "an edit restarts accumulation");
            memory_ = renderer_.voxelMemory();
            std::vector<VoxelRun> runs; // a slab of 512 x 32 x 512: 256 chunks, more than there is room for
            for (int z = -256; z < 256; ++z)
                for (int y = -40; y < -8; ++y) runs.push_back(runAt({-256, y, z}, y % 2 == 0 ? kDefaultNumber : material_, 512)); // chunks of only one take none
            edit({voxelEdit(world_, {}, runs)});
        },
        [&] {
            expect(renderer_.voxelMemory() > memory_ && renderer_.problem().empty(), "large edits get more memory");
            edit({voxelEdit(world_, {}, std::array{runAt(kWorldLo, 1), runAt(kWorldHi - 1, 1)})});
        },
        [&] {
            expect(renderer_.problem().empty(), "voxels can be anywhere in the world");
            pick_ = render::PickRequest{{renderer_.extent().width / 2, renderer_.extent().height / 2}, 7};
        },
        [&] {
            expect(picked_ && picked_->request.id == 7 && picked_->hit && !picked_->entity.isNull(), "the pixel in the middle shows an entity");
            pick_.reset();
            edit({DestroyEntity{lamp_}});
            edit({DestroyEntity{lamp_}}); // rejected: it is gone by then
        },
        [&] {
            expect(entityCount(world_) == entitiesAtStart_, "an entity can be deleted");
            while (session_.history().canUndo()) session_.history().undo(session_.world());
        },
        [&] {
            expect(world_.looseVoxels().chunks.empty() && cellAt(group(), {5, 8, 5}) != material_, "everything can be undone");
            settings_.fast.resolution = RenderResolution::R720p;
            a.changeSettings(settings_);
        },
        [&] {
            expect(isExtent(renderer_.extent(), 1280, 720), "back to 720p");
            uploads_ = renderer_.chunksUploaded();
            a.play(true);
        },
        [&] {
            expect(a.game != nullptr, "play starts");
            window_.giveInputToGame(true);
            expect(renderer_.chunksUploaded() == uploads_, "play shares the voxels with the edited scene");
            for (const auto [entity, ref] : a.game->world().registry().view<const GroupRef>().each())
                a.game->play().setLocalPose(entity, {{20, 5, 0}, glm::angleAxis(0.5f, glm::vec3(0, 1, 0))});
            edit({SetMaterial{world_.materialId(kDefaultNumber), {.albedo = {1, 0, 0}}}}); // of the running copy
        },
        [&] {
            expect(renderer_.samples() == 1 || a.game->time() > 0.0, "time goes on");
            expect(window_.gameHasInput(), "the game gets the keyboard and the mouse");
            expect(a.game->world().material(kDefaultNumber)->albedo == glm::vec3(1, 0, 0), "materials can be changed while the game runs");
            a.play(false);
        },
        [&] {
            expect(!window_.gameHasInput(), "stop gives them back");
            expect(!a.game && world_.material(kDefaultNumber)->albedo != glm::vec3(1, 0, 0) && !session_.hasUnsavedChanges(), "stop brings the scene back");
            expect(renderer_.problem().empty() && renderer_.chunksUploaded() == uploads_, "nothing has to be uploaded for that");
        },
        [&] {
            settings_.capture = {.width = 160, .height = 120, .samples = 0, .bounces = 1};
            a.changeSettings(settings_);
        },
        [&] { a.capture(true); },
        [&] {
            expect(renderer_.captureProgress().has_value(), "a capture starts");
            expect(isExtent(renderer_.extent(), 1280, 720), "a capture leaves the viewport as it is");
            a.capture(false);
        },
        [&] {
            expect(!renderer_.captureProgress() && renderer_.samples() > 0, "the viewport comes back after a capture");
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
