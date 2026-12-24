#include "play/particles.h"

#include "core/water.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

#include <glm/gtc/constants.hpp>

namespace vx::play {
namespace {
constexpr float kStep = 1.0f / 60.0f;
} // namespace

// Which voxels are at a point. There may be thousands of groups and of particles, so space is divided once per frame.
class Particles::Obstacles {
public:
    Obstacles(const PlayWorld& play, const Solids& solids, const Box& area) : world_(play.world()), area_(area) {
        const glm::vec3 size = glm::max(area.hi - area.lo, glm::vec3(1e-3f));
        parts_ = glm::clamp(glm::ivec3(glm::ceil(size / kSmallest)), glm::ivec3(1), glm::ivec3(kMost));
        perVoxel_ = glm::vec3(parts_) / size;
        lists_.resize(std::size_t(parts_.x * parts_.y * parts_.z));
        for (const Solid* const solid : solids.near(play, area, entt::null)) {
            if (!solid->isSolid) continue;
            if (solid->entity == entt::null) {
                loose_ = solid->volume;
                continue;
            }
            const glm::ivec3 first = partOf(solid->box.lo), last = partOf(solid->box.hi);
            for (int z = first.z; z <= last.z; ++z)
                for (int y = first.y; y <= last.y; ++y)
                    for (int x = first.x; x <= last.x; ++x) lists_[index({x, y, z})].push_back(solid);
        }
    }

    bool hasVoxel(glm::vec3 point) {
        if (glm::any(glm::lessThan(point, area_.lo)) || glm::any(glm::greaterThan(point, area_.hi))) return false;
        if (loose_ && hasLoose(glm::ivec3(glm::floor(point)))) return true;
        for (const Solid* const solid : lists_[index(partOf(point))])
            if (glm::all(glm::greaterThanEqual(point, solid->box.lo)) && glm::all(glm::lessThanEqual(point, solid->box.hi)) &&
                cellAt(*solid->volume, glm::ivec3(glm::floor(glm::vec3(solid->localFromWorld * glm::vec4(point, 1.0f))))) != kAir)
                return true;
        return false;
    }
    bool isInWater(glm::vec3 point) const { return vx::isInWater(world_, point); }

private:
    static constexpr float kSmallest = 8.0f;
    static constexpr int kMost = 16;

    glm::ivec3 partOf(glm::vec3 point) const { return glm::clamp(glm::ivec3((point - area_.lo) * perVoxel_), glm::ivec3(0), parts_ - 1); }
    std::size_t index(glm::ivec3 part) const { return std::size_t(part.x + parts_.x * (part.y + parts_.y * part.z)); }
    bool hasLoose(glm::ivec3 cell) {
        if (const ChunkCoord coord = chunkOf(cell); !known_ || !(*known_ == coord)) { // the next particle is mostly near this one
            known_ = coord;
            chunk_ = chunkAt(*loose_, coord);
        }
        return chunk_ && chunk_->at(indexInChunk(cell)) != kAir;
    }

