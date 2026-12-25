// Groups that walk around (design v3 7.2). A script says where a character goes; what it bumps into, falls onto and
// rides on is worked out here, in steps of the same length whatever the frame rate is.
#pragma once

#include "play/solids.h"

#include <optional>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace vx::play {

inline constexpr float kStepSeconds = 1.0f / 60.0f;

// A component of everything that has a Character, during play. All in the world, and per second.
struct CharacterState {
    // What scripts want of it:
    glm::vec3 walk{0.0f}; // sideways; until they say something else
    glm::vec3 push{0.0f}; // is added to its speed with the next step
    bool jump = false;    // with the next step, if it stands on something
    std::optional<glm::vec3> face; // where it turns to
    float faceSpeed = 0.0f;        // degrees per second

    // What it does:
    bool isPlaced = false; // otherwise the rest means nothing
    glm::vec3 foot{0.0f};  // of the group: the middle of the bottom of its box, in its own voxels
    glm::vec3 now{0.0f}, before{0.0f}; // where that is: after the last step and the one before
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f}; // of the group
    glm::vec3 drift{0.0f}; // sideways, besides walking: pushed, or from something that moved
    float rise = 0.0f;     // upwards
    bool isOnGround = false;
    float climbed = 0.0f, climbedBefore = 0.0f; // steps are taken at once, but shown as a short climb

    // Something that it stands on carries it (design v3 7.2). So between two frames its place is kept there.
    Entity platform = entt::null; // null: it stands on loose voxels, or on nothing
    glm::vec3 nowOnPlatform{0.0f}, beforeOnPlatform{0.0f};
    glm::mat4 platformPose{1.0f};
    glm::vec3 platformSpeed{0.0f};

    std::vector<Entity> passing;  // these are too strong for it, so they go through it until there is room
    std::vector<Entity> touching; // what it touches now, with the groups around that

    // What the user sees:
    glm::vec3 shown{0.0f}; // now, between two steps
    glm::vec3 speed{0.0f}; // in the last step, with what carries it
    float turned = 0.0f;   // by its platform in this frame, in radians around the vertical
    Transform written;     // of the group. If it is something else, a script has moved it
};

struct Touch {
    Entity character = entt::null, other = entt::null;
};

// Phase 5: `steps` steps, and then shows them at `blend` of the way from the last one but one to the last one. So what
// is seen in a frame is what belongs to its time: the last step says where they are a little later.
void moveCharacters(PlayWorld& play, Solids& solids, int steps, float blend, std::vector<Touch>& touches);

Box boxOf(const Character& character, glm::vec3 foot);

} // namespace vx::play
