add_library(vrt_platform STATIC window_sdl3.cpp)
target_link_libraries(vrt_platform PUBLIC vrt_core SDL3::SDL3-static)
vrt_set_warnings(vrt_platform)
