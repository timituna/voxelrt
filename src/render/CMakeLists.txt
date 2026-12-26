# vx_render: the ray tracer. ECS headers are allowed in extract.cpp only (design 4.2).
add_library(vx_render STATIC blue_noise.cpp bvh.cpp empty_space.cpp exposure.cpp extract.cpp gpu_scene.cpp light_list.cpp photon_targets.cpp renderer.cpp renderer_capture.cpp resolution_scaler.cpp passes/compute_pass.cpp)
target_link_libraries(vx_render PUBLIC vx_gpu vx_core)
add_dependencies(vx_render vx_shaders)
vx_set_warnings(vx_render)
