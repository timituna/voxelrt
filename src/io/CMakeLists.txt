# vx_io: file formats. No GPU, no GUI, no platform code.
add_library(vx_io STATIC files.cpp image_import.cpp image_io.cpp old_project.cpp project_file.cpp project_reader.cpp recent_projects.cpp script_files.cpp settings_file.cpp vox_import.cpp)
target_link_libraries(vx_io PUBLIC vx_core PRIVATE vx_stb vx_ogt_vox nlohmann_json::nlohmann_json)
vx_set_warnings(vx_io)
