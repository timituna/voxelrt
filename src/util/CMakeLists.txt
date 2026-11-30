add_library(vrt_util STATIC
    log.cpp
    ppm.cpp
    nvidia_info.cpp)
target_link_libraries(vrt_util PUBLIC vrt_core)
target_include_directories(vrt_util PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
vrt_set_warnings(vrt_util)
