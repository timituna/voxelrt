# vx_gpu: Vulkan, VMA, vk-bootstrap (private). No SDL, ImGui or ECS (design §4.2).
add_library(vx_vma STATIC vma_impl.cpp)
target_link_libraries(vx_vma PUBLIC GPUOpen::VulkanMemoryAllocator Vulkan::Vulkan)

add_library(vx_gpu STATIC
    context.cpp
    resources.cpp)
target_include_directories(vx_gpu PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(vx_gpu
    PUBLIC Vulkan::Vulkan vx_vma
    PRIVATE vk-bootstrap::vk-bootstrap)
vx_set_warnings(vx_gpu)
