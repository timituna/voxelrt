add_executable(vrt_render_test render_test.cpp)
target_link_libraries(vrt_render_test PRIVATE vrt_core vrt_render_cpu vrt_util)
target_compile_definitions(vrt_render_test PRIVATE VRT_GOLDEN_PPM="${CMAKE_SOURCE_DIR}/tests/golden/cpu_96x54.ppm")
vrt_set_warnings(vrt_render_test)

add_test(NAME render.cpu_golden COMMAND vrt_render_test)
add_test(NAME cli.self_test COMMAND $<TARGET_FILE:voxelrt> --self-test --skip-gpu)
add_test(NAME cli.headless
         COMMAND $<TARGET_FILE:voxelrt> --headless --frames 1 --size 96x54 --out
                 ${CMAKE_BINARY_DIR}/headless_test.ppm)

# ---- cube engine ----------------------------------------------------------------
add_executable(vxe_engine_test engine_test.cpp)
target_link_libraries(vxe_engine_test PRIVATE vxe_engine vxe_engine_cuda)
vrt_set_warnings(vxe_engine_test)

add_test(NAME engine.cpu COMMAND vxe_engine_test)
add_test(NAME engine.cuda_matches_cpu COMMAND vxe_engine_test --cuda)
set_tests_properties(engine.cuda_matches_cpu PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME cli.headless_cube
         COMMAND $<TARGET_FILE:voxelrt> --headless --world cube --renderer cpu --material gold
                 --size 96x54 --out ${CMAKE_BINARY_DIR}/headless_cube.ppm)
add_test(NAME cli.headless_house
         COMMAND $<TARGET_FILE:voxelrt> --headless --world house --renderer cpu --size 96x54
                 --out ${CMAKE_BINARY_DIR}/headless_house.ppm)
