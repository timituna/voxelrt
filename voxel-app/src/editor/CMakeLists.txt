# vx_editor: ImGui + core only; no Vulkan, SDL, VMA or files (design §4.2).
add_library(vx_editor STATIC editor.cpp)
target_include_directories(vx_editor PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(vx_editor PUBLIC vx_core)
# ImGui headers only: the backends (and their SDL/Vulkan dependencies) stay in vx_present.
target_include_directories(vx_editor SYSTEM PUBLIC ${imgui_SOURCE_DIR})
vx_set_warnings(vx_editor)
