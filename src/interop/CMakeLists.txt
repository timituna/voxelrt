# The interop module is the only place where CUDA and Vulkan headers meet.
add_library(vrt_interop STATIC device_match.cpp)
target_link_libraries(vrt_interop PUBLIC vrt_core vrt_present_vk vrt_render_cuda Vulkan::Vulkan CUDA::cudart)
vrt_set_warnings(vrt_interop)
