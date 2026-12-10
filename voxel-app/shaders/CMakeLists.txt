# GLSL compute shaders -> bin/shaders/*.spv (design §6.5 shader structure).
vx_add_shaders(vx_shaders
    SOURCES trace.comp
    INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
