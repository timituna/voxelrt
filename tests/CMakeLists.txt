add_executable(vrt_render_test render_test.cpp)
target_link_libraries(vrt_render_test PRIVATE vrt_core vrt_render_cpu vrt_util)
target_compile_definitions(vrt_render_test PRIVATE VRT_GOLDEN_PPM="${CMAKE_SOURCE_DIR}/tests/golden/cpu_96x54.ppm")
vrt_set_warnings(vrt_render_test)

add_executable(vrt_trace_test trace_test.cpp)
target_link_libraries(vrt_trace_test PRIVATE vrt_core vrt_render_cpu vrt_util)
vrt_set_warnings(vrt_trace_test)

add_test(NAME render.cpu_golden COMMAND vrt_render_test)
add_test(NAME render.dda_regression COMMAND vrt_trace_test)
add_test(NAME cli.self_test COMMAND $<TARGET_FILE:voxelrt> --self-test --skip-gpu)
add_test(NAME cli.headless
         COMMAND $<TARGET_FILE:voxelrt> --headless --frames 1 --size 96x54 --out
                 ${CMAKE_BINARY_DIR}/headless_test.ppm)
