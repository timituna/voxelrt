#include "script/api.h"

#include <cmath>
#include <format>

namespace vx::script {

std::string_view typeName(ApiType type) {
    switch (type) {
    case ApiType::Nothing: return "nothing";
    case ApiType::Any: return "any value";
    case ApiType::YesNo: return "true or false";
    case ApiType::Number: return "a number";
    case ApiType::Text: return "a text";
    case ApiType::Vec2: return "a vec2";
    case ApiType::Vec3: return "a vec3";
    case ApiType::Object: return "an object";
    case ApiType::List: return "a list";
    case ApiType::Record: return "a table with names";
    }
    return "?";
}

ApiType typeOf(const ScriptValue& value) {
    constexpr ApiType kTypes[] = {ApiType::Nothing, ApiType::YesNo, ApiType::Number, ApiType::Text, ApiType::Vec2,
                                  ApiType::Vec3, ApiType::Object, ApiType::List, ApiType::Record};
    static_assert(std::size(kTypes) == std::variant_size_v<decltype(ScriptValue::data)>);
    return kTypes[value.data.index()];
}

std::span<const ApiArea> apiAreas() {
    static constexpr ApiArea kAreas[] = {
        {"object", "What every object of the scene has. A script reaches the object it is on through self.object."},
        {"scene", "The scene as a whole."},
        {"voxels", "The voxels of the scene. A cell is named by whole numbers; others are rounded down. Without a group, cells are those of the world, and the loose voxels are meant. "
                   "With a group, they are its own, as scene.raycast gives them. If several linked copies share their contents, only this one changes."},
        {"water", "All water of the scene. Its settings are part of the water object: scene.find(\"Water\").water.wave1_height = 5."},
        {"input", "What the user does. The Input panel says which keys belong to which action; the keyboard and the mouse belong to the game after a click on the image."},
        {"camera", "The camera through which the scene is seen."},
        {"timer", "Calls on_timer of this script after some time."},
        {"random", "Random numbers."},
        {"console", "Messages for whoever makes the scene."},
        {"graphics", "The settings of the Graphics tab. Changes are gone when play stops."},
    };
    return kAreas;
}

const std::vector<ApiEntry>& api() {
    static const std::vector<ApiEntry> kEntries = [] {
        std::vector<ApiEntry> entries;
        addObjectApi(entries);
        addSceneApi(entries);
        addVoxelApi(entries);
        addPlayApi(entries);
        return entries;
    }();
    return kEntries;
}

const ApiEntry* findEntry(std::string_view area, std::string_view name, bool ofObject) {
    for (const ApiEntry& entry : api())
        if (entry.area == area && entry.name == name && entry.isOfObject() == ofObject) return &entry;
    return nullptr;
}

namespace {

std::string fullName(const ApiEntry& entry) {
    return std::format("{}{}{}", entry.area, entry.kind == ApiKind::Method ? ":" : ".", entry.name);
}

void checkValue(const std::string& where, ApiType wanted, const ScriptValue& value) {
    const ApiType given = typeOf(value);
    const bool isEmpty = given == ApiType::List && value.as<ScriptList>()->empty(); // an empty table could be either
    if (wanted != ApiType::Any && given != wanted && !(isEmpty && wanted == ApiType::Record))
        throw ScriptError(std::format("{} must be {}, not {}", where, typeName(wanted), typeName(given)));
    const auto isFinite = [](const auto& v) {
        for (glm::length_t i = 0; i < v.length(); ++i)
            if (!std::isfinite(v[i])) return false;
        return true;
    };
    const double* number = value.as<double>();
    const glm::vec2* v2 = value.as<glm::vec2>();
    const glm::vec3* v3 = value.as<glm::vec3>();
    if ((number && !std::isfinite(*number)) || (v2 && !isFinite(*v2)) || (v3 && !isFinite(*v3)))
        throw ScriptError(std::format("{} must be a finite number", where));
}

void checkObject(const ApiEntry& entry, ApiContext& context, play::ObjectId object) {
    if (entry.name == "exists" && entry.kind == ApiKind::Property) return; // the one thing that can always be asked
    const Entity entity = context.play.find(object);
    if (entity == entt::null) throw ScriptError(std::format("{}: the object does not exist any more", fullName(entry)));
}

} // namespace

ScriptValue call(const ApiEntry& entry, ApiContext& context, std::span<const ScriptValue> arguments) {
    const std::size_t first = entry.kind == ApiKind::Method ? 1 : 0;
    if (first == 1) {
        const play::ObjectId* object = arguments.empty() ? nullptr : arguments[0].as<play::ObjectId>();
        if (!object) throw ScriptError(std::format("{} has to be called with ':' on an object", fullName(entry)));
        checkObject(entry, context, *object);
    }
    if (arguments.size() > first + entry.params.size())
        throw ScriptError(entry.params.empty() ? std::format("{} takes no values", fullName(entry))
                                               : std::format("{} takes at most {} {}", fullName(entry), entry.params.size(), entry.params.size() == 1 ? "value" : "values"));
    for (std::size_t i = 0; i < entry.params.size(); ++i) {
        const ApiParam& param = entry.params[i];
        const bool given = isGiven(arguments, first + i);
        if (!given && param.optional) continue;
        if (!given && param.type != ApiType::Any) throw ScriptError(std::format("{}: the value \"{}\" is missing ({})", fullName(entry), param.name, param.description));
        if (given) checkValue(std::format("{}: \"{}\"", fullName(entry), param.name), param.type, arguments[first + i]);
    }
    return entry.call(context, arguments);
}

ScriptValue read(const ApiEntry& entry, ApiContext& context, const play::ObjectId* object) {
    if (!object) return entry.call(context, {});
    checkObject(entry, context, *object);
    const ScriptValue self(*object);
    return entry.call(context, {&self, 1});
}

void write(const ApiEntry& entry, ApiContext& context, const play::ObjectId* object, const ScriptValue& value) {
    if (!entry.set) throw ScriptError(std::format("{} can only be read", fullName(entry)));
    if (object) checkObject(entry, context, *object);
    checkValue(fullName(entry), entry.returns, value);
    const ScriptValue arguments[] = {object ? ScriptValue(*object) : ScriptValue(), value};
    entry.set(context, object ? std::span<const ScriptValue>(arguments) : std::span<const ScriptValue>(arguments).subspan(1));
}

// ---- for the entries ------------------------------------------------------------------------------

bool isGiven(std::span<const ScriptValue> arguments, std::size_t i) {
    return i < arguments.size() && !arguments[i].isNothing();
}
double numberAt(std::span<const ScriptValue> arguments, std::size_t i) {
    return *arguments[i].as<double>();
}
double numberOr(std::span<const ScriptValue> arguments, std::size_t i, double otherwise) {
    return isGiven(arguments, i) ? numberAt(arguments, i) : otherwise;
}
const std::string& textAt(std::span<const ScriptValue> arguments, std::size_t i) {
    return *arguments[i].as<std::string>();
}
glm::vec3 vec3At(std::span<const ScriptValue> arguments, std::size_t i) {
    return *arguments[i].as<glm::vec3>();
}
glm::vec3 directionAt(std::span<const ScriptValue> arguments, std::size_t i, std::string_view what) {
    const glm::dvec3 direction(vec3At(arguments, i));
    const double length = glm::length(direction); // as a float it could be infinite
    if (length < 1e-6) throw ScriptError(std::format("{} must not be zero", what));
    return glm::vec3(direction / length);
}
glm::vec2 vec2At(std::span<const ScriptValue> arguments, std::size_t i) {
    return *arguments[i].as<glm::vec2>();
}
Entity objectAt(ApiContext& context, std::span<const ScriptValue> arguments, std::size_t i) {
    const Entity entity = context.play.find(*arguments[i].as<play::ObjectId>());
    if (entity == entt::null) throw ScriptError("the object does not exist any more");
    return entity;
}
ScriptValue objectOrNothing(ApiContext& context, Entity entity) {
    return entity == entt::null ? ScriptValue() : ScriptValue(context.play.idOf(entity));
}
std::string quotedName(ApiContext& context, Entity entity) {
    return std::format("\"{}\"", nameOf(context.play.registry(), entity));
}

} // namespace vx::script
