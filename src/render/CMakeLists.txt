# vx_render: the ray tracer. ECS headers are allowed in extract.cpp only (design 4.2).
add_library(vx_render STATIC bvh.cpp extract.cpp renderer.cpp)
target_link_libraries(vx_render PUBLIC vx_gpu vx_core)
add_dependencies(vx_render vx_shaders)
vx_set_warnings(vx_render)
