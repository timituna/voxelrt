// Cameras that stay with an object (design v3 7.3). They move once per frame, so that the view turns without delay.
#include "play/simulation.h"

#include <algorithm>
#include <cmath>

namespace vx::play {
namespace {

struct FollowState { // a component of every camera that follows something, during play
    float yaw = 0.0f, pitch = 0.0f; // in radians
    float distance = -1.0f;         // now; walls may keep it closer. Negative: not known yet
    glm::quat written{1.0f, 0.0f, 0.0f, 0.0f}; // of the camera. If it is something else, a script has turned it
};

glm::quat rotationOf(float yaw, float pitch) {
    return glm::angleAxis(yaw, glm::vec3(0, 1, 0)) * glm::angleAxis(pitch, glm::vec3(1, 0, 0));
}

// The way out from the head of the target, until something solid is there. The camera needs a little room around it.
float freeDistance(const PlayWorld& play, const Solids& solids, Entity target, glm::vec3 from, glm::vec3 way, float distance) {
    constexpr float kRoom = 0.4f;
    const auto roomAt = [&](float at) {
        const glm::vec3 point = from + way * at;
        return Box{point - kRoom, point + kRoom};
    };
    const Box start = roomAt(0.0f), end = roomAt(distance);
    std::vector<const Solid*> near = solids.near(play, {glm::min(start.lo, end.lo), glm::max(start.hi, end.hi)}, target);
    std::erase_if(near, [&](const Solid* solid) { return !solid->isSolid || overlaps(*solid, start); });
    for (float at = kLongestMove; at < distance + kLongestMove; at += kLongestMove)
        for (const Solid* const solid : near)
            if (overlaps(*solid, roomAt(std::min(at, distance)))) return at - kLongestMove;
    return distance;
}

} // namespace

void moveCameras(PlayWorld& play, const Solids& solids) {
    entt::registry& registry = play.registry();
    registry.clear<NotForCamera>();
    const InputAction* const look = findAction(play.world().input(), "look");
    std::vector<Entity> cameras; // no camera moves another one, so the order does not matter
    for (const Entity entity : registry.view<const FollowCamera, const Camera, const Transform>(entt::exclude<Disabled>)) cameras.push_back(entity);
    for (const Entity camera : cameras) {
        const FollowCamera settings = registry.get<FollowCamera>(camera);
        const Entity target = play.findFrom(camera, settings.target);
        if (target == entt::null || !play.hasPose(target)) continue;

        FollowState* state = registry.try_get<FollowState>(camera);
        const glm::quat now = glm::normalize(glm::quat_cast(glm::mat3(play.pose(camera))));
        if (!state || std::abs(glm::dot(now, state->written)) < 0.999999f) { // at first it looks where the user has turned it to
            if (!state) state = &registry.emplace<FollowState>(camera);
            const glm::vec3 view = now * glm::vec3(0, 0, -1);
            state->pitch = std::asin(std::clamp(view.y, -1.0f, 1.0f));
            state->yaw = std::hypot(view.x, view.z) > 1e-3f ? std::atan2(-view.x, -view.z) : 0.0f;
        }
        if (look && look->type == ActionType::TwoDirections && registry.all_of<ActiveCamera>(camera)) {
            const glm::vec2 turn = directions(*look, play.input(), play.seconds()) * settings.turnSpeed * play.seconds();
            state->yaw -= turn.x;
            state->pitch += turn.y;
        }
        state->pitch = std::clamp(state->pitch, std::min(settings.lowestAngle, settings.highestAngle), std::max(settings.lowestAngle, settings.highestAngle));

        const CharacterState* const character = registry.try_get<CharacterState>(target);
        const bool isCharacter = character && character->isPlaced;
        if (isCharacter) state->yaw += character->turned;
        state->yaw = std::remainder(state->yaw, 2.0f * glm::pi<float>());
        const glm::vec3 foot = isCharacter ? character->shown : glm::vec3(play.pose(target) * glm::vec4(footOf(play, target), 1.0f));
        const glm::vec3 head = foot + glm::vec3(0.0f, settings.height, 0.0f);
        const glm::quat rotation = rotationOf(state->yaw, state->pitch);
        const glm::vec3 back = rotation * glm::vec3(0, 0, 1);

        const float wanted = settings.distance > 0.0f ? freeDistance(play, solids, target, head, back, settings.distance) : 0.0f;
        const bool isAway = state->distance >= 0.0f && wanted > state->distance; // back again slowly, but closer at once
        state->distance = isAway ? wanted + (state->distance - wanted) * std::exp(-8.0f * play.seconds()) : wanted;
        glm::mat4 pose = glm::mat4_cast(rotation);
        const glm::vec3 eye = head + back * state->distance;
        pose[3] = glm::vec4(eye, 1.0f);
        play.setPose(camera, pose);
        state->written = rotation;

        // Seen from inside, it would be in the way.
        const Character* const box = registry.try_get<Character>(target);
        const bool isInside = settings.distance <= 0.0f || (box && boxOf(*box, foot).grownBy(1.0f).overlaps({eye, eye}));
        if (isInside && registry.all_of<ActiveCamera>(camera)) {
            const auto hide = [&](const auto& self, Entity entity) -> void {
                registry.emplace_or_replace<NotForCamera>(entity);
                for (const Entity child : play.childrenOf(entity)) self(self, child);
            };
            hide(hide, target);
        }
    }
}

} // namespace vx::play
