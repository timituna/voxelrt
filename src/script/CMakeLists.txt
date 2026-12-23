# vx_script: what scripts can do, and when they run (design v3 4). Knows no script language (ADR-0039).
add_library(vx_script STATIC
    api.cpp
    api_objects.cpp
    api_play.cpp
    api_scene.cpp
    api_voxels.cpp
    fields.cpp
    host.cpp
    reference.cpp)
target_link_libraries(vx_script PUBLIC vx_core vx_play)
vx_set_warnings(vx_script)
