#include "play/character.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

namespace vx::play {
namespace {

constexpr float kFastest = 2000.0f; // voxels per second
constexpr float kNothing = 1e-4f;   // voxels

glm::vec3 sideways(glm::vec3 v) { return {v.x, 0.0f, v.z}; }
glm::vec3 between(glm::vec3 before, glm::vec3 now, float blend) { return before + (now - before) * blend; } // exact if nothing moves
glm::quat aroundVertical(float radians) { return glm::angleAxis(radians, glm::vec3(0, 1, 0)); }
// How far something was turned around the vertical, in radians.
float turnBetween(const glm::mat4& before, const glm::mat4& now) {
    const glm::mat3 turn = glm::mat3(now) * glm::transpose(glm::mat3(before));
    return std::atan2(turn[2][0] - turn[0][2], turn[0][0] + turn[2][2]);
}

class Walker {
public:
    Walker(PlayWorld& play, const Solids& solids, Entity entity)
        : play_(play), solids_(solids), entity_(entity), settings_(play.registry().get<Character>(entity)), state_(play.registry().get<CharacterState>(entity)),
          gravity_(play.world().gravity() / play.world().voxelSize()), seconds_(play.seconds()) {}

    void move(int steps, float blend, std::vector<Touch>& touches) {
        findPlace();
        look();
        ride();
        giveWay();
        for (int i = 0; i < steps; ++i) {
            late_ = (blend + float(steps - 1 - i)) * kStepSeconds;
            step();
        }
        late_ = 0.0f;
        if (steps > 0) state_.speed = (state_.now - state_.before) / kStepSeconds + state_.platformSpeed;
        touch(touches);
        show(blend);
    }

private:
    // ---- where it is -------------------------------------------------------------------------------------
    void findPlace() {
        CharacterState& s = state_;
        const Transform& local = play_.registry().get<Transform>(entity_);
        const bool isTurned = local.rotation != s.written.rotation;
        const float rounding = 0.002f + glm::length(local.position) * 2e-6f; // of a script that has only turned it
        if (!s.isPlaced || glm::distance(local.position, s.written.position) > rounding) { // a script has put it somewhere else
            if (!s.isPlaced) s.foot = footOf(play_, entity_);
            const glm::mat4 pose = play_.pose(entity_);
            s.now = s.before = glm::vec3(pose * glm::vec4(s.foot, 1.0f));
            s.rotation = glm::normalize(glm::quat_cast(glm::mat3(pose)));
            s.drift = glm::vec3(0.0f);
            s.rise = s.climbed = s.climbedBefore = 0.0f;
            s.isOnGround = false;
            s.platform = entt::null;
            s.platformSpeed = glm::vec3(0.0f);
            s.passing.clear();
            s.isPlaced = true;
        } else if (isTurned) { // only turned: around its middle, not around the origin of its voxels
            s.rotation = glm::normalize(glm::quat_cast(glm::mat3(play_.pose(entity_))));
        }
    }

    void look() { // collects what is around it. How far it can get in this frame decides how much that is
        const float fastest = glm::length(state_.walk) + glm::length(state_.drift) + glm::length(state_.push) + std::abs(state_.rise) +
                              std::sqrt(2.0f * gravity_ * settings_.jumpHeight) + gravity_ * seconds_ + glm::length(state_.platformSpeed);
        float carried = 0.0f;
        if (const Solid* const platform = state_.platform == entt::null ? nullptr : solids_.find(state_.platform))
            carried = glm::length(glm::vec3(platform->worldFromLocal * glm::vec4(state_.nowOnPlatform, 1.0f)) - state_.now);
        const float reach = std::min(fastest * (seconds_ + kStepSeconds) + carried + settings_.stepHeight + 4.0f, 1000.0f);
        const Box place = boxOf(settings_, state_.now).grownBy(reach);
        near_ = solids_.near(play_, place, entity_);
        for (const Solid* const solid : near_)
            if (solid->isSolid) blocking_.push_back(solid);
        std::erase_if(state_.passing, [&](Entity one) {
            const Solid* const solid = solids_.find(one);
            return !solid || !solid->isSolid || !overlaps(*solid, box());
        });
        std::erase_if(blocking_, [&](const Solid* solid) { return isAmong(state_.passing, solid->entity); });
    }
    static bool isAmong(const std::vector<Entity>& entities, Entity entity) {
        return entity != entt::null && std::find(entities.begin(), entities.end(), entity) != entities.end();
    }

