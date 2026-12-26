# vx_core: plain C++ plus glm and EnTT, nothing else (design 3.3, 4.2).
add_library(vx_core STATIC
    cell_set.cpp
    input.cpp
    log.cpp
    raycast.cpp
    settings_info.cpp
    sky.cpp
    systems.cpp
    undo.cpp
    uuid.cpp
    volume_codec.cpp
    volume_draft.cpp
    voxel_ops.cpp
    water.cpp
    world.cpp)
target_include_directories(vx_core PUBLIC "${CMAKE_SOURCE_DIR}/src")
target_compile_features(vx_core PUBLIC cxx_std_20)
target_link_libraries(vx_core PUBLIC glm::glm EnTT::EnTT)
vx_set_warnings(vx_core)
# A million columns of water in every frame: also debug builds should be able to play a scene with a sea.
set_source_files_properties(water.cpp PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>")
