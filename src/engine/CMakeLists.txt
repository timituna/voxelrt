# Cube engine: unit cubes with per-cube materials over an occupancy grid.
add_library(vxe_engine STATIC
    world.cpp
    scenes.cpp
    cpu_cube_renderer.cpp)
target_link_libraries(vxe_engine PUBLIC vrt_core)
vrt_set_warnings(vxe_engine)

add_library(vxe_engine_cuda STATIC
    cuda/cuda_cube_renderer.cu)
target_link_libraries(vxe_engine_cuda PUBLIC vxe_engine CUDA::cudart)
set_target_properties(vxe_engine_cuda PROPERTIES CUDA_ARCHITECTURES "${CMAKE_CUDA_ARCHITECTURES}")
