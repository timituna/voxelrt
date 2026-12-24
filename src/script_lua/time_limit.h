// Lua looks at the clock after a number of its own instructions. Some functions of its string and table libraries can
// run for minutes within one instruction, so these files are compiled with this header in front of them: their loops
// look at the clock, too. See cmake/dependencies.cmake.
#pragma once

#include <string.h>

struct lua_State;

// True if the script that is running has used up its time. Cheap; `work` is roughly in instructions of the processor.
bool vxLuaIsOvertime(size_t work = 1);
// The same as an error.
void vxLuaCheckTime(lua_State* L);

#if defined(VX_LUA_STRING_LIBRARY)
// Every step of a pattern passes l_unlikely(). What the library then reports does not matter: the script is ended.
#define luai_likely(x) (__builtin_expect(((x) != 0), 1))
#define luai_unlikely(x) (vxLuaIsOvertime() || __builtin_expect(((x) != 0), 0))
#define memchr(text, c, size) (vxLuaIsOvertime((size) / 16 + 1) ? NULL : memchr(text, c, size))
#define memcmp(a, b, size) (vxLuaIsOvertime((size) / 8 + 1) ? 0 : memcmp(a, b, size))
#elif defined(VX_LUA_TABLE_LIBRARY)
#define lua_geti(L, table, i) (vxLuaCheckTime(L), (lua_geti)(L, table, i))
#define lua_seti(L, table, i) (vxLuaCheckTime(L), (lua_seti)(L, table, i))
#elif defined(VX_LUA_STATE)
// Lua seeds its hashes with the time. Then pairs() would go through a table in another order each time, and playing
// the same input twice would not give the same result (design v3 12.2).
#define luai_makeseed(L) 0x5eed1e55u
#endif
