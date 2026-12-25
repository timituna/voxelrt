// What scripts find when they start: the safe part of Lua's own functions, and the functions of the engine, made from
// api() and components().
#include "script_lua/state.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <format>
#include <new>

namespace vx::script::lua {
namespace {

constexpr const char* kObject = "object";
constexpr const char* kPart = "part"; // object.character
constexpr const char* kPropertyKind = "property"; // the metatable
constexpr std::string_view kPropertyKinds[] = {"number", "object", "color"};
constexpr const char* kObjectCache = "vx.objects";

// Runs engine code and turns what it throws into a Lua error, with the line of the script in front.
template <class F> int guarded(lua_State* L, F&& body) {
    std::string problem;
    try {
        return body();
    } catch (const ScriptError& error) {
        problem = error.what();
    }
    return luaL_error(L, "%s", problem.c_str());
}

// ---- Lua's own functions, where ours differ ----------------------------------------------------------

int finishCall(lua_State* L, int status, lua_KContext extra) {
    if (status == LUA_OK || status == LUA_YIELD) return lua_gettop(L) - int(extra);
    if (State::of(L).mustStop()) return lua_error(L); // nothing catches that
    lua_pushboolean(L, 0);
    lua_pushvalue(L, -2);
    return 2;
}
int protectedCall(lua_State* L) {
    luaL_checkany(L, 1);
    lua_pushboolean(L, 1);
    lua_insert(L, 1);
    return finishCall(L, lua_pcallk(L, lua_gettop(L) - 2, LUA_MULTRET, 0, 0, finishCall), 0);
}
int handleError(lua_State* L) { // upvalue: the script's own handler
    // When the time is over, this is called while Lua does not look at the clock. The handler could run forever.
    if (State::of(L).mustStop()) return 1;
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, 1, 1);
    return 1;
}
int protectedCallWithHandler(lua_State* L) {
    const int count = lua_gettop(L);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_pushvalue(L, 2);
    lua_pushcclosure(L, handleError, 1);
    lua_replace(L, 2);
    lua_pushboolean(L, 1);
    lua_pushvalue(L, 1);
    lua_rotate(L, 3, 2);
    return finishCall(L, lua_pcallk(L, count - 2, LUA_MULTRET, 2, 2, finishCall), 2);
}
int resume(lua_State* L) { // upvalue: Lua's own
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
    if (State::of(L).mustStop()) return luaL_error(L, "out of time");
    return lua_gettop(L);
}
int setMetatable(lua_State* L) { // upvalue: Lua's own
    if (lua_type(L, 2) == LUA_TTABLE) {
        lua_pushliteral(L, "__gc");
        if (lua_rawget(L, 2) != LUA_TNIL) return luaL_error(L, "__gc is not available"); // it would run at any time
        lua_pop(L, 1);
    }
    lua_settop(L, 2);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, 2, 1);
    return 1;
}
int print(lua_State* L) {
    constexpr std::size_t kEnough = 8000; // the console shows less
    std::string text;
    for (int i = 1, count = lua_gettop(L); i <= count && text.size() < kEnough; ++i) {
        std::size_t size = 0;
        const char* const part = luaL_tolstring(L, i, &size);
        text.append(i > 1 ? "  " : "").append(part, std::min(size, kEnough));
        lua_pop(L, 1);
    }
    if (ApiContext* context = State::of(L).contextOrNull()) context->host.print(ConsoleLine::Kind::Info, text);
    return 0;
}
int require(lua_State* L) { return State::of(L).require(L); }

// ---- the engine -----------------------------------------------------------------------------------------

struct Part {
    play::ObjectId object;
    const ComponentInfo* component;
};

const ApiEntry& entryAt(lua_State* L, int upvalue) {
    return *static_cast<const ApiEntry*>(lua_touserdata(L, lua_upvalueindex(upvalue)));
}

int callEntry(lua_State* L) { // upvalue: the entry
    const ApiEntry& entry = entryAt(L, 1);
    ApiContext& context = State::of(L).context(L, entry.area.data());
    const int results = guarded(L, [&] {
        const int count = lua_gettop(L);
        std::size_t room = State::of(L).limits().values;
        ScriptValue few[6]; // without memory of their own, for most calls
        std::vector<ScriptValue> many;
        if (count > int(std::size(few))) many.resize(std::size_t(count));
        ScriptValue* const arguments = many.empty() ? few : many.data();
        for (int i = 0; i < count; ++i) arguments[i] = toValue(L, i + 1, room);
        pushValue(L, call(entry, context, {arguments, std::size_t(count)}));
        return 1;
    });
    State::of(L).checkTime(L, State::kOften); // for Lua it was one instruction, but it can take long
    return results;
}