    Box box() const { return boxOf(settings_, state_.now); }

    // ---- moving --------------------------------------------------------------------------------------------
    struct Way {
        float length = 0.0f;
        const Solid* hit = nullptr; // what is there; nullptr: nothing
    };
    // Along one axis of the world, until something is in the way. Does not move it yet.
    Way free(const Box& from, int axis, float distance, const std::vector<const Solid*>& solids) const {
        Way way;
        if (!std::isfinite(distance)) return way; // it would never get there
        while (way.length != distance) {
            const float rest = distance - way.length, part = std::clamp(rest, -kLongestMove, kLongestMove);
            glm::vec3 offset(0.0f);
            offset[axis] = way.length;
            const Box here = from.movedBy(offset);
            float shortest = part;
            for (const Solid* const solid : solids) {
                const float length = freeWay(*solid, here, axis, part);
                if (std::abs(length) >= std::abs(shortest)) continue;
                shortest = length;
                way.hit = solid;
            }
            way.length = !way.hit && part == rest ? distance : way.length + shortest;
            if (way.hit) break;
        }
        return way;
    }
    Way go(int axis, float distance) {
        const Way way = free(box(), axis, distance, blocking_);
        state_.now[axis] += way.length;
        return way;
    }

    // Something that it stands on has moved or turned, and takes it along. Walls still stop it.
    void ride() {
        CharacterState& s = state_;
        s.turned = 0.0f;
        if (s.platform == entt::null) return;
        const Solid* const platform = solids_.find(s.platform);
        if (!platform || !platform->isSolid || isAmong(s.passing, s.platform)) return leaveGround();
        if (platform->worldFromLocal == s.platformPose) { // so that nothing is lost by rounding
            s.platformSpeed = glm::vec3(0.0f);
            return;
        }
        const glm::vec3 wanted(platform->worldFromLocal * glm::vec4(s.nowOnPlatform, 1.0f)), way = wanted - s.now;
        if (seconds_ > 0.0f) s.platformSpeed = way / seconds_;
        constexpr float kFar = 32.0f; // in one frame: it was put somewhere else, and the way there does not matter
        if (glm::length(way) > kFar) s.now = wanted;
        else if (way != glm::vec3(0.0f)) {
            std::vector<const Solid*> others = blocking_; // without everything that moves in the same way, such as the cabin of a boat
            std::erase_if(others, [&](const Solid* solid) { return solid == platform || glm::distance(movementAt(*solid, s.now), way) < 0.01f; });
            for (const int axis : {1, 0, 2}) {
                const float length = free(box(), axis, way[axis], others).length;
                s.now[axis] = length == way[axis] ? wanted[axis] : s.now[axis] + length; // no rounding on the way
            }
        }
        s.before = glm::vec3(platform->worldFromLocal * glm::vec4(s.beforeOnPlatform, 1.0f)) + (s.now - wanted);
        s.turned = turnBetween(s.platformPose, platform->worldFromLocal);
        s.rotation = glm::normalize(aroundVertical(s.turned) * s.rotation);
    }

