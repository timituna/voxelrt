// Internal to vx_script_lua: the Lua state of one play session, and what keeps scripts within their limits.
#pragma once

#include "script/fields.h"
#include "script/host.h"
#include "script/language.h"

#include <chrono>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <vector>

#include <lua.h>

#include <lauxlib.h>
#include <lualib.h>

namespace vx::script::lua {

class State {
public:
    State(ApiContext* context, ScriptSource source, const ScriptLimits& limits, uint64_t seed);
    ~State();
    State(const State&) = delete;
    State& operator=(const State&) = delete;

    static State& of(lua_State* L) { return **static_cast<State**>(lua_getextraspace(L)); }

    // Every way into Lua: runs `body(L)` with the time and memory limits, and throws a ScriptError for Lua errors. The
    // body must not throw anything itself: it uses luaL_error().
    template <class F> void protect(F&& body) {
        enter([](lua_State* L) -> int {
            (*static_cast<std::remove_reference_t<F>*>(lua_touserdata(L, 1)))(L);
            return 0;
        }, &body);
    }

    void release(int reference) { luaL_unref(L_, LUA_REGISTRYINDEX, reference); } // needs no memory

    // For API functions. An error if the script is only being loaded.
    ApiContext& context(lua_State* L, const char* what);
    ApiContext* contextOrNull() { return context_; }

    // Runs a file with an environment of its own, and leaves that environment and the result on the stack.
    void runFile(lua_State* L, const std::string& path, const std::string& text);
    int require(lua_State* L); // the Lua function

    static constexpr std::size_t kOften = 1000; // so much work, and it looks at the clock
    bool isOvertime(std::size_t work); // `work`: roughly how many instructions it was since the last time
    bool mustStop() const { return mustStop_; }
    void checkTime(lua_State* L, std::size_t work);
    const ScriptLimits& limits() const { return limits_; }

private:
    void enter(lua_CFunction function, void* body);
    static void* allocate(void* self, void* block, std::size_t before, std::size_t after);
    static void onCount(lua_State* L, lua_Debug*);
    static int onError(lua_State* L);

    lua_State* L_ = nullptr;
    ApiContext* context_;
    ScriptSource source_;
    ScriptLimits limits_;
    std::size_t memory_ = 0;
    std::chrono::steady_clock::time_point lastLook_{};
    double seconds_ = 0.0; // that this call has taken
    std::size_t work_ = 0; // since the last look at the clock
    bool mustStop_ = false; // the time is over: nothing may catch the error
    int loading_ = 0;       // files that are being run for the first time
    std::set<std::string> requiring_; // to find circles
    std::string errorFile_;
    int errorLine_ = 0;
    std::string unreadableFile_; // likewise, when the text of a file is not Lua
    int unreadableLine_ = 0;
};

// ---- values.cpp -----------------------------------------------------------------------------------
void pushValue(lua_State* L, const ScriptValue& value);
// An error for what the engine cannot use, and if it needs more than `room` bytes, which then has less. One text can be
// in a table many times, so what is small in Lua can be very large outside of it.
ScriptValue toValue(lua_State* L, int index, std::size_t& room, int depth = 0);
ScriptValue toValue(lua_State* L, int index); // with as much room as one call has
void pushVec2(lua_State* L, glm::vec2 v);
void pushVec3(lua_State* L, glm::vec3 v);
const glm::vec2* toVec2(lua_State* L, int index); // nullptr: it is something else
const glm::vec3* toVec3(lua_State* L, int index);
void addValueTypes(lua_State* L); // metatables, and vec2() and vec3() in the table on top

// ---- libraries.cpp --------------------------------------------------------------------------------
void addLibraries(lua_State* L, uint64_t seed); // what scripts can use of Lua's own, into the table on top
void addApi(lua_State* L);                      // likewise, everything from api() and components()
void pushObject(lua_State* L, play::ObjectId object); // the same object is always the same value
const play::ObjectId* toObject(lua_State* L, int index); // also for a part, such as object.character
void addPropertyHelpers(lua_State* L);

// What the global `properties` of a file says. The table with it is on top. Lua errors for impossible ones.
std::vector<PropertyInfo> readProperties(lua_State* L, const std::string& text);
void pushProperty(lua_State* L, const PropertyValue& value);
std::optional<PropertyValue> toProperty(lua_State* L, int index, std::size_t type); // PropertyValue index

} // namespace vx::script::lua
