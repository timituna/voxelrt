# Everything of the app except main.cpp, so that vx_tests can use the same scenes and headless path.
add_library(vx_app_support STATIC capture_job.cpp game.cpp headless.cpp options.cpp scenes.cpp script_library.cpp self_test.cpp session.cpp settings_control.cpp)
target_link_libraries(vx_app_support PUBLIC vx_core vx_gpu vx_render vx_io vx_script PRIVATE vx_script_lua)
target_compile_definitions(vx_app_support PRIVATE VX_VERSION="${PROJECT_VERSION}${VX_VERSION_SUFFIX}")
vx_set_warnings(vx_app_support)

add_executable(vx_app main.cpp paths.cpp)
set_target_properties(vx_app PROPERTIES OUTPUT_NAME voxel-app RUNTIME_OUTPUT_DIRECTORY "${VX_BIN_DIR}")
target_link_libraries(vx_app PRIVATE vx_app_support)
if(VX_ENABLE_PRESENT)
    target_sources(vx_app PRIVATE gui_test.cpp windowed.cpp)
    target_link_libraries(vx_app PRIVATE vx_present)
    target_compile_definitions(vx_app PRIVATE VX_HAS_PRESENT=1)
endif()
if(VX_ENABLE_EDITOR)
    target_link_libraries(vx_app PRIVATE vx_editor)
    target_compile_definitions(vx_app PRIVATE VX_HAS_EDITOR=1)
endif()
vx_set_warnings(vx_app)

# --self-test compares against the golden image next to the binary.
configure_file("${CMAKE_SOURCE_DIR}/tests/golden/test_scene.png" "${VX_BIN_DIR}/golden/test_scene.png" COPYONLY)