    // Something has moved into it. It is pushed out, in the direction in which that moves if possible.
    void giveWay() {
        for (std::size_t i = 0; i < blocking_.size();) {
            const Solid& solid = *blocking_[i];
            if (!overlaps(solid, box()) || pushOut(solid) || solid.entity == entt::null) {
                ++i;
                continue;
            }
            state_.passing.push_back(solid.entity); // squeezed: it goes through until there is room
            if (state_.platform == solid.entity) leaveGround();
            blocking_.erase(blocking_.begin() + std::ptrdiff_t(i));
        }
    }
    bool pushOut(const Solid& solid) {
        const glm::vec3 movement = movementAt(solid, box().centre());
        const float far = glm::length(movement);
        std::vector<glm::vec3> ways;
        if (far > kNothing) {
            ways.push_back(movement / far);
            if (glm::length(sideways(movement)) > kNothing) ways.push_back(glm::normalize(sideways(movement)));
        }
        ways.push_back({0, 1, 0});
        for (const int axis : {0, 2})
            for (const float sign : {1.0f, -1.0f}) { // the sides of its voxels
                const glm::vec3 side = sideways(glm::vec3(solid.worldFromLocal[axis]) * sign);
                if (glm::length(side) > 0.1f) ways.push_back(glm::normalize(side));
            }
        float shortest = std::max(far, solid.entity == entt::null ? settings_.width * 0.5f : 0.0f) + 1.5f;
        std::optional<glm::vec3> best;
        for (const glm::vec3 way : ways) {
            if (glm::dot(way, movement) < -kNothing) continue; // not through to the other side
            if (const std::optional<float> length = wayOut(solid, way, shortest)) {
                shortest = *length;
                best = way * *length;
            }
        }
        if (!best) return false;
        state_.now += *best;
        state_.before += *best;
        return true;
    }
    // How far it has to go in a direction so that `solid` does not overlap it any more; nullopt: too far, or something
    // else is there.
    std::optional<float> wayOut(const Solid& solid, glm::vec3 way, float longest) const {
        constexpr float kPart = 0.25f;
        for (float length = kPart; length - kPart < longest; length += kPart) {
            const Box there = box().movedBy(way * length);
            const bool isBlocked = std::any_of(blocking_.begin(), blocking_.end(), [&](const Solid* other) { return other != &solid && overlaps(*other, there); });
            if (isBlocked) return std::nullopt;
            if (overlaps(solid, there)) continue;
            float inside = length - kPart, outside = length;
            for (int i = 0; i < 8; ++i) {
                const float middle = (inside + outside) * 0.5f;
                (overlaps(solid, box().movedBy(way * middle)) ? inside : outside) = middle;
            }
            return outside < longest ? std::optional(outside) : std::nullopt;
        }
        return std::nullopt;
    }

    // ---- one step ---------------------------------------------------------------------------------------------
    void step() {
        CharacterState& s = state_;
        constexpr float h = kStepSeconds;
        s.before = s.now;
        s.climbedBefore = s.climbed;
        s.climbed *= std::exp(-20.0f * h);
        if (std::abs(s.climbed) < 0.001f) s.climbed = 0.0f;

        if (s.push != glm::vec3(0.0f)) {
            if (s.push.y > 0.0f) leaveGround();
            s.drift += sideways(s.push);
            s.rise += s.push.y;
            s.push = glm::vec3(0.0f);
        }
        if (s.jump && s.isOnGround) {
            leaveGround();
            s.rise += std::sqrt(2.0f * gravity_ * settings_.jumpHeight);
        }
        s.jump = false;
        s.rise = std::clamp(s.rise, -kFastest, kFastest);

        const glm::vec3 way = glm::clamp(sideways(s.walk) + s.drift, -kFastest, kFastest) * h;
        for (const int axis : {0, 2}) goSideways(axis, way[axis]);
        if (s.isOnGround) {
            s.drift *= std::exp(-10.0f * h);
            if (glm::length(s.drift) < 0.5f) s.drift = glm::vec3(0.0f);
            stay();
        } else {
            fall(h);
        }
    }

