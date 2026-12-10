# vx_render: extract + the trace.comp pipeline. ECS headers only in extract.cpp.
add_library(vx_render STATIC
    extract.cpp
    renderer.cpp)
target_link_libraries(vx_render PUBLIC vx_gpu vx_core)
add_dependencies(vx_render vx_shaders)
vx_set_warnings(vx_render)
