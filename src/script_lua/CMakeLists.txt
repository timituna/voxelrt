# vx_script_lua: Lua as a script language (design v3 4.9, ADR-0040). The only place where Lua types appear.
add_library(vx_script_lua STATIC definitions.cpp language.cpp libraries.cpp time_limit.cpp values.cpp)
target_link_libraries(vx_script_lua PUBLIC vx_script PRIVATE vx_lua)
vx_set_warnings(vx_script_lua)
