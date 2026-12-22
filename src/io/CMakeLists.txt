# vx_io: file formats. No GPU, no GUI. v1 only needs PNG; scenes and .vxm models arrive in v2.
add_library(vx_io STATIC image_io.cpp)
target_link_libraries(vx_io PUBLIC vx_core PRIVATE vx_stb)
vx_set_warnings(vx_io)
