// One press of Play until Stop (design v3 3): the copy of the scene, its scripts and everything that moves by itself.
// Knows nothing of windows and the GPU, so the window, --headless --play and the tests run the same thing.
#pragma once

#include "core/play_info.h"
#include "core/settings.h"
#include "core/undo.h"
#include "core/input.h"
#include "play/play_world.h"
#include "play/simulation.h"
#include "script/host.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>

namespace vx::app {

class Game {
public:
    struct Desc {
        std::map<std::string, std::string> scripts; // text by path, see ScriptLibrary::texts()
        RenderSettings graphics;                    // the user's; scripts change a copy
        script::ScriptLimits limits;
        uint64_t seed = 1;
    };
    Game(const World& edited, Desc desc); // updateDerived() must have been called on it

    static constexpr float kStep = 1.0f / 60.0f;     // of the simulation, and of one frame at a time
    static constexpr float kLongestFrame = 0.1f;     // after a slow one the game slows down instead of catching up

    // Phases 4 to 6 of one frame. `input` is what the user has done in it, if the game has the keyboard and the mouse.
    void advance(float seconds, const InputState& input = {});
    void stop(); // the end: scripts may still say something

    World& world() { return play_.world(); }
    const World& world() const { return play_.world(); }
    play::PlayWorld& play() { return play_; }
    const std::vector<VisibleParticle>& particles() const { return simulation_.particles(); }
    const RenderSettings& graphics() { return host_.graphics(); }
    void setGraphics(const RenderSettings& settings) { host_.graphics() = settings; } // from the settings tab
    const std::deque<ConsoleLine>& console() const { return host_.console(); }
    uint64_t linesWritten() const { return host_.linesWritten(); }
    double time() const { return host_.time(); }

    // Phase 3: a change made in the inspector or the materials panel (design v3 3.4). It is not undoable and is lost
    // at the end. Returns why it is not possible, or an empty string.
    std::string change(const Edit& edit);
    void showProperties(Uuid object) { host_.showProperties(object); } // brings its Scripts component up to date

    void moveCamera(const Transform& pose); // the one that the scene is seen through
    // While time stands still, the user can look around with a camera of their own. The game never sees it.
    void moveFreeCamera(const Transform& pose);
    bool hasFreeCamera() const { return free_.has_value(); }
    void dropFreeCamera(); // back to that of the game

private:
    struct FreeCamera {
        Uuid camera;
        Transform own, free; // of the game, and the one that is seen
    };
    Entity camera(); // entt::null if there is none

    std::map<std::string, std::string> scripts_;
    play::PlayWorld play_;
    script::ScriptHost host_;
    play::Simulation simulation_;
    std::optional<FreeCamera> free_;
};

} // namespace vx::app
