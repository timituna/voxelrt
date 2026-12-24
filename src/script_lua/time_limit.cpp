#include "script_lua/time_limit.h"

#include "script_lua/state.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <utility>

namespace vx::script::lua {
namespace {
thread_local State* current = nullptr; // the library functions do not say whose they are

struct Entered {
    explicit Entered(State* state) : before(std::exchange(current, state)) {}
    ~Entered() { current = before; }
    State* before;
};
} // namespace

// The system may give the processor to another program for a while, and that is not the fault of the script. So a
// long pause between two looks at the clock counts only as a part of the limit.
bool State::isOvertime(std::size_t work) {
    constexpr std::size_t kOften = 1000;
    if (mustStop_ || (work_ += work) < kOften) return mustStop_;
    work_ = 0;
    const auto now = std::chrono::steady_clock::now();
    seconds_ += std::min(std::chrono::duration<double>(now - lastLook_).count(), limits_.seconds / 5.0);
    lastLook_ = now;
    mustStop_ = seconds_ > limits_.seconds;
    return mustStop_;
}

void State::checkTime(lua_State* L, std::size_t work) {
    if (isOvertime(work)) luaL_error(L, "out of time"); // enter() says it in better words
}

void State::onCount(lua_State* L, lua_Debug*) {
    of(L).checkTime(L, 1000);
}

void* State::allocate(void* self, void* block, std::size_t before, std::size_t after) {
    State& state = *static_cast<State*>(self);
    if (!block) before = 0; // then it says what the memory is for
    if (after == 0) {
        std::free(block);
        state.memory_ -= before;
        return nullptr;
    }
    constexpr std::size_t kLarge = 64 << 10; // takes noticeable time to fill
    if (after > before) {
        if (state.memory_ - before + after > state.limits_.memory) return nullptr;
        if (after >= kLarge && current == &state && state.isOvertime(after / 8)) return nullptr;
    }
    void* const moved = std::realloc(block, after);
    if (moved) state.memory_ += after - before;
    return moved;
}

// Lua calls this where the error happens, so the stack still says where that is.
int State::onError(lua_State* L) {
    State& state = of(L);
    std::string message = luaL_tolstring(L, 1, nullptr);
    lua_pop(L, 1);
    state.errorFile_.clear();
    state.errorLine_ = 0;
    if (!state.unreadableFile_.empty()) {
        state.errorFile_ = std::exchange(state.unreadableFile_, {});
        state.errorLine_ = state.unreadableLine_;
        lua_pushlstring(L, message.data(), message.size());
        return 1;
    }
    lua_Debug at{};
    for (int level = 1; lua_getstack(L, level, &at); ++level) {
        lua_getinfo(L, "Sl", &at);
        if (at.currentline <= 0) continue; // not a Lua function
        const std::string prefix = std::format("{}:{}: ", at.short_src, at.currentline);
        const bool isHere = message.starts_with(prefix);
        if (isHere) message.erase(0, prefix.size());
        if (isHere || state.errorLine_ == 0) {
            state.errorFile_ = at.source + (at.source[0] == '@' ? 1 : 0);
            state.errorLine_ = at.currentline;
        }
        if (isHere) break;
    }
    lua_pushlstring(L, message.data(), message.size());
    return 1;
}

void State::enter(lua_CFunction function, void* body) {
    const Entered entered(this);
    lastLook_ = std::chrono::steady_clock::now();
    seconds_ = 0.0;
    work_ = 0;
    mustStop_ = false;
    errorFile_.clear();
    errorLine_ = 0;
    loading_ = 0;
    requiring_.clear();
    unreadableFile_.clear();
    const int top = lua_gettop(L_);
    lua_pushcfunction(L_, onError);
    lua_pushcfunction(L_, function);
    lua_pushlightuserdata(L_, body);
    const int status = lua_pcall(L_, 1, 0, top + 1);
    if (status == LUA_OK && !mustStop_) return lua_settop(L_, top);

    std::string message = lua_type(L_, -1) == LUA_TSTRING ? lua_tostring(L_, -1) : "unknown error";
    lua_settop(L_, top);
    if (mustStop_) message = std::format("it took longer than {:.0f} ms and was ended. Is there an endless loop?", limits_.seconds * 1000.0);
    else if (status == LUA_ERRMEM) message = std::format("all scripts together need more than {} MiB of memory", limits_.memory >> 20);
    mustStop_ = false;
    throw ScriptError(message, errorFile_, errorLine_);
}

} // namespace vx::script::lua

bool vxLuaIsOvertime(size_t work) {
    return vx::script::lua::current && vx::script::lua::current->isOvertime(work);
}

void vxLuaCheckTime(lua_State* L) {
    vx::script::lua::State::of(L).checkTime(L, 1);
}