// The members of an area, or of objects or their parts: functions, or pointers to the entries of values.
void pushMembers(lua_State* L, std::string_view area, bool ofObjects) {
    lua_newtable(L);
    for (const ApiEntry& entry : api()) {
        if (entry.area != area || entry.isOfObject() != ofObjects) continue;
        lua_pushlstring(L, entry.name.data(), entry.name.size());
        lua_pushlightuserdata(L, const_cast<ApiEntry*>(&entry));
        if (entry.kind == ApiKind::Function || entry.kind == ApiKind::Method) lua_pushcclosure(L, callEntry, 1);
        lua_rawset(L, -3);
    }
}

std::string_view keyAt(lua_State* L, int index) {
    std::size_t size = 0;
    const char* const text = lua_type(L, index) == LUA_TSTRING ? lua_tolstring(L, index, &size) : "?";
    return {text, size};
}

int readObject(lua_State* L) { // upvalue: the members
    lua_pushvalue(L, 2);
    const int type = lua_rawget(L, lua_upvalueindex(1));
    if (type == LUA_TFUNCTION) return 1;
    const play::ObjectId object = *toObject(L, 1);
    ApiContext& context = State::of(L).context(L, kObject);
    return guarded(L, [&] {
        if (type == LUA_TLIGHTUSERDATA) {
            pushValue(L, read(*static_cast<const ApiEntry*>(lua_touserdata(L, -1)), context, &object));
            return 1;
        }
        const std::string_view key = keyAt(L, 2);
        const ComponentInfo* const component = findComponent(key);
        if (!component) throw ScriptError(std::format("objects have no \"{}\"", key));
        const Entity entity = context.play.find(object);
        if (entity == entt::null) throw ScriptError(std::format("object.{}: the object does not exist any more", key));
        if (!hasComponent(context.play.registry(), entity, component->type)) return 0; // so that a script can ask for it
        new (lua_newuserdatauv(L, sizeof(Part), 0)) Part{object, component};
        luaL_setmetatable(L, kPart);
        return 1;
    });
}
int writeObject(lua_State* L) { // upvalue: the members
    const play::ObjectId object = *toObject(L, 1);
    lua_pushvalue(L, 2);
    const int type = lua_rawget(L, lua_upvalueindex(1));
    ApiContext& context = State::of(L).context(L, kObject);
    return guarded(L, [&] {
        const std::string_view key = keyAt(L, 2);
        if (type != LUA_TLIGHTUSERDATA) throw ScriptError(std::format("object.{} cannot be changed. Keep your own values in self", key));
        write(*static_cast<const ApiEntry*>(lua_touserdata(L, -1)), context, &object, toValue(L, 3));
        return 0;
    });
}
int objectText(lua_State* L) {
    const play::ObjectId* object = toObject(L, 1);
    ApiContext* const context = State::of(L).contextOrNull();
    const Entity entity = object && context ? context->play.find(*object) : Entity{entt::null};
    if (entity == entt::null) lua_pushliteral(L, "object (removed)");
    else lua_pushfstring(L, "object \"%s\"", nameOf(context->play.registry(), entity).c_str());
    return 1;
}
int objectsAreEqual(lua_State* L) {
    const play::ObjectId *a = toObject(L, 1), *b = toObject(L, 2);
    lua_pushboolean(L, a && b && *a == *b);
    return 1;
}

