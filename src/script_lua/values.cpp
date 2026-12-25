// Values between Lua and the engine, and the vectors.
#include "script_lua/state.h"

#include <cmath>
#include <format>
#include <map>
#include <new>

namespace vx::script::lua {
namespace {

constexpr const char* kVec2 = "vec2";
constexpr const char* kVec3 = "vec3";

template <class V> constexpr const char* kName = V::length() == 2 ? kVec2 : kVec3;
template <class V> void push(lua_State* L, V v) {
    static_assert(std::is_trivially_destructible_v<V>);
    new (lua_newuserdatauv(L, sizeof(V), 0)) V(v);
    luaL_setmetatable(L, kName<V>);
}
template <class V> const V* get(lua_State* L, int index) {
    return static_cast<const V*>(luaL_testudata(L, index, kName<V>));
}
template <class V> const V& check(lua_State* L, int index) {
    return *static_cast<const V*>(luaL_checkudata(L, index, kName<V>));
}

template <class V, class F> int arithmetic(lua_State* L, const char* what, F&& f) { // V with V, V with number, number with V
    const V *a = get<V>(L, 1), *b = get<V>(L, 2);
    if (a && b) push(L, f(*a, *b));
    else if (a && lua_isnumber(L, 2)) push(L, f(*a, V(float(lua_tonumber(L, 2)))));
    else if (b && lua_isnumber(L, 1)) push(L, f(V(float(lua_tonumber(L, 1))), *b));
    else return luaL_error(L, "cannot %s a %s and a %s", what, a ? kName<V> : luaL_typename(L, 1), a ? luaL_typename(L, 2) : kName<V>);
    return 1;
}
template <class V> int addition(lua_State* L) {
    if (!get<V>(L, 1) || !get<V>(L, 2)) return luaL_error(L, "only a %s can be added to or subtracted from a %s", kName<V>, kName<V>);
    push(L, check<V>(L, 1) + check<V>(L, 2));
    return 1;
}
template <class V> int subtraction(lua_State* L) {
    if (!get<V>(L, 1) || !get<V>(L, 2)) return luaL_error(L, "only a %s can be added to or subtracted from a %s", kName<V>, kName<V>);
    push(L, check<V>(L, 1) - check<V>(L, 2));
    return 1;
}
template <class V> int negation(lua_State* L) {
    push(L, -check<V>(L, 1));
    return 1;
}
template <class V> int isEqual(lua_State* L) {
    const V *a = get<V>(L, 1), *b = get<V>(L, 2);
    lua_pushboolean(L, a && b && *a == *b);
    return 1;
}
template <class V> int text(lua_State* L) {
    const V& v = check<V>(L, 1);
    std::string all;
    for (glm::length_t i = 0; i < V::length(); ++i) all += std::format("{}{:.6g}", i ? ", " : "", v[i]);
    lua_pushfstring(L, "%s(%s)", kName<V>, all.c_str());
    return 1;
}

template <class V> int lengthOf(lua_State* L) {
    lua_pushnumber(L, glm::length(check<V>(L, 1)));
    return 1;
}
template <class V> int normalized(lua_State* L) {
    const V& v = check<V>(L, 1);
    const float length = glm::length(v);
    push(L, length > 1e-12f ? v / length : V(0.0f));
    return 1;
}
template <class V> int dot(lua_State* L) {
    lua_pushnumber(L, glm::dot(check<V>(L, 1), check<V>(L, 2)));
    return 1;
}
template <class V> int distance(lua_State* L) {
    lua_pushnumber(L, glm::distance(check<V>(L, 1), check<V>(L, 2)));
    return 1;
}
template <class V> int blend(lua_State* L) {
    push(L, glm::mix(check<V>(L, 1), check<V>(L, 2), float(luaL_checknumber(L, 3))));
    return 1;
}
int cross(lua_State* L) {
    push(L, glm::cross(check<glm::vec3>(L, 1), check<glm::vec3>(L, 2)));
    return 1;
}

template <class V> int index(lua_State* L) { // upvalue: the methods
    const V& v = check<V>(L, 1);
    std::size_t length = 0;
    const char* const key = lua_type(L, 2) == LUA_TSTRING ? lua_tolstring(L, 2, &length) : "";
    if (length == 1 && key[0] >= 'x' && key[0] < 'x' + V::length()) {
        lua_pushnumber(L, v[key[0] - 'x']);
        return 1;
    }
    lua_pushvalue(L, 2);
    if (lua_rawget(L, lua_upvalueindex(1)) != LUA_TNIL) return 1;
    return luaL_error(L, "a %s has no \"%s\"", kName<V>, luaL_tolstring(L, 2, nullptr));
}
template <class V> int newIndex(lua_State* L) {
    return luaL_error(L, V::length() == 2 ? "a vec2 cannot be changed. Make a new one, such as vec2(v.x, 5)"
                                          : "a vec3 cannot be changed. Make a new one, such as vec3(v.x, 5, v.z)");
}
template <class V> int construct(lua_State* L) {
    const int count = lua_gettop(L);
    V v(0.0f);
    if (count != 0 && count != V::length()) return luaL_error(L, "%s needs %d numbers", kName<V>, int(V::length()));
    for (int i = 0; i < count; ++i) v[i] = float(luaL_checknumber(L, i + 1));
    push(L, v);
    return 1;
}

template <class V> void addType(lua_State* L) {
    luaL_newmetatable(L, kName<V>);
    const luaL_Reg events[] = {{"__add", addition<V>},
                               {"__sub", subtraction<V>},
                               {"__mul", [](lua_State* s) { return arithmetic<V>(s, "multiply", [](const V& a, const V& b) { return a * b; }); }},
                               {"__div", [](lua_State* s) { return arithmetic<V>(s, "divide", [](const V& a, const V& b) { return a / b; }); }},
                               {"__unm", negation<V>},
                               {"__eq", isEqual<V>},
                               {"__tostring", text<V>},
                               {"__newindex", newIndex<V>},
                               {nullptr, nullptr}};
    luaL_setfuncs(L, events, 0);
    lua_newtable(L);
    const luaL_Reg methods[] = {{"length", lengthOf<V>}, {"normalized", normalized<V>}, {"dot", dot<V>}, {"distance", distance<V>}, {"lerp", blend<V>}, {nullptr, nullptr}};
    luaL_setfuncs(L, methods, 0);
    if constexpr (V::length() == 3) {
        lua_pushcfunction(L, cross);
        lua_setfield(L, -2, "cross");
    }
    lua_pushcclosure(L, index<V>, 1);
    lua_setfield(L, -2, "__index");
    lua_pushboolean(L, false); // what getmetatable() gives
    lua_setfield(L, -2, "__metatable");
    lua_pop(L, 1);
    lua_pushcfunction(L, construct<V>);
    lua_setfield(L, -2, kName<V>);
}

constexpr int kDeepest = 8;

void take(lua_State* L, std::size_t& room, std::size_t bytes) {
    if (bytes > room) luaL_error(L, "that is too much for the engine at once: at most %d MiB", int(State::of(L).limits().values >> 20));
    room -= bytes;
}

ScriptValue tableToValue(lua_State* L, int index, std::size_t& room, int depth) {
    if (depth >= kDeepest) luaL_error(L, "tables for the engine can only be %d levels deep", kDeepest);
    luaL_checkstack(L, 4, "too many tables in each other");
    index = lua_absindex(L, index);
    ScriptList list;
    std::map<std::string, ScriptValue> named;
    const lua_Unsigned length = lua_rawlen(L, index);
    for (lua_Unsigned i = 1; i <= length; ++i) {
        lua_rawgeti(L, index, lua_Integer(i));
        list.push_back(toValue(L, -1, room, depth + 1));
        lua_pop(L, 1);
    }
    lua_pushnil(L);
    while (lua_next(L, index) != 0) {
        if (lua_type(L, -2) == LUA_TSTRING) {
            take(L, room, sizeof(std::string) + lua_rawlen(L, -2));
            named.emplace(lua_tostring(L, -2), toValue(L, -1, room, depth + 1));
        } else if (!lua_isinteger(L, -2) || lua_Unsigned(lua_tointeger(L, -2)) - 1 >= length) luaL_error(L, "a table for the engine must be a list, or have only names");
        lua_pop(L, 1);
        if (!list.empty() && !named.empty()) luaL_error(L, "a table for the engine must be a list, or have only names");
    }
    if (named.empty()) return list;
    ScriptRecord record;
    for (auto& [name, value] : named) {
        record.names.push_back(name);
        record.values.push_back(std::move(value));
    }
    return record;
}

} // namespace

const glm::vec2* toVec2(lua_State* L, int index) { return get<glm::vec2>(L, index); }
const glm::vec3* toVec3(lua_State* L, int index) { return get<glm::vec3>(L, index); }
void pushVec2(lua_State* L, glm::vec2 v) { push(L, v); }
void pushVec3(lua_State* L, glm::vec3 v) { push(L, v); }

void addValueTypes(lua_State* L) {
    addType<glm::vec2>(L);
    addType<glm::vec3>(L);
}

void pushValue(lua_State* L, const ScriptValue& value) {
    luaL_checkstack(L, 4, "too many tables in each other");
    if (const bool* v = value.as<bool>()) return lua_pushboolean(L, *v);
    if (const double* v = value.as<double>()) { // whole numbers look better as such: "3" and not "3.0"
        if (*v == std::floor(*v) && std::abs(*v) < 1e15) return lua_pushinteger(L, lua_Integer(*v));
        return lua_pushnumber(L, *v);
    }
    if (const std::string* v = value.as<std::string>()) return void(lua_pushlstring(L, v->data(), v->size()));
    if (const glm::vec2* v = value.as<glm::vec2>()) return push(L, *v);
    if (const glm::vec3* v = value.as<glm::vec3>()) return push(L, *v);
    if (const play::ObjectId* v = value.as<play::ObjectId>()) return pushObject(L, *v);
    if (const ScriptList* v = value.as<ScriptList>()) {
        lua_createtable(L, int(v->size()), 0);
        for (std::size_t i = 0; i < v->size(); ++i) {
            pushValue(L, (*v)[i]);
            lua_rawseti(L, -2, lua_Integer(i + 1));
        }
        return;
    }
    if (const ScriptRecord* v = value.as<ScriptRecord>()) {
        lua_createtable(L, 0, int(v->names.size()));
        for (std::size_t i = 0; i < v->names.size(); ++i) {
            lua_pushlstring(L, v->names[i].data(), v->names[i].size());
            pushValue(L, v->values[i]);
            lua_rawset(L, -3);
        }
        return;
    }
    lua_pushnil(L);
}

ScriptValue toValue(lua_State* L, int index) {
    std::size_t room = State::of(L).limits().values;
    return toValue(L, index, room);
}

ScriptValue toValue(lua_State* L, int index, std::size_t& room, int depth) {
    take(L, room, sizeof(ScriptValue));
    switch (lua_type(L, index)) {
    case LUA_TNONE:
    case LUA_TNIL: return {};
    case LUA_TBOOLEAN: return lua_toboolean(L, index) != 0;
    case LUA_TNUMBER: return double(lua_tonumber(L, index));
    case LUA_TSTRING: {
        std::size_t size = 0;
        const char* const text = lua_tolstring(L, index, &size);
        take(L, room, size);
        return std::string(text, size);
    }
    case LUA_TTABLE: return tableToValue(L, index, room, depth);
    default: break;
    }
    if (const glm::vec2* v = toVec2(L, index)) return *v;
    if (const glm::vec3* v = toVec3(L, index)) return *v;
    if (const play::ObjectId* v = toObject(L, index)) return *v;
    luaL_error(L, "a %s cannot be given to the engine", luaL_typename(L, index));
    return {};
}

void pushProperty(lua_State* L, const PropertyValue& value) {
    const Uuid* object = std::get_if<Uuid>(&value);
    if (object && object->isNull()) lua_pushnil(L);
    else pushValue(L, ScriptValue::of(value));
}

std::optional<PropertyValue> toProperty(lua_State* L, int index, std::size_t type) {
    constexpr std::size_t kObject = 5;
    static_assert(std::is_same_v<std::variant_alternative_t<kObject, PropertyValue>, Uuid>);
    std::optional<PropertyValue> value;
    switch (lua_type(L, index)) {
    case LUA_TNIL: if (type == kObject) value = Uuid{}; break;
    case LUA_TBOOLEAN: value = lua_toboolean(L, index) != 0; break;
    case LUA_TNUMBER: value = double(lua_tonumber(L, index)); break;
    case LUA_TSTRING: value = std::string(lua_tostring(L, index)); break;
    case LUA_TUSERDATA:
        if (const glm::vec2* v2 = toVec2(L, index)) value = *v2;
        else if (const glm::vec3* v3 = toVec3(L, index)) value = *v3;
        else if (const play::ObjectId* id = toObject(L, index)) value = *id;
        break;
    default: break;
    }
    return value && value->index() == type ? value : std::nullopt;
}

} // namespace vx::script::lua
