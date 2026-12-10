# vx_present: SDL3 window, swapchain, ImGui backends, submit/present.
# Does not link vx_render (design §4.2): the app passes the scene image view.
add_library(vx_present STATIC
    window.cpp
    display.cpp)
target_include_directories(vx_present PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(vx_present PUBLIC vx_gpu vx_imgui SDL3::SDL3)
vx_set_warnings(vx_present)
