#include "script_lua/lua_script.h"
#include "script_lua/state.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <format>
#include <utility>

namespace vx::script::lua {

State::State(ApiContext* context, ScriptSource source, const ScriptLimits& limits, uint64_t seed)
    : context_(context), source_(std::move(source)), limits_(limits) {
    L_ = lua_newstate(allocate, this);
    if (!L_) throw ScriptError("Lua cannot be started: there is not enough memory");
    *static_cast<State**>(lua_getextraspace(L_)) = this; // threads get a copy
    lua_sethook(L_, onCount, LUA_MASKCOUNT, 1000);
    protect([&](lua_State* L) {
        lua_newtable(L); // what every file finds. Nothing in it changes: each file gets a copy
        addLibraries(L, seed);
        addValueTypes(L);
        addApi(L);
        addPropertyHelpers(L);
        lua_setfield(L, LUA_REGISTRYINDEX, "vx.shared");
        lua_newtable(L); // what require() has given
        lua_setfield(L, LUA_REGISTRYINDEX, "vx.modules");
    });
}

State::~State() {
    if (L_) lua_close(L_);
}

ApiContext& State::context(lua_State* L, const char* what) {
    if (!context_ || loading_ > 0) luaL_error(L, "%s can only be used inside of functions, such as start(self)", what);
    return *context_;
}

namespace {
void copyTable(lua_State* L, int from) { // onto the top; tables of functions, too
    from = lua_absindex(L, from);
    lua_newtable(L);
    lua_pushnil(L);
    while (lua_next(L, from) != 0) {
        const bool isPlainTable = lua_istable(L, -1) && !lua_getmetatable(L, -1);
        if (lua_istable(L, -2) && !isPlainTable) lua_pop(L, 1); // the metatable
        if (isPlainTable) {
            copyTable(L, -1);
            lua_remove(L, -2);
        }
        lua_pushvalue(L, -2);
        lua_insert(L, -2);
        lua_rawset(L, -4);
    }
}
struct Counted {
    explicit Counted(int& value) : value_(value) { ++value_; }
    ~Counted() { --value_; }
    int& value_;
};
} // namespace

void State::runFile(lua_State* L, const std::string& path, const std::string& text) {
    const Counted loading(loading_);
    luaL_checkstack(L, 20, "too many files that need each other");
    if (luaL_loadbufferx(L, text.data(), text.size(), ("@" + path).c_str(), "t") != LUA_OK) { // only text
        // "door.lua:5: ..." Nothing is running that would say where it is.
        std::string message = luaL_tolstring(L, -1, nullptr);
        unreadableFile_ = path;
        unreadableLine_ = 0;
        const std::size_t end = message.find(": "), colon = message.rfind(':', end == std::string::npos ? 0 : end - 1);
        if (end != std::string::npos && colon != std::string::npos && colon < end && message.find_first_not_of("0123456789", colon + 1) == end) {
            unreadableLine_ = std::atoi(message.c_str() + colon + 1);
            message.erase(0, end + 2);
        }
        lua_pushlstring(L, message.data(), message.size());
        lua_error(L);
    }
    lua_getfield(L, LUA_REGISTRYINDEX, "vx.shared");
    copyTable(L, -1); // the environment
    lua_remove(L, -2);
    lua_pushvalue(L, -1);
    lua_setfield(L, -2, "_G");
    lua_pushvalue(L, -1);
    lua_setupvalue(L, -3, 1); // of a file, the only one is _ENV
    lua_insert(L, -2);
    lua_call(L, 0, 1);
}

int State::require(lua_State* L) {
    std::string name = luaL_checkstring(L, 1);
    const bool isPlain = !name.empty() && name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-./") == std::string::npos &&
                         name.find("..") == std::string::npos && name.front() != '/' && name.front() != '.';
    if (!isPlain) return luaL_error(L, "require needs the name of a file in the scripts folder, such as \"tools\" or \"doors.hinge\"");
    if (name.ends_with(".lua")) name.erase(name.size() - 4);
    std::replace(name.begin(), name.end(), '.', '/');
    const std::string path = name + ".lua";

    lua_getfield(L, LUA_REGISTRYINDEX, "vx.modules");
    if (lua_getfield(L, -1, path.c_str()) != LUA_TNIL) return 1;
    lua_pop(L, 1);
    if (!requiring_.insert(path).second) return luaL_error(L, "%s needs itself, directly or through other files", path.c_str());
    struct Done {
        std::set<std::string>& all;
        const std::string& path;
        ~Done() { all.erase(path); }
    } const done{requiring_, path};
    const std::optional<std::string> text = source_(path);
    if (!text) return luaL_error(L, "there is no file %s in the scripts folder", path.c_str());
    runFile(L, path, *text);
    if (lua_isnil(L, -1)) { // like Lua's own
        lua_pop(L, 1);
        lua_pushboolean(L, 1);
    }
    lua_pushvalue(L, -1);
    lua_setfield(L, -4, path.c_str());
    return 1;
}

namespace {

class Instance final : public ScriptInstance {
public:
    Instance(State& state, const std::array<int, kEventCount>& functions, play::ObjectId object, std::span<const ScriptProperty> properties)
        : state_(state), functions_(functions) {
        state_.protect([&](lua_State* L) {
            lua_newtable(L);
            pushObject(L, object);
            lua_setfield(L, -2, "object");
            for (const ScriptProperty& property : properties) {
                pushProperty(L, property.value);
                lua_setfield(L, -2, property.name.c_str());
            }
            self_ = luaL_ref(L, LUA_REGISTRYINDEX);
        });
    }
    ~Instance() override {
        state_.release(self_);
    }

