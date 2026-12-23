#include "play/simulation.h"

#include <algorithm>

namespace vx::play {

void Simulation::advance(PlayWorld& play) {
    waiting_ += double(play.seconds());
    constexpr double kStep = 1.0 / 60.0, kRounding = 1e-6;
    int steps = 0;
    for (; waiting_ >= kStep - kRounding; ++steps) waiting_ -= kStep;
    const float blend = float(std::clamp(waiting_ / kStep, 0.0, 1.0));

    const entt::registry& registry = play.registry();
    const bool moves = !registry.view<const Character>().empty() || !registry.view<const FollowCamera>().empty();
    if (moves || particles_.needSolids(play)) solids_.collect(play);
    if (moves) {
        moveCharacters(play, solids_, steps, blend, touches_);
        moveCameras(play, solids_);
    }
    moveWaves(play.world(), play.seconds());
    play.updateDerived();
    contacts_ = shore_.update(play);
    particles_.advance(play, solids_, contacts_, steps, blend);
}

} // namespace vx::play
