# vx_core: std + glm + EnTT only (design §4.2).
add_library(vx_core STATIC
    uuid.cpp
    voxel_model.cpp
    assets.cpp
    world.cpp
    systems.cpp)
target_include_directories(vx_core PUBLIC ${PROJECT_SOURCE_DIR}/src ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(vx_core PUBLIC glm::glm EnTT::EnTT)
target_compile_definitions(vx_core PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_ENABLE_EXPERIMENTAL)
vx_set_warnings(vx_core)
