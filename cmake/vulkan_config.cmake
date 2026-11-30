# Vulkan: headers + loader come from whichever is first in the environment:
#   - a `vkdev` shell with the pinned LunarG SDK 1.4.363.1 (team baseline), or
#   - distro packages (Fedora 1.4.350 / Ubuntu 1.3.275) as fallback.
find_package(Vulkan REQUIRED)

# Record the Vulkan header version used for this build (printed by --self-test).
file(STRINGS "${Vulkan_INCLUDE_DIR}/vulkan/vulkan_core.h" _vk_header_line
     REGEX "^#define VK_HEADER_VERSION ")
if(_vk_header_line MATCHES "([0-9]+)")
    set(VRT_VULKAN_HEADER_VERSION "${CMAKE_MATCH_1}")
else()
    set(VRT_VULKAN_HEADER_VERSION "unknown")
endif()
message(STATUS "Vulkan headers : VK_HEADER_VERSION ${VRT_VULKAN_HEADER_VERSION}")
if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.28)
    message(STATUS "Vulkan include: ${Vulkan_INCLUDE_DIR}")
    message(STATUS "Vulkan loader : ${Vulkan_LIBRARY}")
endif()
if(VRT_VK_VALIDATION)
    target_compile_definitions(vrt_core INTERFACE VRT_VK_VALIDATION=1)
endif()
