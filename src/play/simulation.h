// Phase 5 of a frame (design v3 3.3): what moves by itself. Fixed steps, so that nothing depends on the frame rate.
#pragma once

#include "play/character.h"
#include "play/particles.h"
#include "play/play_world.h"
#include "play/shore.h"
#include "play/solids.h"

#include <utility>
#include <vector>

namespace vx::play {

class Simulation {
public:
    explicit Simulation(const PlayWorld& play, uint64_t seed = 1) : shore_(play), particles_(seed) {}

    // After the scripts, with phase 6. As much time passes as PlayWorld::seconds() says.
    void advance(PlayWorld& play);

    // Who has started to touch what, for the scripts of the next frame.
    std::vector<Touch> takeTouches() { return std::exchange(touches_, {}); }
    const std::vector<ShoreContact>& shore() const { return contacts_; } // of the last frame, likewise
    const std::vector<VisibleParticle>& particles() const { return particles_.visible(); }

private:
    Solids solids_;
    std::vector<Touch> touches_;
    Shore shore_;
    std::vector<ShoreContact> contacts_;
    Particles particles_;
    double waiting_ = 0.0; // seconds that are less than a step
};

// The cameras that follow something, after everything else has moved (design v3 7.3).
void moveCameras(PlayWorld& play, const Solids& solids);

} // namespace vx::play
