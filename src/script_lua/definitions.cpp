// Definitions for the Lua language server (LuaLS), which many editors use: they make code completion and hints work.
#include "script_lua/lua_script.h"

#include "script/fields.h"

#include <format>

namespace vx::script {
namespace {

std::string_view luaType(ApiType type) {
    switch (type) {
    case ApiType::Nothing: return "nil";
    case ApiType::Any: return "any";
    case ApiType::YesNo: return "boolean";
    case ApiType::Number: return "number";
    case ApiType::Text: return "string";
    case ApiType::Vec2: return "vec2";
    case ApiType::Vec3: return "vec3";
    case ApiType::Object: return "object";
    case ApiType::List: return "any[]";
    case ApiType::Record: return "table";
    }
    return "any";
}

void addFunction(std::string& text, std::string_view owner, const ApiEntry& entry) {
    text += std::format("---{}\n", entry.description);
    std::string names;
    for (const ApiParam& param : entry.params) {
        text += std::format("---@param {}{} {} {}\n", param.name, param.optional ? "?" : "", luaType(param.type), param.description);
        names += std::format("{}{}", names.empty() ? "" : ", ", param.name);
    }
    if (entry.returns != ApiType::Nothing) text += std::format("---@return {}{}\n", luaType(entry.returns), entry.returns == ApiType::Object ? "?" : "");
    text += std::format("function {}{}{}({}) end\n\n", owner, entry.kind == ApiKind::Method ? ":" : ".", entry.name, names);
}

void addClass(std::string& text, std::string_view className, std::string_view name, bool ofObjects, std::string_view description, const std::vector<FieldInfo>& fields) {
    text += std::format("---{}\n---@class {}\n", description, className);
    for (const ApiEntry& entry : api())
        if (entry.area == name && entry.kind == (ofObjects ? ApiKind::Property : ApiKind::Value))
            text += std::format("---@field {} {}{} {}\n", entry.name, luaType(entry.returns), entry.returns == ApiType::Object ? "?" : "", entry.description);
    for (const FieldInfo& field : fields) text += std::format("---@field {} {} {} {}\n", field.name, luaType(field.type), fieldDescription(name, field.name), field.limits);
}

} // namespace

std::string luaDefinitions() {
    std::string text = R"(---@meta
-- Made by the engine: what scripts can use, for code completion in your editor. Changes in here have no effect.

---Two numbers. They cannot be changed: make a new one instead.
---@class vec2
---@field x number
---@field y number
---@operator add(vec2): vec2
---@operator sub(vec2): vec2
---@operator mul(number|vec2): vec2
---@operator div(number|vec2): vec2
---@operator unm: vec2
local v2 = {}
---@return number
function v2:length() end
---@return vec2 # one long, or zero
function v2:normalized() end
---@param other vec2
---@return number
function v2:dot(other) end
---@param other vec2
---@return number
function v2:distance(other) end
---@param other vec2
---@param part number 0 gives this one, 1 the other one
---@return vec2
function v2:lerp(other, part) end

---Three numbers: a position, a direction or a colour. They cannot be changed: make a new one instead.
---@class vec3
---@field x number
---@field y number
---@field z number
---@operator add(vec3): vec3
---@operator sub(vec3): vec3
---@operator mul(number|vec3): vec3
---@operator div(number|vec3): vec3
---@operator unm: vec3
local v3 = {}
---@return number
function v3:length() end
---@return vec3 # one long, or zero
function v3:normalized() end
---@param other vec3
---@return number
function v3:dot(other) end
---@param other vec3
---@return vec3
function v3:cross(other) end
---@param other vec3
---@return number
function v3:distance(other) end
---@param other vec3
---@param part number 0 gives this one, 1 the other one
---@return vec3
function v3:lerp(other, part) end

---@param x? number
---@param y? number
---@return vec2
function vec2(x, y) end
---@param x? number
---@param y? number
---@param z? number
---@return vec3
function vec3(x, y, z) end

---For the table `properties` of a script.
property = {}
---@param default number
---@param limits? { min: number?, max: number? }
---@return number
function property.number(default, limits) end
---An object that is chosen in the inspector.
---@return object?
function property.object() end
---@param default? vec3 red, green and blue
---@return vec3
function property.color(default) end

---What a script gets as `self`. It also has the properties of the script, and whatever the script keeps in it.
---@class script
---@field object object the object that the script is on
---@field [string] any

)";
    for (const ComponentInfo& component : components()) {
        const std::string part = std::format("{}_of_object", component.name); // "camera" is something else
        addClass(text, part, component.name, true, component.description, component.fields);
        text += std::format("local {} = {{}}\n\n", part);
        for (const ApiEntry& entry : api())
            if (entry.area == component.name && entry.kind == ApiKind::Method) addFunction(text, part, entry);
    }
    for (const ApiArea& area : apiAreas()) {
        const bool isObject = area.name == "object";
        addClass(text, area.name, area.name, isObject, area.description, area.name == "graphics" ? graphicsFields() : std::vector<FieldInfo>{});
        if (isObject)
            for (const ComponentInfo& component : components()) text += std::format("---@field {0} {0}_of_object?\n", component.name);
        text += std::format("{}{} = {{}}\n\n", isObject ? "local " : "", area.name);
        for (const ApiEntry& entry : api())
            if (entry.area == area.name && entry.kind == (isObject ? ApiKind::Method : ApiKind::Function)) addFunction(text, area.name, entry);
    }
    text += "-- Functions that a script can have. The engine calls them.\n\n";
    for (std::size_t i = 0; i < kEventCount; ++i) {
        const EventInfo& event = eventInfo(Event(i));
        text += std::format("---{}\n---@param self script\n", event.description);
        std::string names;
        for (const ApiParam& param : event.params) {
            text += std::format("---@param {} {} {}\n", param.name, luaType(param.type), param.description);
            names += std::format(", {}", param.name);
        }
        text += std::format("function {}(self{}) end\n\n", event.name, names);
    }
    return text;
}

} // namespace vx::script
