add_executable(voxelrt
    main.cpp
    app.cpp
    self_test.cpp)
target_link_libraries(voxelrt PRIVATE
    vrt_core
    vrt_util
    vrt_platform
    vrt_render_cpu
    vrt_render_cuda
    vxe_engine
    vxe_engine_cuda
    vrt_present_sdl
    vrt_present_vk
    vrt_interop)
vrt_set_warnings(voxelrt)
