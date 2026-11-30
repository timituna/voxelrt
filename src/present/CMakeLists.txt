add_library(vrt_present_sdl STATIC sdl/sdl_presenter.cpp)
target_link_libraries(vrt_present_sdl PUBLIC vrt_core SDL3::SDL3-static)
vrt_set_warnings(vrt_present_sdl)

add_library(vrt_present_vk STATIC vk/vk_probe.cpp vk/present_vk.cpp)
target_link_libraries(vrt_present_vk PUBLIC vrt_core Vulkan::Vulkan)
target_compile_definitions(vrt_present_vk PUBLIC
    $<$<BOOL:${VRT_VK_VALIDATION}>:VRT_VK_VALIDATION=1>)
vrt_set_warnings(vrt_present_vk)
