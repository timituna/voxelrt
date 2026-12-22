# vx_editor: ImGui panels. No Vulkan, no SDL, and no way to change the World except by emitting
# Commands: it only ever gets a const World& (design 4.2).
add_library(vx_editor STATIC
    camera_controller.cpp
    editor.cpp
    field_editor.cpp
    inspector.cpp
    launcher.cpp
    menus.cpp
    scene_panel.cpp
    settings_panel.cpp
    stats_panel.cpp
    viewport_panel.cpp
    voxel_panel.cpp
    widgets.cpp)
target_link_libraries(vx_editor PUBLIC vx_core vx_imgui)
vx_set_warnings(vx_editor)
