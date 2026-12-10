cmake_minimum_required(VERSION 3.28)
project(voxel_app VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

option(VX_WARNINGS_AS_ERRORS "Treat warnings as errors (our targets only)" OFF)

include(cmake/warnings.cmake)
include(cmake/dependencies.cmake)
include(cmake/shaders.cmake)

configure_file(src/app/version.h.in ${CMAKE_BINARY_DIR}/generated/vx/version.h @ONLY)

add_subdirectory(src/core)
add_subdirectory(src/gpu)
add_subdirectory(shaders)
add_subdirectory(src/render)
add_subdirectory(src/io)
add_subdirectory(src/editor)
add_subdirectory(src/present)
add_subdirectory(src/app)

enable_testing()
add_subdirectory(tests)