    void goSideways(int axis, float distance) {
        while (std::abs(distance) > kNothing) {
            const Way way = go(axis, distance);
            distance -= way.length;
            if (!way.hit) return;
            if (climb(axis, distance)) continue;
            state_.drift[axis] = 0.0f;
            if (way.hit->isTurned) slide(*way.hit, axis, distance);
            return;
        }
    }
    // Up a small step, and onwards on top of it. Takes what it could go from the distance.
    bool climb(int axis, float& distance) {
        CharacterState& s = state_;
        if (!s.isOnGround || settings_.stepHeight <= 0.0f) return false;
        const glm::vec3 start = s.now;
        const float up = go(1, settings_.stepHeight).length;
        const float onwards = up < kNothing ? 0.0f : go(axis, std::clamp(distance, -kLongestMove, kLongestMove)).length;
        if (std::abs(onwards) < std::min(std::abs(distance), kLongestMove) * 0.01f || std::abs(onwards) < kNothing) {
            s.now = start;
            return false;
        }
        go(1, -up);
        distance -= onwards;
        s.climbed += s.now.y - start.y;
        return true;
    }
    // Along a wall that is not parallel to the axes.
    void slide(const Solid& wall, int axis, float distance) {
        glm::vec3 rest(0.0f), offset(0.0f);
        rest[axis] = distance;
        offset[axis] = std::copysign(0.1f, distance);
        const glm::vec3 normal = sideways(wallNormal(wall, box().movedBy(offset)));
        if (glm::length(normal) < 0.2f || glm::dot(normal, rest) >= 0.0f) return;
        const glm::vec3 side = glm::normalize(normal), along = rest - side * glm::dot(rest, side);
        const int first = along.x * side.x > 0.0f ? 0 : 2; // away from the wall, which makes room for the other one
        go(first, along[first]);
        go(2 - first, along[2 - first]);
    }

    void stay() {
        const float down = settings_.stepHeight + 0.05f; // also down small steps
        const Way way = free(box(), 1, -down, blocking_);
        if (!way.hit) {
            const glm::vec3 speed = state_.platformSpeed;
            leaveGround();
            for (const int axis : {0, 2}) goSideways(axis, speed[axis] * kStepSeconds); // in this step it has only moved on the platform
            return fall(kStepSeconds);
        }
        state_.now.y += way.length;
        if (way.length < -0.05f) state_.climbed += way.length;
        standOn(*way.hit);
    }
    void fall(float h) {
        CharacterState& s = state_;
        const float distance = s.rise * h - 0.5f * gravity_ * h * h; // so that it jumps exactly as high as it should
        s.rise = std::max(s.rise - gravity_ * h, -kFastest);
        const Way way = go(1, distance);
        if (!way.hit) return;
        s.rise = 0.0f;
        if (distance > 0.0f) return; // it was the ceiling
        const Solid& ground = *way.hit;
        s.isOnGround = true;
        standOn(ground);
        s.platformSpeed = s.platform == entt::null || seconds_ <= 0.0f ? glm::vec3(0.0f) : movementAt(*solids_.find(s.platform), s.now) / seconds_;
        s.drift -= sideways(s.platformSpeed); // from here on it is about how it moves on there
        catchUp(late_ - h);
        s.before += sideways(s.platformSpeed) * h; // seen from the platform, it was not left behind before
    }
    void standOn(const Solid& hit) { // what is under its middle, if there are several
        const Solid* ground = &hit;
        const glm::vec3 foot = state_.now;
        const float half = std::min(0.5f, settings_.width * 0.5f);
        const Box under{{foot.x - half, foot.y - 0.1f, foot.z - half}, {foot.x + half, foot.y, foot.z + half}};
        for (const Solid* const solid : blocking_)
            if (solid->entity != entt::null && overlaps(*solid, under)) ground = solid;
        state_.platform = ground->entity;
    }
    void leaveGround() { // it keeps the speed of what it stood on
        if (!state_.isOnGround) return;
        state_.isOnGround = false;
        state_.rise = 0.0f;
        if (state_.platform != entt::null) {
            state_.drift += sideways(state_.platformSpeed);
            state_.rise = state_.platformSpeed.y;
            catchUp(-late_);
        }
        state_.platform = entt::null;
        state_.platformSpeed = glm::vec3(0.0f);
    }

    // Platforms are where they belong at the end of the frame, but this step is about an earlier time. Whoever steps on or
    // off a fast one has to go along for the difference, or it would seem to jump on it.
    void catchUp(float seconds) {
        const glm::vec3 way = sideways(state_.platformSpeed) * seconds, start = state_.now;
        for (const int axis : {0, 2}) go(axis, way[axis]);
        state_.before += state_.now - start;
    }

