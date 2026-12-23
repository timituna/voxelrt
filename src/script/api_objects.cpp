// What scripts can do with every object (design v3 4.4).
#include "script/host.h"

#include <cmath>
#include <format>

#include <glm/gtc/matrix_transform.hpp>

namespace vx::script {
namespace {

using Arguments = std::span<const ScriptValue>;

Entity self(ApiContext& c, Arguments a) {
    return c.play.find(*a[0].as<play::ObjectId>());
}

// The object, if it can be moved.
Entity movable(ApiContext& c, Arguments a) {
    const Entity entity = self(c, a);
    if (!c.play.hasPose(entity))
        throw ScriptError(entity == c.play.find(kLooseVoxels) ? "the loose voxels cannot be moved. Move a group instead" : std::format("{} has no position", quotedName(c, entity)));
    return entity;
}
glm::mat4 poseOf(ApiContext& c, Arguments a) {
    return c.play.pose(movable(c, a));
}

glm::vec3 axisOr(Arguments a, std::size_t i, glm::vec3 otherwise) {
    if (!isGiven(a, i)) return otherwise;
    const glm::vec3 axis = vec3At(a, i);
    const float length = glm::length(axis);
    if (length < 1e-6f) throw ScriptError("the axis must not be zero");
    return axis / length;
}

glm::vec3 inReach(glm::vec3 position) { // beyond it, floats cannot tell voxels apart
    constexpr float kFarthest = 1e6f;
    if (glm::any(glm::greaterThan(glm::abs(position), glm::vec3(kFarthest)))) throw ScriptError("the position is too far away");
    return position;
}
void place(ApiContext& c, Entity entity, glm::mat4 pose) {
    inReach(glm::vec3(pose[3]));
    c.play.setPose(entity, pose);
}

// Turns a pose around an axis through a point.
glm::mat4 turned(const glm::mat4& pose, glm::vec3 point, glm::vec3 axis, double degrees) {
    const glm::mat4 turn = glm::rotate(glm::mat4(1.0f), float(glm::radians(std::remainder(degrees, 360.0))), axis);
    return glm::translate(glm::mat4(1.0f), point) * turn * glm::translate(glm::mat4(1.0f), -point) * pose;
}

} // namespace

void addObjectApi(std::vector<ApiEntry>& entries) {
    const auto property = [&](std::string_view name, ApiType type, std::string_view description, ApiCall get, ApiCall set = nullptr) {
        entries.push_back({"object", name, ApiKind::Property, {}, type, description, get, set});
    };
    const auto method = [&](std::string_view name, std::vector<ApiParam> params, ApiType returns, std::string_view description, ApiCall call) {
        entries.push_back({"object", name, ApiKind::Method, std::move(params), returns, description, call});
    };

    property("name", ApiType::Text, "The name in the Scene panel.",
             [](ApiContext& c, Arguments a) -> ScriptValue { return nameOf(c.play.registry(), self(c, a)); });
    property("exists", ApiType::YesNo, "Whether the object is still there. Everything else about an object that was removed is an error.",
             [](ApiContext& c, Arguments a) -> ScriptValue { return self(c, a) != entt::null; });
    property("position", ApiType::Vec3, "Where it stands in the world. For a group this is the origin of its voxels.",
             [](ApiContext& c, Arguments a) -> ScriptValue { return glm::vec3(poseOf(c, a)[3]); },
             [](ApiContext& c, Arguments a) -> ScriptValue {
                 glm::mat4 pose = poseOf(c, a);
                 pose[3] = glm::vec4(vec3At(a, 1), 1.0f);
                 place(c, self(c, a), pose);
                 return {};
             });
    property("local_position", ApiType::Vec3, "Where it stands in the group it is in. At the top level this is the same as position.",
             [](ApiContext& c, Arguments a) -> ScriptValue { return c.play.registry().get<Transform>(movable(c, a)).position; },
             [](ApiContext& c, Arguments a) -> ScriptValue {
                 Transform pose = c.play.registry().get<Transform>(movable(c, a));
                 pose.position = inReach(vec3At(a, 1));
                 c.play.setLocalPose(self(c, a), pose);
                 return {};
             });
    property("rotation", ApiType::Vec3, "How it is turned in the world, in degrees: x is up and down, y around the vertical, z is the tilt. To keep something turning, use turn().",
             [](ApiContext& c, Arguments a) -> ScriptValue { return eulerDegrees(toTransform(poseOf(c, a)).rotation); },
             [](ApiContext& c, Arguments a) -> ScriptValue {
                 const glm::mat4 pose = poseOf(c, a);
                 place(c, self(c, a), toMatrix({glm::vec3(pose[3]), fromEulerDegrees(vec3At(a, 1))}));
                 return {};
             });
    property("forward", ApiType::Vec3, "The direction in which it looks, one voxel long. In the editor this is -z.",
             [](ApiContext& c, Arguments a) -> ScriptValue { return -glm::normalize(glm::vec3(poseOf(c, a)[2])); });
    property("visible", ApiType::YesNo, "Whether it is shown. What is in a hidden group is not shown either. Scripts go on running.",
             [](ApiContext& c, Arguments a) -> ScriptValue { return !c.play.registry().all_of<Disabled>(self(c, a)); },
             [](ApiContext& c, Arguments a) -> ScriptValue {
                 if (*a[1].as<bool>()) c.play.registry().remove<Disabled>(self(c, a));
                 else c.play.registry().emplace_or_replace<Disabled>(self(c, a));
                 return {};
             });
    property("parent", ApiType::Object, "The group it is in, or nothing.",
             [](ApiContext& c, Arguments a) -> ScriptValue { return objectOrNothing(c, c.play.parentOf(self(c, a))); });
    property("children", ApiType::List, "What is directly in this group.", [](ApiContext& c, Arguments a) -> ScriptValue {
        ScriptList list;
        for (const Entity child : c.play.childrenOf(self(c, a))) list.push_back(c.play.idOf(child));
        return list;
    });

    method("find", {{"name", ApiType::Text, "the name in the Scene panel"}}, ApiType::Object, "The first object with this name inside of this group, or nothing.",
           [](ApiContext& c, Arguments a) -> ScriptValue { return objectOrNothing(c, c.play.findByName(textAt(a, 1), self(c, a))); });
    method("move", {{"offset", ApiType::Vec3, "in voxels, along the axes of the world"}}, ApiType::Nothing, "Moves it.", [](ApiContext& c, Arguments a) -> ScriptValue {
        glm::mat4 pose = poseOf(c, a);
        pose[3] += glm::vec4(vec3At(a, 1), 0.0f);
        place(c, self(c, a), pose);
        return {};
    });
    method("turn", {{"degrees", ApiType::Number, "counterclockwise, seen from the tip of the axis"}, {"axis", ApiType::Vec3, "vec3(0, 1, 0), which is upright, if it is left out", true}}, ApiType::Nothing,
           "Turns it on the spot. A group turns around the origin of its voxels.", [](ApiContext& c, Arguments a) -> ScriptValue {
               const glm::mat4 pose = poseOf(c, a);
               c.play.setPose(self(c, a), turned(pose, glm::vec3(pose[3]), axisOr(a, 2, {0, 1, 0}), numberAt(a, 1)));
               return {};
           });
    method("rotate_around", {{"point", ApiType::Vec3, "in the world"}, {"degrees", ApiType::Number, "as for turn"}, {"axis", ApiType::Vec3, "upright if it is left out", true}}, ApiType::Nothing,
           "Moves it on a circle around a point, and turns it along. A door does this around its hinge.", [](ApiContext& c, Arguments a) -> ScriptValue {
               place(c, movable(c, a), turned(poseOf(c, a), vec3At(a, 1), axisOr(a, 3, {0, 1, 0}), numberAt(a, 2)));
               return {};
           });
    method("look_at", {{"point", ApiType::Vec3, "in the world"}}, ApiType::Nothing, "Turns it so that it looks towards a point, and stands upright.", [](ApiContext& c, Arguments a) -> ScriptValue {
        const glm::vec3 position(poseOf(c, a)[3]), way = vec3At(a, 1) - position;
        if (glm::length(way) < 1e-4f) throw ScriptError("object:look_at: the point is where the object is");
        const float pitch = std::atan2(way.y, std::hypot(way.x, way.z)), yaw = std::hypot(way.x, way.z) < 1e-4f ? 0.0f : std::atan2(-way.x, -way.z);
        c.play.setPose(self(c, a), toMatrix({position, fromEulerDegrees(glm::degrees(glm::vec3(pitch, yaw, 0.0f)))}));
        return {};
    });
    method("show", {}, ApiType::Nothing, "The same as visible = true.", [](ApiContext& c, Arguments a) -> ScriptValue {
        c.play.registry().remove<Disabled>(self(c, a));
        return {};
    });
    method("hide", {}, ApiType::Nothing, "The same as visible = false.", [](ApiContext& c, Arguments a) -> ScriptValue {
        c.play.registry().emplace_or_replace<Disabled>(self(c, a));
        return {};
    });
    method("remove", {}, ApiType::Nothing, "Removes it and everything in it, when all scripts of this frame have run.", [](ApiContext& c, Arguments a) -> ScriptValue {
        const Entity entity = self(c, a);
        if (entity == c.play.find(kLooseVoxels)) throw ScriptError("the loose voxels cannot be removed");
        if (c.play.registry().all_of<ActiveCamera>(entity)) throw ScriptError("the active camera cannot be removed. Make another camera active first");
        c.play.remove(entity);
        return {};
    });
    method("send", {{"name", ApiType::Text, "what the message is about"}, {"value", ApiType::Any, "anything to go with it", true}}, ApiType::Nothing,
           "Sends a message to the scripts of this object. Their on_message is called in the next frame.", [](ApiContext& c, Arguments a) -> ScriptValue {
               c.host.post(*a[0].as<play::ObjectId>(), Event::Message, {a[1], a.size() > 2 ? a[2] : ScriptValue()});
               return {};
           });
}

} // namespace vx::script
