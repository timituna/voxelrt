# vx_present: window, swapchain presentation and the ImGui backends. It does not link vx_render: the
# app passes the scene image view across (design 4.2).
add_library(vx_present STATIC display.cpp folder_dialog.cpp window.cpp)
target_link_libraries(vx_present
    PUBLIC vx_gpu vx_core vx_imgui
    PRIVATE vx_imgui_backends SDL3::SDL3-static)
vx_set_warnings(vx_present)
