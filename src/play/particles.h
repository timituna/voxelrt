// Small coloured cubes: smoke, sparks, spray (design v3 9). They move in the fixed steps of the simulation.
#pragma once

#include "core/particle.h"
#include "play/play_world.h"
#include "play/shore.h"
#include "play/solids.h"

#include <cstdint>
#include <span>
#include <vector>

namespace vx::play {

struct EmitterState { // a component of what has a ParticleEmitter
    uint32_t wanted = 0; // by scripts, with the next step

    bool isRunning = false; // the last step found it emitting
    double due = 0.0;       // parts of a particle that are left over
    bool isPlaced = false;
    glm::vec3 before{0.0f}; // where it was in the last step
};

class Particles {
public:
    explicit Particles(uint64_t seed) : random_(seed) {}

    // Whether some of them can touch something, so that advance() needs the solids.
    bool needSolids(const PlayWorld& play) const;
    // After PlayWorld::updateDerived(). `blend` as in moveCharacters().
    void advance(PlayWorld& play, const Solids& solids, std::span<const ShoreContact> contacts, int steps, float blend);

    const std::vector<VisibleParticle>& visible() const { return visible_; }
    std::size_t count() const { return all_.size(); }

private:
    struct Particle {
        glm::vec3 now, before, velocity; // after the last step and the one before
        float age, lifetime, size, fall; // fall: voxels per second, per second
        glm::vec3 startColor, endColor;
        ParticleContact contact;
        bool isOutside;     // it has been outside of all voxels: what starts inside of something can come out
        bool isResting;     // on what is at `support`
        glm::vec3 support;
    };
    class Obstacles;

    void emit(PlayWorld& play, std::span<const ShoreContact> contacts, float part, float share);
    void add(const PlayWorld& play, const ParticleEmitter& emitter, const glm::mat3& turn, glm::vec3 place, float born, float rise);
    void move(Particle& particle, Obstacles& obstacles) const;
    float random(); // from 0 to 1, without 1
    glm::vec3 randomInBox(); // from -0.5 to 0.5 on each axis

    std::vector<Particle> all_; // the oldest ones first, more or less
    std::vector<ShoreContact> waiting_; // since the last step
    std::vector<VisibleParticle> visible_;
    uint64_t random_;
};

} // namespace vx::play
