// What scripts can do with the scene as a whole, and the small helpers (design v3 4.4).
#include "play/solids.h"
#include "script/host.h"

#include <cmath>
#include <format>

namespace vx::script {
namespace {

using Arguments = std::span<const ScriptValue>;

Entity activeCamera(ApiContext& c) {
    for (const Entity entity : c.play.registry().view<const ActiveCamera, const Camera>()) return entity;
    return entt::null;
}
glm::vec3 viewDirection(ApiContext& c) {
    const Entity camera = activeCamera(c);
    return camera == entt::null ? glm::vec3(0, 0, -1) : -glm::normalize(glm::vec3(c.play.pose(camera)[2]));
}

} // namespace

void addSceneApi(std::vector<ApiEntry>& entries) {
    const auto function = [&](std::string_view area, std::string_view name, std::vector<ApiParam> params, ApiType returns, std::string_view description, ApiCall call) {
        entries.push_back({area, name, ApiKind::Function, std::move(params), returns, description, call});
    };
    const auto value = [&](std::string_view area, std::string_view name, ApiType type, std::string_view description, ApiCall get, ApiCall set = nullptr) {
        entries.push_back({area, name, ApiKind::Value, {}, type, description, get, set});
    };

    // ---- scene --------------------------------------------------------------------------------------
    function("scene", "find", {{"name", ApiType::Text, "the name in the Scene panel"}}, ApiType::Object, "The first object with this name, also inside of groups; or nothing.",
             [](ApiContext& c, Arguments a) -> ScriptValue { return objectOrNothing(c, c.play.findByName(textAt(a, 0))); });
    function("scene", "create", {{"blueprint", ApiType::Text, "the name of a group with \"Keep as a blueprint\""}, {"position", ApiType::Vec3, "in the world"}, {"degrees", ApiType::Number, "how far it is turned around the vertical", true}},
             ApiType::Object, "Places a copy of a blueprint. Its scripts start in the next frame.", [](ApiContext& c, Arguments a) -> ScriptValue {
                 const Uuid blueprint = c.play.blueprintNamed(textAt(a, 0));
                 if (blueprint.isNull())
                     throw ScriptError(std::format("scene.create: there is no blueprint named \"{}\". Groups become blueprints with \"Keep as a blueprint\" in the inspector", textAt(a, 0)));
                 constexpr std::size_t kMost = SceneTree::kMaxNodes / 2;
                 if (c.play.objectCount() >= kMost) throw ScriptError(std::format("scene.create: there are already {} objects", kMost));
                 if (c.play.objectCount() + c.play.objectsIn(blueprint) > kMost)
                     throw ScriptError(std::format("scene.create: \"{}\" has so much in it that there would be more than {} objects", textAt(a, 0), kMost));
                 return c.play.idOf(c.play.create(blueprint, {vec3At(a, 1), fromEulerDegrees({0.0f, float(std::remainder(numberOr(a, 2, 0.0), 360.0)), 0.0f})}));
             });
    function("scene", "raycast", {{"from", ApiType::Vec3, "in the world"}, {"direction", ApiType::Vec3, "of any length"}, {"distance", ApiType::Number, "how far it goes, in voxels; 1000 if it is left out", true},
                                  {"without", ApiType::Object, "a group that it passes through, usually the one that looks", true}},
             ApiType::Record, "The first voxel in a direction, or nothing. Water does not count. The table has: object, the group or the entry of the loose voxels; cell, in the voxels of that group; distance; and normal, the "
                              "direction in which the side looks that was hit.", [](ApiContext& c, Arguments a) -> ScriptValue {
                 const Ray ray{vec3At(a, 0), directionAt(a, 1, "scene.raycast: the direction")};
                 c.play.finishEdits();
                 const std::optional<play::RayHit> hit = play::castRay(c.play, ray, float(std::clamp(numberOr(a, 2, 1000.0), 0.0, 1e6)), isGiven(a, 3) ? objectAt(c, a, 3) : Entity{entt::null});
                 if (!hit) return {};
                 return ScriptRecord{{"object", "cell", "distance", "normal"}, {c.play.idOf(hit->entity), glm::vec3(hit->cell), hit->distance, hit->normal}};
             });
    value("scene", "time", ApiType::Number, "Seconds since play started, without pauses.", [](ApiContext& c, Arguments) -> ScriptValue { return c.host.time(); });

    // ---- camera -------------------------------------------------------------------------------------
    value("camera", "active", ApiType::Object, "The camera through which the scene is seen. It can be moved like every object, and another one can take its place.",
          [](ApiContext& c, Arguments) -> ScriptValue { return objectOrNothing(c, activeCamera(c)); },
          [](ApiContext& c, Arguments a) -> ScriptValue {
              const Entity entity = objectAt(c, a, 0);
              if (!c.play.registry().all_of<Camera>(entity)) throw ScriptError(std::format("camera.active: {} is not a camera", quotedName(c, entity)));
              c.play.registry().clear<ActiveCamera>();
              c.play.registry().emplace<ActiveCamera>(entity);
              return {};
          });
    value("camera", "direction", ApiType::Vec3, "The direction in which the active camera looks, one voxel long.", [](ApiContext& c, Arguments) -> ScriptValue { return viewDirection(c); });
    function("camera", "ground_direction", {{"input", ApiType::Vec2, "x is to the right, y is forward; as from input.axis2(\"move\")"}}, ApiType::Vec3,
             "Turns a direction on the screen into one along the ground, as the active camera sees it.", [](ApiContext& c, Arguments a) -> ScriptValue {
                 const glm::vec3 view = viewDirection(c);
                 glm::vec3 forward(view.x, 0.0f, view.z);
                 if (glm::length(forward) < 1e-3f) { // straight up or down: what is up in the image
                     const Entity camera = activeCamera(c);
                     const glm::vec3 up = camera == entt::null ? glm::vec3(0, 0, -1) : glm::vec3(c.play.pose(camera)[1]);
                     forward = glm::vec3(up.x, 0.0f, up.z) * (view.y > 0.0f ? -1.0f : 1.0f);
                 }
                 forward = glm::normalize(forward);
                 const glm::vec2 input = vec2At(a, 0);
                 return forward * input.y + glm::vec3(-forward.z, 0.0f, forward.x) * input.x;
             });

    // ---- helpers --------------------------------------------------------------------------------------
    function("timer", "start", {{"name", ApiType::Text, "given to on_timer; a timer of this script with the same name starts again"}, {"seconds", ApiType::Number, "until then"}}, ApiType::Nothing,
             "Calls on_timer(self, name) of this script once, after this time.", [](ApiContext& c, Arguments a) -> ScriptValue {
                 if (numberAt(a, 1) < 0.0) throw ScriptError("timer.start: the time must not be negative");
                 c.host.startTimer(textAt(a, 0), numberAt(a, 1));
                 return {};
             });
    function("timer", "stop", {{"name", ApiType::Text, "of the timer"}}, ApiType::Nothing, "Stops a timer of this script, if there is one with this name.", [](ApiContext& c, Arguments a) -> ScriptValue {
        c.host.stopTimer(textAt(a, 0));
        return {};
    });
    function("random", "number", {{"min", ApiType::Number, "0 if it is left out", true}, {"max", ApiType::Number, "1 if it is left out", true}}, ApiType::Number, "A number between the two.",
             [](ApiContext& c, Arguments a) -> ScriptValue {
                 const double lo = numberOr(a, 0, 0.0), hi = numberOr(a, 1, 1.0);
                 return lo + (hi - lo) * double(c.host.random()() >> 11) * 0x1p-53; // the same on every platform
             });
    function("random", "whole", {{"min", ApiType::Number, "the smallest one"}, {"max", ApiType::Number, "the largest one"}}, ApiType::Number, "A whole number from min to max, both included.",
             [](ApiContext& c, Arguments a) -> ScriptValue {
                 const double lo = std::ceil(numberAt(a, 0)), hi = std::floor(numberAt(a, 1));
                 if (!(lo <= hi) || hi - lo > 1e9 || std::abs(lo) > 1e15) throw ScriptError("random.whole: there is no such number, or there are too many");
                 return lo + double(c.host.random()() % uint64_t(hi - lo + 1.0));
             });
    function("console", "print", {{"text", ApiType::Text, "one or more lines"}}, ApiType::Nothing, "Writes something into the console.", [](ApiContext& c, Arguments a) -> ScriptValue {
        c.host.print(ConsoleLine::Kind::Info, textAt(a, 0));
        return {};
    });
    function("console", "warn", {{"text", ApiType::Text, "what is wrong"}}, ApiType::Nothing, "Writes a warning into the console.", [](ApiContext& c, Arguments a) -> ScriptValue {
        c.host.print(ConsoleLine::Kind::Warning, textAt(a, 0));
        return {};
    });
}

} // namespace vx::script