    void call(Event event, std::span<const ScriptValue> arguments) override {
        state_.protect([&](lua_State* L) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, functions_[std::size_t(event)]);
            lua_rawgeti(L, LUA_REGISTRYINDEX, self_);
            for (const ScriptValue& argument : arguments) pushValue(L, argument);
            lua_call(L, 1 + int(arguments.size()), 0);
        });
    }
    std::optional<PropertyValue> property(const PropertyInfo& info) override {
        std::optional<PropertyValue> value;
        state_.protect([&](lua_State* L) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, self_);
            lua_pushlstring(L, info.name.data(), info.name.size());
            lua_rawget(L, -2);
            value = toProperty(L, -1, info.value.index());
        });
        return value;
    }
    void setProperty(const std::string& name, const PropertyValue& value) override {
        state_.protect([&](lua_State* L) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, self_);
            lua_pushlstring(L, name.data(), name.size());
            pushProperty(L, value);
            lua_rawset(L, -3);
        });
    }

private:
    State& state_;
    const std::array<int, kEventCount>& functions_;
    int self_ = LUA_NOREF;
};

class Program final : public ScriptProgram {
public:
    Program(State& state, const std::string& path, const std::string& text) : state_(state) {
        functions_.fill(LUA_NOREF);
        state_.protect([&](lua_State* L) {
            state_.runFile(L, path, text);
            lua_pop(L, 1); // what it gives
            for (std::size_t i = 0; i < kEventCount; ++i) {
                const std::string_view name = eventInfo(Event(i)).name;
                lua_pushlstring(L, name.data(), name.size());
                const int type = lua_rawget(L, -2);
                if (type != LUA_TNIL && type != LUA_TFUNCTION) luaL_error(L, "%s must be a function", eventInfo(Event(i)).name.data());
                if (type == LUA_TFUNCTION) functions_[i] = luaL_ref(L, LUA_REGISTRYINDEX);
                else lua_pop(L, 1);
            }
            lua_pushliteral(L, "properties");
            lua_rawget(L, -2);
            properties_ = readProperties(L, text);
        });
    }
    ~Program() override {
        for (const int function : functions_) state_.release(function);
    }

    const std::vector<PropertyInfo>& properties() const override { return properties_; }
    bool handles(Event event) const override { return functions_[std::size_t(event)] != LUA_NOREF; }
    std::unique_ptr<ScriptInstance> create(play::ObjectId self, std::span<const ScriptProperty> properties) override {
        return std::make_unique<Instance>(state_, functions_, self, properties);
    }

private:
    State& state_;
    std::array<int, kEventCount> functions_{};
    std::vector<PropertyInfo> properties_;
};

class Language final : public ScriptLanguage {
public:
    Language(ApiContext* context, ScriptSource source, const ScriptLimits& limits, uint64_t seed) : state_(context, std::move(source), limits, seed) {}
    std::unique_ptr<ScriptProgram> load(const std::string& path, const std::string& text) override { return std::make_unique<Program>(state_, path, text); }

private:
    State state_;
};

} // namespace
} // namespace vx::script::lua

namespace vx::script {

LanguageInfo luaLanguage() {
    return {".lua", [](ApiContext* context, ScriptSource source, const ScriptLimits& limits, uint64_t seed) -> std::unique_ptr<ScriptLanguage> {
                return std::make_unique<lua::Language>(context, std::move(source), limits, seed);
            }};
}

} // namespace vx::script
