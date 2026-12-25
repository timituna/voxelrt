// Everything that scripts can do, defined once and independent of the script language (design v3 4.1, ADR-0039). The
// functions of each language, the reference and the files for code completion are all made from this list.
//
// Adding a feature = adding one entry in one of the api_*.cpp files. It is a promise: scripts of users depend on it.
#pragma once

#include "core/settings.h"
#include "script/value.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vx::script {

class ScriptHost;

enum class ApiType { Nothing, Any, YesNo, Number, Text, Vec2, Vec3, Object, List, Record };
std::string_view typeName(ApiType type); // "a number", as in messages and the reference
ApiType typeOf(const ScriptValue& value);

struct ApiParam {
    std::string_view name;
    ApiType type;
    std::string_view description;
    bool optional = false; // then nothing may be given; all later ones are optional, too
};

struct ApiContext { // what an entry can use
    play::PlayWorld& play;
    ScriptHost& host;
};
using ApiCall = ScriptValue (*)(ApiContext&, std::span<const ScriptValue>);

enum class ApiKind {
    Function, // scene.find("door")
    Value,    // scene.time; with `set` it can be changed
    Method,   // object:turn(5); the first argument is the object, which is not listed in `params`
    Property, // object.position, likewise
};

struct ApiEntry {
    std::string_view area; // "scene"; "object"; or for methods of a component its name, such as "character"
    std::string_view name;
    ApiKind kind;
    std::vector<ApiParam> params; // of functions and methods
    ApiType returns;              // or the type of the value
    std::string_view description;
    ApiCall call;          // for values and properties: reads it
    ApiCall set = nullptr; // values and properties that can be changed: the last argument is the new value

    bool isOfObject() const { return kind == ApiKind::Method || kind == ApiKind::Property; }
};

const std::vector<ApiEntry>& api();
const ApiEntry* findEntry(std::string_view area, std::string_view name, bool ofObject);

struct ApiArea { // "object", or what scripts find under a global name. Parts of objects are in components()
    std::string_view name, description;
};
std::span<const ApiArea> apiAreas(); // in the order of the reference

// Checks the arguments first. For methods and properties, the object comes first; it must still exist. Throws ScriptError.
ScriptValue call(const ApiEntry& entry, ApiContext& context, std::span<const ScriptValue> arguments);
ScriptValue read(const ApiEntry& entry, ApiContext& context, const play::ObjectId* object = nullptr);
void write(const ApiEntry& entry, ApiContext& context, const play::ObjectId* object, const ScriptValue& value);

// ---- for the entries ------------------------------------------------------------------------------
double numberAt(std::span<const ScriptValue> arguments, std::size_t i);
double numberOr(std::span<const ScriptValue> arguments, std::size_t i, double otherwise);
bool isGiven(std::span<const ScriptValue> arguments, std::size_t i);
const std::string& textAt(std::span<const ScriptValue> arguments, std::size_t i);
glm::vec3 vec3At(std::span<const ScriptValue> arguments, std::size_t i);
glm::vec3 directionAt(std::span<const ScriptValue> arguments, std::size_t i, std::string_view what); // one long, however long it was given
glm::vec2 vec2At(std::span<const ScriptValue> arguments, std::size_t i);
Entity objectAt(ApiContext& context, std::span<const ScriptValue> arguments, std::size_t i); // it exists
ScriptValue objectOrNothing(ApiContext& context, Entity entity);
std::string quotedName(ApiContext& context, Entity entity);

void addObjectApi(std::vector<ApiEntry>& entries);
void addSceneApi(std::vector<ApiEntry>& entries);
void addPlayApi(std::vector<ApiEntry>& entries);
void addVoxelApi(std::vector<ApiEntry>& entries); // and water

} // namespace vx::script
