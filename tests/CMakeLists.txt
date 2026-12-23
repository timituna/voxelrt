add_executable(vx_tests main.cpp core_test.cpp app_test.cpp include_rules_test.cpp image_test.cpp project_test.cpp render_image_test.cpp render_test.cpp render_play_test.cpp script_test.cpp play_test.cpp game_test.cpp settings_test.cpp undo_test.cpp vox_import_test.cpp)
target_link_libraries(vx_tests PRIVATE vx_app_support vx_script_lua)
target_compile_definitions(vx_tests PRIVATE
    VX_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    VX_SHADER_DIR="${VX_BIN_DIR}/shaders"
    VX_TEST_OUTPUT_DIR="${CMAKE_BINARY_DIR}/test_output")
if(VX_ENABLE_EDITOR)
    target_sources(vx_tests PRIVATE editor_test.cpp)
    target_link_libraries(vx_tests PRIVATE vx_editor)
    target_compile_definitions(vx_tests PRIVATE VX_HAS_EDITOR=1)
endif()
add_dependencies(vx_tests vx_shaders)
vx_set_warnings(vx_tests)

# One CTest entry per group: vx_tests runs all tests whose name starts with the prefix.
function(vx_add_test_group name)
    add_test(NAME ${name} COMMAND vx_tests ${name}.)
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 ${ARGN})
endfunction()
vx_add_test_group(core)
vx_add_test_group(undo)
vx_add_test_group(image)
vx_add_test_group(project)
vx_add_test_group(app)
vx_add_test_group(vox)
vx_add_test_group(rules)
vx_add_test_group(play)
vx_add_test_group(script)
if(VX_ENABLE_EDITOR)
    vx_add_test_group(editor)
endif()
# These use all cores on lavapipe.
vx_add_test_group(gpu LABELS gpu)
vx_add_test_group(render LABELS gpu PROCESSORS 4)
vx_add_test_group(golden LABELS gpu PROCESSORS 4)
option(VX_TEST_GPU_ASSISTED "Also test with GPU-assisted validation; see docs/v1-notes.md for where that works" OFF)
if(VX_TEST_GPU_ASSISTED)
    vx_add_test_group(gpu_assisted LABELS gpu PROCESSORS 4)
endif()

add_test(NAME cli.version COMMAND vx_app --version)
add_test(NAME cli.help COMMAND vx_app --help)
add_test(NAME cli.bad_flag COMMAND vx_app --no-such-flag)
set_tests_properties(cli.bad_flag PROPERTIES WILL_FAIL ON)

# A scripted session through the real window loop. Needs a display; CI provides a virtual one.
find_program(XVFB_RUN xvfb-run)
if(VX_ENABLE_PRESENT AND XVFB_RUN)
    set(window_command "${XVFB_RUN}" -a -s "-screen 0 1920x1080x24" $<TARGET_FILE:vx_app> --size 640x360 --validation sync)
    # With preferences of their own, never the user's.
    set(preferences --preferences "${CMAKE_BINARY_DIR}/test_output/preferences")
    add_test(NAME gui.session COMMAND ${window_command} --gui-test)
    add_test(NAME gui.default_scene COMMAND ${window_command} ${preferences} --scene default --frames 8)
    add_test(NAME gui.launcher COMMAND ${window_command} ${preferences} --frames 8)
    set_tests_properties(gui.session gui.default_scene gui.launcher PROPERTIES
        LABELS "gpu;gui" PROCESSORS 4 TIMEOUT 300 ENVIRONMENT "SDL_VIDEODRIVER=x11")
endif()
add_test(NAME cli.self_test COMMAND vx_app --self-test --validation sync)
set_tests_properties(cli.self_test PROPERTIES LABELS gpu PROCESSORS 4 TIMEOUT 300)
