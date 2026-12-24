# vx_play: the scene while it runs (design v3 3 to 9). No GPU, window or script language.
add_library(vx_play STATIC
    character.cpp
    follow_camera.cpp
    particles.cpp
    play_world.cpp
    shore.cpp
    simulation.cpp
    solids.cpp
    voxel_edits.cpp)
target_link_libraries(vx_play PUBLIC vx_core)
vx_set_warnings(vx_play)
# Likewise for its shore, see vx_core.
set_source_files_properties(shore.cpp PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>")