const Part& partAt(lua_State* L, int index) {
    return *static_cast<const Part*>(luaL_checkudata(L, index, kPart));
}
int readPart(lua_State* L) { // upvalue: the members of all kinds of parts, by name
    const Part& part = partAt(L, 1);
    lua_pushlstring(L, part.component->name.data(), part.component->name.size());
    lua_rawget(L, lua_upvalueindex(1));
    lua_pushvalue(L, 2);
    const int type = lua_rawget(L, -2);
    if (type == LUA_TFUNCTION) return 1;
    ApiContext& context = State::of(L).context(L, kObject);
    return guarded(L, [&] {
        if (type == LUA_TLIGHTUSERDATA) {
            pushValue(L, read(*static_cast<const ApiEntry*>(lua_touserdata(L, -1)), context, &part.object));
            return 1;
        }
        const Entity entity = context.play.find(part.object);
        if (entity == entt::null) throw ScriptError(std::format("{}: the object does not exist any more", part.component->name));
        pushValue(L, readField(context.play.world(), entity, *part.component, keyAt(L, 2)));
        return 1;
    });
}
int writePart(lua_State* L) { // likewise
    const Part& part = partAt(L, 1);
    lua_pushlstring(L, part.component->name.data(), part.component->name.size());
    lua_rawget(L, lua_upvalueindex(1));
    lua_pushvalue(L, 2);
    const int type = lua_rawget(L, -2);
    ApiContext& context = State::of(L).context(L, kObject);
    return guarded(L, [&] {
        const std::string_view key = keyAt(L, 2);
        if (type == LUA_TFUNCTION) throw ScriptError(std::format("{}.{} cannot be changed", part.component->name, key));
        if (type == LUA_TLIGHTUSERDATA) {
            write(*static_cast<const ApiEntry*>(lua_touserdata(L, -1)), context, &part.object, toValue(L, 3));
            return 0;
        }
        const Entity entity = context.play.find(part.object);
        if (entity == entt::null) throw ScriptError(std::format("{}: the object does not exist any more", part.component->name));
        writeField(context.play.world(), entity, *part.component, key, toValue(L, 3));
        return 0;
    });
}

bool isGraphics(lua_State* L) { // upvalue 2: the name of the area
    return std::strcmp(lua_tostring(L, lua_upvalueindex(2)), "graphics") == 0;
}
int readArea(lua_State* L) { // upvalues: the members, the name
    lua_pushvalue(L, 2);
    const int type = lua_rawget(L, lua_upvalueindex(1));
    if (type == LUA_TFUNCTION) return 1;
    const char* const area = lua_tostring(L, lua_upvalueindex(2));
    ApiContext& context = State::of(L).context(L, area);
    return guarded(L, [&] {
        if (type == LUA_TLIGHTUSERDATA) pushValue(L, read(*static_cast<const ApiEntry*>(lua_touserdata(L, -1)), context));
        else if (isGraphics(L)) pushValue(L, readGraphics(context.host.graphics(), keyAt(L, 2)));
        else throw ScriptError(std::format("{} has no \"{}\"", area, keyAt(L, 2)));
        return 1;
    });
}
int writeArea(lua_State* L) { // likewise
    lua_pushvalue(L, 2);
    const int type = lua_rawget(L, lua_upvalueindex(1));
    const char* const area = lua_tostring(L, lua_upvalueindex(2));
    ApiContext& context = State::of(L).context(L, area);
    return guarded(L, [&] {
        if (type == LUA_TLIGHTUSERDATA) write(*static_cast<const ApiEntry*>(lua_touserdata(L, -1)), context, nullptr, toValue(L, 3));
        else if (type == LUA_TNIL && isGraphics(L)) writeGraphics(context.host.graphics(), keyAt(L, 2), toValue(L, 3));
        else throw ScriptError(std::format("{}.{} cannot be changed", area, keyAt(L, 2)));
        return 0;
    });
}

void setClosed(lua_State* L) { // the metatable on top: scripts cannot get at it
    lua_pushboolean(L, false);
    lua_setfield(L, -2, "__metatable");
}
void setFunction(lua_State* L, const char* name, lua_CFunction function, int members) { // of the table on top
    lua_pushvalue(L, members);
    lua_pushcclosure(L, function, 1);
    lua_setfield(L, -2, name);
}

// ---- properties -------------------------------------------------------------------------------------------

int makeProperty(lua_State* L) { // upvalue: the kind. property.number(30, { min = 0, max = 360 })
    const char* const kind = lua_tostring(L, lua_upvalueindex(1));
    lua_settop(L, 2);
    lua_newtable(L);
    lua_pushvalue(L, 1);
    lua_setfield(L, -2, "value");
    lua_pushstring(L, kind);
    lua_setfield(L, -2, "kind");
    if (std::strcmp(kind, "number") == 0) {
        luaL_checknumber(L, 1);
        for (const char* const limit : {"min", "max"}) {
            if (!lua_istable(L, 2)) break;
            lua_getfield(L, 2, limit);
            if (!lua_isnil(L, -1) && !lua_isnumber(L, -1)) return luaL_error(L, "property.number: %s must be a number", limit);
            lua_setfield(L, 3, limit);
        }
    } else if (std::strcmp(kind, "color") == 0) {
        if (!lua_isnoneornil(L, 1) && !toVec3(L, 1)) return luaL_error(L, "property.color needs a vec3 with red, green and blue");
    }
    luaL_setmetatable(L, kPropertyKind);
    return 1;
}

