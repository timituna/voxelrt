add_executable(vx_core_tests core_test.cpp)
target_link_libraries(vx_core_tests PRIVATE vx_core)
vx_set_warnings(vx_core_tests)
add_test(NAME core.commands_and_model COMMAND vx_core_tests)

add_executable(vx_image_compare image_compare.cpp)
target_link_libraries(vx_image_compare PRIVATE vx_io)
vx_set_warnings(vx_image_compare)

# Headless renders with validation + sync validation; exit 3 = not validation-clean.
set(golden_args --scene house --size 320x180 --samples 8 --validation)
add_test(NAME render.headless_default
         COMMAND vx_app --headless ${CMAKE_BINARY_DIR}/test_default.png ${golden_args})
add_test(NAME render.headless_lavapipe
         COMMAND vx_app --headless ${CMAKE_BINARY_DIR}/test_lavapipe.png ${golden_args}
                 --device llvmpipe)
add_test(NAME render.headless_cube_reflections
         COMMAND vx_app --headless ${CMAKE_BINARY_DIR}/test_cube.png --scene cube --size 160x90
                 --samples 4 --reflections --validation)
set_tests_properties(render.headless_default PROPERTIES FIXTURES_SETUP golden_default)
set_tests_properties(render.headless_lavapipe PROPERTIES FIXTURES_SETUP golden_lavapipe
                                                         SKIP_RETURN_CODE 77)
# Hardware vs software Vulkan must agree (design §7.3): channel tolerance 16, <= 0.5% pixels.
add_test(NAME render.default_matches_lavapipe
         COMMAND vx_image_compare ${CMAKE_BINARY_DIR}/test_default.png
                 ${CMAKE_BINARY_DIR}/test_lavapipe.png 16 0.005)
set_tests_properties(render.default_matches_lavapipe PROPERTIES
                     FIXTURES_REQUIRED "golden_default;golden_lavapipe")
add_test(NAME app.version COMMAND vx_app --version)
