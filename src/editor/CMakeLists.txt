# vx_editor: ImGui panels. No Vulkan, no SDL, and no way to change the World except by emitting
# Commands: it only ever gets a const World& (design 4.2).
add_library(vx_editor STATIC
    actions.cpp
    blueprints_panel.cpp
    camera_controller.cpp
    capture_dialog.cpp
    console_panel.cpp
    editor.cpp
    field_editor.cpp
    gizmo.cpp
    input_panel.cpp
    inspector.cpp
    launcher.cpp
    materials_panel.cpp
    menus.cpp
    play_controls.cpp
    scene_panel.cpp
    script_editor.cpp
    selection.cpp
    settings_panel.cpp
    stats_panel.cpp
    tools.cpp
    viewport_image.cpp
    viewport_panel.cpp
    voxel_panel.cpp
    widgets.cpp)
target_link_libraries(vx_editor PUBLIC vx_core vx_imgui PRIVATE vx_imguizmo)
vx_set_warnings(vx_editor)