PropertyInfo propertyAt(lua_State* L, const std::string& name) { // the value on top
    const int at = lua_gettop(L);
    PropertyInfo info{.name = name, .value = {}, .min = {}, .max = {}};
    bool isHelper = false;
    if (lua_istable(L, at) && lua_getmetatable(L, at)) {
        luaL_getmetatable(L, kPropertyKind);
        isHelper = lua_rawequal(L, -1, -2) != 0;
        lua_settop(L, at);
    }
    std::string kind;
    int value = at;
    if (isHelper) {
        lua_getfield(L, at, "kind");
        if (lua_type(L, -1) == LUA_TSTRING) kind = lua_tostring(L, -1);
        if (std::find(std::begin(kPropertyKinds), std::end(kPropertyKinds), kind) == std::end(kPropertyKinds))
            luaL_error(L, "the kind of the property \"%s\" was changed. Use property.number, property.object or property.color", name.c_str());
        lua_getfield(L, at, "value");
        value = lua_gettop(L);
        for (const auto& [limit, target] : {std::pair{"min", &info.min}, std::pair{"max", &info.max}})
            if (lua_getfield(L, at, limit) == LUA_TNUMBER) *target = lua_tonumber(L, -1);
    }
    std::optional<PropertyValue> read;
    if (kind == "object") read = Uuid{};
    else if (kind == "color") {
        const glm::vec3* color = toVec3(L, value);
        read = color ? *color : glm::vec3(1.0f);
        info.isColor = true;
    } else {
        constexpr std::size_t kPlainTypes = std::variant_size_v<PropertyValue> - 1; // without objects
        for (std::size_t type = 0; !read && type < kPlainTypes; ++type) read = toProperty(L, value, type);
    }
    if (!read) luaL_error(L, "the property \"%s\" must be a number, true or false, a text, a vec2 or a vec3. For an object, use property.object()", name.c_str());
    info.value = *std::move(read);
    lua_settop(L, at);
    return info;
}

} // namespace

const play::ObjectId* toObject(lua_State* L, int index) {
    if (const void* object = luaL_testudata(L, index, kObject)) return static_cast<const play::ObjectId*>(object);
    if (const void* part = luaL_testudata(L, index, kPart)) return &static_cast<const Part*>(part)->object;
    return nullptr;
}

void pushObject(lua_State* L, play::ObjectId object) {
    // From the table of those that are in use, so that objects can be keys of tables.
    luaL_getsubtable(L, LUA_REGISTRYINDEX, kObjectCache);
    lua_pushlstring(L, reinterpret_cast<const char*>(&object), sizeof(object));
    lua_pushvalue(L, -1);
    if (lua_rawget(L, -3) == LUA_TNIL) {
        lua_pop(L, 1);
        new (lua_newuserdatauv(L, sizeof(play::ObjectId), 0)) play::ObjectId(object);
        luaL_setmetatable(L, kObject);
        lua_pushvalue(L, -2);
        lua_pushvalue(L, -2);
        lua_rawset(L, -5);
    }
    lua_replace(L, -3);
    lua_pop(L, 1);
}

void addLibraries(lua_State* L, uint64_t seed) {
    const int target = lua_gettop(L);
    const luaL_Reg libraries[] = {{LUA_GNAME, luaopen_base}, {LUA_COLIBNAME, luaopen_coroutine}, {LUA_TABLIBNAME, luaopen_table},
                                  {LUA_STRLIBNAME, luaopen_string}, {LUA_MATHLIBNAME, luaopen_math}, {LUA_UTF8LIBNAME, luaopen_utf8}};
    for (const luaL_Reg& library : libraries) {
        luaL_requiref(L, library.name, library.func, 0);
        if (library.func == luaopen_base) {
            // Not collectgarbage, dofile, load, loadfile, warn: files, compiled code, and what belongs to all scripts.
            for (const char* const name : {"assert", "error", "getmetatable", "ipairs", "next", "pairs", "rawequal", "rawget", "rawlen", "rawset", "select", "tonumber", "tostring", "type", "_VERSION"}) {
                lua_getfield(L, -1, name);
                lua_setfield(L, target, name);
            }
            lua_getfield(L, -1, "setmetatable");
            lua_pushcclosure(L, setMetatable, 1);
            lua_setfield(L, target, "setmetatable");
            lua_pop(L, 1);
            continue;
        }
        if (library.func == luaopen_coroutine) {
            lua_getfield(L, -1, "resume");
            lua_pushcclosure(L, resume, 1);
            lua_setfield(L, -2, "resume");
        } else if (library.func == luaopen_math) { // the same numbers in every run with the same seed
            lua_getfield(L, -1, "randomseed");
            lua_pushinteger(L, lua_Integer(seed));
            lua_call(L, 1, 0);
        }
        lua_setfield(L, target, library.name);
    }
    lua_pushliteral(L, ""); // the metatable that all texts share
    lua_getmetatable(L, -1);
    setClosed(L);
    lua_pop(L, 2);
    const luaL_Reg own[] = {{"pcall", protectedCall}, {"xpcall", protectedCallWithHandler}, {"print", print}, {"require", require}, {nullptr, nullptr}};
    luaL_setfuncs(L, own, 0);
}