    // ---- afterwards ----------------------------------------------------------------------------------------------
    void touch(std::vector<Touch>& touches) {
        std::vector<Entity> touching;
        const Box around = box().grownBy(0.15f);
        for (const Solid* const solid : near_) {
            if (solid->entity == entt::null || !overlaps(*solid, around)) continue;
            // A group is touched if something in it is.
            for (Entity group = solid->entity; group != entt::null && !play_.isIn(entity_, group); group = play_.parentOf(group))
                if (!isAmong(touching, group)) touching.push_back(group);
        }
        for (const Entity group : touching)
            if (!isAmong(state_.touching, group)) touches.push_back({entity_, group});
        state_.touching = std::move(touching);
    }

    void show(float blend) {
        CharacterState& s = state_;
        if (s.platform != entt::null) {
            const Solid& platform = *solids_.find(s.platform);
            s.platformPose = platform.worldFromLocal;
            s.nowOnPlatform = glm::vec3(platform.localFromWorld * glm::vec4(s.now, 1.0f));
            s.beforeOnPlatform = glm::vec3(platform.localFromWorld * glm::vec4(s.before, 1.0f));
        }
        if (s.face) turnTo(*s.face);
        s.shown = between(s.before - glm::vec3(0.0f, s.climbedBefore, 0.0f), s.now - glm::vec3(0.0f, s.climbed, 0.0f), blend);
        glm::mat4 pose = glm::mat4_cast(s.rotation);
        pose[3] = glm::vec4(s.shown - glm::vec3(pose * glm::vec4(s.foot, 0.0f)), 1.0f);
        play_.setPose(entity_, pose);
        s.written = play_.registry().get<Transform>(entity_);
    }
    void turnTo(glm::vec3 direction) {
        const glm::vec3 front = state_.rotation * glm::vec3(0, 0, -1);
        const float wanted = std::atan2(-direction.x, -direction.z), now = std::atan2(-front.x, -front.z);
        const float way = std::remainder(wanted - now, 2.0f * glm::pi<float>()), most = glm::radians(state_.faceSpeed) * seconds_;
        state_.rotation = glm::normalize(aroundVertical(std::clamp(way, -most, most)) * state_.rotation);
        if (std::abs(way) <= most) state_.face.reset();
    }

    PlayWorld& play_;
    const Solids& solids_;
    const Entity entity_;
    const Character settings_;
    CharacterState& state_;
    const float gravity_; // in voxels per second squared
    const float seconds_; // of this frame
    float late_ = 0.0f;   // from the end of the current step to the end of the frame, in seconds
    std::vector<const Solid*> near_, blocking_; // around it; and those that it cannot go through
};

} // namespace

Box boxOf(const Character& character, glm::vec3 foot) {
    const float half = character.width * 0.5f;
    return {{foot.x - half, foot.y, foot.z - half}, {foot.x + half, foot.y + character.height, foot.z + half}};
}

void moveCharacters(PlayWorld& play, Solids& solids, int steps, float blend, std::vector<Touch>& touches) {
    entt::registry& registry = play.registry();
    std::vector<Entity> characters;
    play.forEachShown([&](Entity entity, const glm::mat4&) {
        if (registry.all_of<Character, GroupRef, Transform>(entity)) characters.push_back(entity);
    });
    for (const auto [entity, state] : registry.view<CharacterState>().each()) // hidden ones start again when they are shown
        if (std::find(characters.begin(), characters.end(), entity) == characters.end()) state.isPlaced = false;
    for (const Entity entity : characters)
        if (!registry.all_of<CharacterState>(entity)) registry.emplace<CharacterState>(entity);
    for (const Entity entity : characters) {
        Walker(play, solids, entity).move(steps, blend, touches);
        solids.moved(play, entity); // the next one bumps into it where it is now
    }
}

} // namespace vx::play
