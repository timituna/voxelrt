# vx_app: the composition root (design §4.2). The binary is called voxel-app.
add_executable(vx_app
    main.cpp
    scenes.cpp
    headless.cpp
    windowed.cpp)
set_target_properties(vx_app PROPERTIES OUTPUT_NAME voxel-app)
target_link_libraries(vx_app PRIVATE vx_core vx_gpu vx_render vx_io vx_present vx_editor SDL3::SDL3)
vx_set_warnings(vx_app)