void addApi(lua_State* L) {
    const int target = lua_gettop(L);
    // The table for pushObject() forgets objects that no script has any more.
    luaL_getsubtable(L, LUA_REGISTRYINDEX, kObjectCache);
    lua_newtable(L);
    lua_pushliteral(L, "v");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_pop(L, 1);

    pushMembers(L, kObject, true);
    const int members = lua_gettop(L);
    luaL_newmetatable(L, kObject);
    setFunction(L, "__index", readObject, members);
    setFunction(L, "__newindex", writeObject, members);
    const luaL_Reg events[] = {{"__eq", objectsAreEqual}, {"__tostring", objectText}, {nullptr, nullptr}};
    luaL_setfuncs(L, events, 0);
    setClosed(L);
    lua_settop(L, target);

    lua_newtable(L); // the members of all kinds of parts
    for (const ComponentInfo& component : components()) {
        lua_pushlstring(L, component.name.data(), component.name.size());
        pushMembers(L, component.name, true);
        lua_rawset(L, -3);
    }
    luaL_newmetatable(L, kPart);
    setFunction(L, "__index", readPart, members);
    setFunction(L, "__newindex", writePart, members);
    setClosed(L);
    lua_settop(L, target);

    for (const ApiArea& area : apiAreas()) {
        if (area.name == kObject) continue;
        lua_newtable(L);
        lua_newtable(L);
        for (const auto& [event, function] : {luaL_Reg{"__index", readArea}, luaL_Reg{"__newindex", writeArea}}) {
            pushMembers(L, area.name, false);
            lua_pushlstring(L, area.name.data(), area.name.size());
            lua_pushcclosure(L, function, 2);
            lua_setfield(L, -2, event);
        }
        setClosed(L);
        lua_setmetatable(L, -2);
        lua_setfield(L, target, std::string(area.name).c_str());
    }
}

void addPropertyHelpers(lua_State* L) {
    luaL_newmetatable(L, kPropertyKind);
    lua_pop(L, 1);
    lua_newtable(L);
    for (const std::string_view kind : kPropertyKinds) {
        lua_pushlstring(L, kind.data(), kind.size());
        lua_pushcclosure(L, makeProperty, 1);
        lua_setfield(L, -2, kind.data());
    }
    lua_setfield(L, -2, "property");
}

std::vector<PropertyInfo> readProperties(lua_State* L, const std::string& text) {
    std::vector<PropertyInfo> all;
    if (lua_isnil(L, -1)) return all;
    if (!lua_istable(L, -1)) luaL_error(L, "properties must be a table");
    lua_pushnil(L);
    while (lua_next(L, -2) != 0) {
        if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "every property needs a name: properties = { speed = 30 }");
        const std::string name = lua_tostring(L, -2);
        if (name == "object") luaL_error(L, "a property cannot be named \"object\": self.object is the object itself");
        all.push_back(propertyAt(L, name));
        lua_pop(L, 1);
    }
    // A Lua table has no order. People expect the one in which they wrote them.
    const std::size_t start = text.find("properties");
    const auto place = [&](const std::string& name) {
        for (std::size_t at = text.find(name, start); at != std::string::npos; at = text.find(name, at + 1)) {
            const auto isPart = [&](std::size_t i) { return i < text.size() && (std::isalnum(static_cast<unsigned char>(text[i])) || text[i] == '_'); };
            std::size_t after = at + name.size();
            if (isPart(at - 1) || isPart(after)) continue;
            while (after < text.size() && std::isspace(static_cast<unsigned char>(text[after]))) ++after;
            if (after < text.size() && text[after] == '=') return at;
        }
        return std::string::npos;
    };
    std::vector<std::pair<std::size_t, PropertyInfo>> ordered;
    for (PropertyInfo& info : all) ordered.emplace_back(place(info.name), std::move(info));
    std::sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first < b.first : a.second.name < b.second.name; });
    all.clear();
    for (auto& [at, info] : ordered) all.push_back(std::move(info));
    return all;
}

} // namespace vx::script::lua
