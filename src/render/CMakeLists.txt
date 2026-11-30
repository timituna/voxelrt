add_library(vrt_render_cpu STATIC
    scene_gen.cpp
    cpu_voxel_renderer.cpp
    test_pattern_renderer.cpp)
target_link_libraries(vrt_render_cpu PUBLIC vrt_core)
vrt_set_warnings(vrt_render_cpu)

# ---- CUDA backend -------------------------------------------------------------
add_library(vrt_render_cuda STATIC
    cuda/cuda_probe.cu
    cuda/cuda_voxel_renderer.cu)
target_link_libraries(vrt_render_cuda PUBLIC vrt_core CUDA::cudart)
set_target_properties(vrt_render_cuda PROPERTIES CUDA_ARCHITECTURES "${CMAKE_CUDA_ARCHITECTURES}")
