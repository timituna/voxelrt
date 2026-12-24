// What scripts can do with the user's input and with characters (design v3 7).
#include "core/water.h"
#include "play/character.h"
#include "play/particles.h"
#include "script/host.h"

#include <format>

namespace vx::script {
namespace {

using Arguments = std::span<const ScriptValue>;

const InputAction& actionAt(ApiContext& c, Arguments a, std::string_view function, ActionType type) {
    const InputMap& map = c.play.world().input();
    const InputAction* const action = findAction(map, textAt(a, 0));
    if (!action) {
        std::string all;
        for (const InputAction& one : map) all += (all.empty() ? "" : ", ") + one.name;
        throw ScriptError(std::format("input.{}: there is no action \"{}\". The Input panel has: {}", function, textAt(a, 0), all));
    }
    if (action->type != type)
        throw ScriptError(type == ActionType::Button ? std::format("input.{}: \"{}\" has two directions. Use input.axis2", function, action->name)
                                                     : std::format("input.{}: \"{}\" is a button. Use input.held, input.pressed or input.released", function, action->name));
    return *action;
}

play::CharacterState& stateOf(ApiContext& c, Arguments a) {
    entt::registry& registry = c.play.registry();
    const Entity entity = objectAt(c, a, 0);
    if (!registry.all_of<Character>(entity)) throw ScriptError(std::format("{} is not a character", quotedName(c, entity)));
    if (!registry.all_of<play::CharacterState>(entity)) registry.emplace<play::CharacterState>(entity); // it is new
    return registry.get<play::CharacterState>(entity);
}

ParticleEmitter& emitterOf(ApiContext& c, Arguments a) {
    const Entity entity = objectAt(c, a, 0);
    if (ParticleEmitter* const emitter = c.play.registry().try_get<ParticleEmitter>(entity)) return *emitter;
    throw ScriptError(std::format("{} makes no particles", quotedName(c, entity)));
}

} // namespace

void addPlayApi(std::vector<ApiEntry>& entries) {
    const auto input = [&](std::string_view name, ApiType returns, std::string_view description, ApiCall call) {
        entries.push_back({"input", name, ApiKind::Function, {{"action", ApiType::Text, "its name in the Input panel"}}, returns, description, call});
    };
    input("axis2", ApiType::Vec2, "Where an action with two directions points: x to the right, y forward or up. With keys it is one long at most. With the mouse it is its speed, "
                                  "and about 1 in a normal movement; so multiply it by dt to turn something.",
          [](ApiContext& c, Arguments a) -> ScriptValue { return directions(actionAt(c, a, "axis2", ActionType::TwoDirections), c.play.input(), c.play.seconds()); });
    input("held", ApiType::YesNo, "Whether a button is down.", [](ApiContext& c, Arguments a) -> ScriptValue { return isHeld(actionAt(c, a, "held", ActionType::Button), c.play.input()); });
    input("pressed", ApiType::YesNo, "Whether a button has gone down in this frame.",
          [](ApiContext& c, Arguments a) -> ScriptValue { return isPressed(actionAt(c, a, "pressed", ActionType::Button), c.play.input()); });
    input("released", ApiType::YesNo, "Whether a button has gone up in this frame.",
          [](ApiContext& c, Arguments a) -> ScriptValue { return isReleased(actionAt(c, a, "released", ActionType::Button), c.play.input()); });

    const auto method = [&](std::string_view name, std::vector<ApiParam> params, std::string_view description, ApiCall call) {
        entries.push_back({"character", name, ApiKind::Method, std::move(params), ApiType::Nothing, description, call});
    };
    const auto property = [&](std::string_view name, ApiType type, std::string_view description, ApiCall get) {
        entries.push_back({"character", name, ApiKind::Property, {}, type, description, get});
    };
    method("walk", {{"velocity", ApiType::Vec3, "in voxels per second, along the axes of the world. Up and down do not count"}},
           "Walks from now on. It goes on until walk is called again; walk(vec3(0, 0, 0)) stands still.", [](ApiContext& c, Arguments a) -> ScriptValue {
               const glm::vec3 velocity = vec3At(a, 1);
               stateOf(c, a).walk = {velocity.x, 0.0f, velocity.z};
               return {};
           });
    method("jump", {}, "Jumps as high as jump_height says. In the air nothing happens.", [](ApiContext& c, Arguments a) -> ScriptValue {
        stateOf(c, a).jump = true;
        return {};
    });
    method("push", {{"velocity", ApiType::Vec3, "in voxels per second"}}, "Adds to its speed, once: for wind, or something that throws it into the air. On the ground this ends soon.",
           [](ApiContext& c, Arguments a) -> ScriptValue {
               stateOf(c, a).push += vec3At(a, 1);
               return {};
           });
    method("face", {{"direction", ApiType::Vec3, "along the axes of the world. Up and down do not count"}, {"speed", ApiType::Number, "in degrees per second; at once if it is left out", true}},
           "Turns it around its middle until it looks in this direction. If the direction is zero, nothing happens.", [](ApiContext& c, Arguments a) -> ScriptValue {
               const glm::vec3 direction(vec3At(a, 1).x, 0.0f, vec3At(a, 1).z);
               const double speed = numberOr(a, 2, 1e9);
               if (speed < 0.0) throw ScriptError("character:face: the speed must not be negative");
               play::CharacterState& state = stateOf(c, a);
               if (glm::length(direction) < 1e-4f) return {};
               state.face = direction;
               state.faceSpeed = float(std::min(speed, 1e9));
               return {};
           });
    property("on_ground", ApiType::YesNo, "Whether it stands on something.", [](ApiContext& c, Arguments a) -> ScriptValue { return stateOf(c, a).isOnGround; });
    property("in_water", ApiType::YesNo, "Whether its feet are in water. The engine does nothing about that: it sinks and walks on the ground.",
             [](ApiContext& c, Arguments a) -> ScriptValue {
                 const play::CharacterState& state = stateOf(c, a);
                 return state.isPlaced && isInWater(c.play.world(), state.shown + glm::vec3(0.0f, 0.01f, 0.0f));
             });
    const auto particles = [&](std::string_view name, std::vector<ApiParam> params, std::string_view description, ApiCall call) {
        entries.push_back({"particles", name, ApiKind::Method, std::move(params), ApiType::Nothing, description, call});
    };
    particles("start", {}, "New ones appear from now on, beginning with a burst. If it is running already, nothing happens.", [](ApiContext& c, Arguments a) -> ScriptValue {
        emitterOf(c, a).emitting = true;
        return {};
    });
    particles("stop", {}, "No new ones appear. Those that exist live on.", [](ApiContext& c, Arguments a) -> ScriptValue {
        emitterOf(c, a).emitting = false;
        return {};
    });
    particles("emit", {{"count", ApiType::Number, "how many; as many as a burst has if it is left out", true}}, "Makes some at once, whether it is running or not. This does not work with the shore as the source.",
              [](ApiContext& c, Arguments a) -> ScriptValue {
                  const ParticleEmitter& emitter = emitterOf(c, a);
                  const double count = numberOr(a, 1, double(emitter.burst));
                  if (!(count >= 0.0 && count <= double(kMostParticles))) throw ScriptError(std::format("particles:emit: the count must be between 0 and {}", kMostParticles));
                  if (emitter.source == ParticleSource::Shore) throw ScriptError("particles:emit: these particles come with the waves, because their source is the shore");
                  entt::registry& registry = c.play.registry();
                  const Entity entity = objectAt(c, a, 0);
                  if (!registry.all_of<play::EmitterState>(entity)) registry.emplace<play::EmitterState>(entity);
                  uint32_t& wanted = registry.get<play::EmitterState>(entity).wanted;
                  wanted = std::min(wanted + uint32_t(count), uint32_t(kMostParticles));
                  return {};
              });

    property("standing_on", ApiType::Object, "The group that it stands on, or nothing: then it is in the air or on loose voxels.",
             [](ApiContext& c, Arguments a) -> ScriptValue { return objectOrNothing(c, stateOf(c, a).platform); });
    property("velocity", ApiType::Vec3, "How fast it really moves, in voxels per second, also through what it stands on.", [](ApiContext& c, Arguments a) -> ScriptValue { return stateOf(c, a).speed; });
}

} // namespace vx::script
