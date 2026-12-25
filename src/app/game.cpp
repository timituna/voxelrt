#include "app/game.h"

#include "app/script_library.h"
#include "core/systems.h"

#include <algorithm>
#include <utility>

namespace vx::app {

Game::Game(const World& edited, Desc desc)
    : scripts_(std::move(desc.scripts)), play_(edited),
      host_(play_, {.languages = scriptLanguages(),
                    .source = [this](const std::string& path) {
                        const auto text = scripts_.find(path);
                        return text == scripts_.end() ? std::nullopt : std::optional(text->second);
                    },
                    .limits = desc.limits,
                    .seed = desc.seed}),
      simulation_(play_, desc.seed) {
    host_.graphics() = desc.graphics;
}

void Game::advance(float seconds, const InputState& input) {
    seconds = std::clamp(seconds, 0.0f, kLongestFrame);
    const std::optional<FreeCamera> kept = free_;
    dropFreeCamera(); // for the scripts, the camera is where the game has put it
    play_.setInput(input, seconds);
    host_.step(seconds);
    simulation_.advance(play_);
    host_.report(simulation_.takeTouches());
    host_.report(simulation_.shore());
    if (kept) {
        moveFreeCamera(kept->free);
        play_.updateDerived();
    }
}

void Game::stop() {
    dropFreeCamera();
    host_.stop();
}

std::string Game::change(const Edit& edit) {
    for (const Command& command : edit.commands) {
        const auto* set = std::get_if<SetComponent>(&command);
        const auto* removed = std::get_if<RemoveComponent>(&command);
        // Everything else belongs to the editor: objects come and go only through scripts.
        const bool isPossible = std::holds_alternative<SetMaterial>(command) || (removed && removed->type == componentIndex<Disabled>()) ||
                                (set && (set->value.index() == componentIndex<Disabled>() || hasComponent(world().registry(), play_.find(set->id), set->value.index())));
        if (!isPossible) return "this cannot be changed while the game runs";
        if (const ApplyResult result = world().apply(command); !result.ok) return result.error;
        if (set && set->value.index() == componentIndex<Scripts>()) host_.takeProperties(set->id);
        if (set && free_ && set->id == free_->camera && set->value.index() == componentIndex<Transform>()) free_.reset(); // now that is where it is
    }
    return {};
}

// ---- the free camera -----------------------------------------------------------------------------------------

Entity Game::camera() {
    const auto cameras = play_.registry().view<const Transform, const Camera, const ActiveCamera>(entt::exclude<Disabled>);
    return cameras.begin() == cameras.end() ? Entity{entt::null} : *cameras.begin(); // at most one
}

void Game::moveCamera(const Transform& pose) {
    if (const Entity entity = camera(); entity != entt::null) play_.setLocalPose(entity, pose);
}

void Game::moveFreeCamera(const Transform& pose) {
    const Entity entity = camera();
    if (entity == entt::null) return;
    if (!free_) free_ = FreeCamera{play_.idOf(entity), play_.registry().get<Transform>(entity), pose};
    free_->free = pose;
    play_.setLocalPose(entity, pose);
}

void Game::dropFreeCamera() {
    if (!free_) return;
    if (const Entity camera = play_.find(free_->camera); camera != entt::null) play_.setLocalPose(camera, free_->own);
    free_.reset();
}

} // namespace vx::app