    const World& world_;
    Box area_;
    glm::ivec3 parts_{1};
    glm::vec3 perVoxel_{1.0f};
    std::vector<std::vector<const Solid*>> lists_;
    const VoxelVolume* loose_ = nullptr;
    std::optional<ChunkCoord> known_;
    const Chunk* chunk_ = nullptr;
};

float Particles::random() { // SplitMix64: the same numbers on every machine
    uint64_t z = random_ += 0x9E3779B97F4A7C15u;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9u;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBu;
    return float((z ^ (z >> 31)) >> 40) * 0x1p-24f;
}

// One after another: as arguments of one call, each compiler would take them in an order of its own.
glm::vec3 Particles::randomInBox() {
    glm::vec3 place;
    for (int axis = 0; axis < 3; ++axis) place[axis] = random() - 0.5f;
    return place;
}

bool Particles::needSolids(const PlayWorld& play) const {
    const auto touches = [](ParticleContact contact) { return contact != ParticleContact::PassThrough; };
    for (const auto [entity, emitter] : play.registry().view<const ParticleEmitter>().each())
        if (touches(emitter.contact)) return true;
    return std::any_of(all_.begin(), all_.end(), [&](const Particle& p) { return touches(p.contact); });
}

// ---- new ones ---------------------------------------------------------------------------------------------

// `born`: how long ago, in seconds. `rise`: what the water adds to its speed.
void Particles::add(const PlayWorld& play, const ParticleEmitter& emitter, const glm::mat3& turn, glm::vec3 place, float born, float rise) {
    if (all_.size() >= kMostParticles) return;
    glm::vec3 direction = turn * emitter.direction;
    const float length = glm::length(direction);
    direction = length > 1e-6f ? direction / length : glm::vec3(0.0f, 1.0f, 0.0f);
    // Any direction in the cone is as likely as any other.
    const float cosine = 1.0f - random() * (1.0f - std::cos(emitter.spread)), sine = std::sqrt(std::max(0.0f, 1.0f - cosine * cosine));
    const float around = random() * glm::two_pi<float>();
    const glm::vec3 side = glm::normalize(glm::cross(direction, std::abs(direction.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0)));
    direction = direction * cosine + (side * std::cos(around) + glm::cross(direction, side) * std::sin(around)) * sine;

    Particle particle{};
    particle.velocity = direction * emitter.speed + glm::vec3(0.0f, rise, 0.0f);
    particle.now = particle.before = place;
    particle.lifetime = emitter.lifetime;
    particle.size = emitter.size;
    particle.fall = emitter.gravity * play.world().gravity() / play.world().voxelSize();
    particle.startColor = emitter.startColor;
    particle.endColor = emitter.endColor;
    particle.contact = emitter.contact;
    // Its first step is a short one. As if it had come from before, so that it is at its place when it is born.
    particle.age = born - kStep;
    particle.before = place - particle.velocity * (kStep - born);
    particle.now = particle.before;
    all_.push_back(particle);
}

// `part`: how far this step is on the way from where the emitters were in the last frame to where they are now.
void Particles::emit(PlayWorld& play, std::span<const ShoreContact> contacts, float part, float share) {
    entt::registry& registry = play.registry();
    std::vector<Entity> emitters;
    for (const Entity entity : registry.view<const ParticleEmitter, const WorldTransform>()) emitters.push_back(entity);
    for (const Entity entity : emitters) {
        const ParticleEmitter& emitter = registry.get<ParticleEmitter>(entity);
        if (!registry.all_of<EmitterState>(entity)) registry.emplace<EmitterState>(entity);
        EmitterState& state = registry.get<EmitterState>(entity);
        const bool isHidden = registry.all_of<Hidden>(entity), isOn = emitter.emitting && !isHidden;
        uint32_t count = isHidden ? 0 : std::exchange(state.wanted, 0u);
        if (isOn && !state.isRunning) count += emitter.burst;
        state.isRunning = isOn;
        const glm::mat4& pose = registry.get<WorldTransform>(entity).worldFromLocal;
        const glm::mat3 turn(pose);
        const glm::vec3 end(pose[3]);
        if (!std::exchange(state.isPlaced, true)) state.before = end;

        if (emitter.source == ParticleSource::Shore) {
            const Entity own = registry.all_of<Water>(entity) ? entity : Entity{entt::null};
            const Entity water = emitter.water.isNull() ? own : play.findFrom(entity, emitter.water);
            if (!isOn || (water == entt::null && !emitter.water.isNull())) continue;
            for (const ShoreContact& contact : contacts) {
                if (water != entt::null && contact.water != water) continue;
                state.due += double(emitter.rate);
                for (; state.due >= 1.0; state.due -= 1.0) {
                    const glm::vec3 inVoxel = randomInBox() * glm::vec3(1.0f, 0.0f, 1.0f);
                    add(play, emitter, turn, contact.position + inVoxel, random() * kStep, contact.strength);
                }
            }
            continue;
        }

        state.due = isOn ? state.due + double(emitter.rate) * double(kStep) : 0.0;
        const auto place = [&](float time) { // from 0 to 1 in this step
            const glm::vec3 inside = emitter.source == ParticleSource::Box ? glm::abs(emitter.boxSize) * randomInBox() : glm::vec3(0.0f);
            return glm::mix(state.before, end, part + share * time) + turn * inside;
        };
        for (; count > 0 && all_.size() < kMostParticles; --count) add(play, emitter, turn, place(1.0f), 0.0f, 0.0f);
        for (; state.due >= 1.0; state.due -= 1.0) {
            const float time = random();
            add(play, emitter, turn, place(time), (1.0f - time) * kStep, 0.0f);
        }
    }
}

// ---- the others --------------------------------------------------------------------------------------------

void Particles::move(Particle& p, Obstacles& obstacles) const {
    const float born = std::max(0.0f, -p.age / kStep); // where on its way: before that it touches nothing
    p.age += kStep;
    p.before = p.now;
    const bool touches = p.contact != ParticleContact::PassThrough;
    if (p.isResting) {
        if (obstacles.hasVoxel(p.support)) return;
        p.isResting = false; // what it was lying on is gone
    }
    const glm::vec3 way = p.velocity * kStep - glm::vec3(0.0f, 0.5f * p.fall * kStep * kStep, 0.0f);
    p.velocity.y -= p.fall * kStep;
    const glm::vec3 from = p.now;
    p.now += way;
    const float length = glm::length(way);
    if (!touches || length == 0.0f) return;

    const glm::vec3 front = way / length * (p.size * 0.5f); // of the cube
    const int parts = std::clamp(int(std::ceil(length / 0.9f)), 1, 200);
    float free = born;
    for (int i = 1; i <= parts; ++i) {
        float reached = glm::mix(born, 1.0f, float(i) / float(parts));
        if (!obstacles.hasVoxel(from + way * reached + front)) {
            p.isOutside = true;
            free = reached;
            continue;
        }
        if (!p.isOutside) continue;
        if (p.contact == ParticleContact::Disappear) {
            p.age = p.lifetime + 1.0f;
            return;
        }
        for (int k = 0; k < 5; ++k) { // closer to the surface
            const float middle = (free + reached) * 0.5f;
            (obstacles.hasVoxel(from + way * middle + front) ? reached : free) = middle;
        }
        p.now = from + way * free;
        p.support = from + way * reached + front;
        p.velocity = glm::vec3(0.0f);
        p.isResting = true;
        return;
    }
    if (p.contact == ParticleContact::Disappear && way.y < 0.0f && obstacles.isInWater(p.now) && !obstacles.isInWater(from)) p.age = p.lifetime + 1.0f;
}

void Particles::advance(PlayWorld& play, const Solids& solids, std::span<const ShoreContact> contacts, int steps, float blend) {
    waiting_.insert(waiting_.end(), contacts.begin(), contacts.end());
    if (steps > 0) {
        for (int step = 0; step < steps; ++step) {
            emit(play, waiting_, float(step) / float(steps), 1.0f / float(steps));
            waiting_.clear();
            Box area{glm::vec3(1e9f), glm::vec3(-1e9f)};
            for (const Particle& p : all_) {
                if (p.contact == ParticleContact::PassThrough) continue;
                const glm::vec3 reach = glm::abs(p.velocity) * kStep + std::abs(p.fall) * kStep * kStep + p.size + 1.0f;
                area = {glm::min(area.lo, p.now - reach), glm::max(area.hi, p.now + reach)};
            }
            Obstacles obstacles(play, solids, area);
            for (Particle& p : all_) move(p, obstacles);
            std::erase_if(all_, [](const Particle& p) { return p.age >= p.lifetime; });
        }
        for (const auto [entity, state, pose] : play.registry().view<EmitterState, const WorldTransform>().each()) state.before = glm::vec3(pose.worldFromLocal[3]);
    }

    visible_.clear();
    for (const Particle& p : all_) {
        const float age = p.age - (1.0f - blend) * kStep;
        if (age < 0.0f) continue; // it will be born between the last two steps
        visible_.push_back({glm::mix(p.before, p.now, blend), p.size, glm::mix(p.startColor, p.endColor, std::clamp(age / p.lifetime, 0.0f, 1.0f))});
    }
}

} // namespace vx::play
