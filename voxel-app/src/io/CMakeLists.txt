# vx_io: files. stb is private (design §4.2).
add_library(vx_stb_impl STATIC stb_impl.cpp)
target_link_libraries(vx_stb_impl PRIVATE vx_stb)

add_library(vx_io STATIC image_io.cpp)
target_include_directories(vx_io PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(vx_io PRIVATE vx_stb vx_stb_impl)
vx_set_warnings(vx_io)
