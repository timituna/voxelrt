cmake_minimum_required(VERSION 3.28)

project(voxel_app
    VERSION 0.5.0
    DESCRIPTION "Voxel ray-tracing renderer (Vulkan compute, EnTT world, Dear ImGui editor)"
    LANGUAGES C CXX)

# "-dev" while a version is being worked on, empty when it is finished (ADR-0037).
set(VX_VERSION_SUFFIX "-dev")

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "In-source builds are not supported. Use a preset: cmake --preset dev")
endif()

option(VX_WARNINGS_AS_ERRORS "Treat warnings in our own code as errors (on in the dev preset and in CI)" OFF)
option(VX_BUILD_TESTS "Build vx_tests and register the CTest suite" ON)
option(VX_ENABLE_PRESENT "Build the window and GUI (vx_present). OFF gives a headless-only app" ON)
option(VX_ENABLE_EDITOR "Build the editor panels (vx_editor). Needs VX_ENABLE_PRESENT" ON)

if(VX_ENABLE_EDITOR AND NOT VX_ENABLE_PRESENT)
    message(STATUS "VX_ENABLE_PRESENT is OFF: vx_editor is disabled too")
    set(VX_ENABLE_EDITOR OFF)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF) # we have no C++ modules; scanning needs extra tools with clang
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Everything the app needs at run time lives next to the binary: bin/voxel-app, bin/shaders, bin/golden.
set(VX_BIN_DIR "${CMAKE_BINARY_DIR}/bin")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")
include(warnings)
include(dependencies)
include(shaders)

add_subdirectory(src/core)
add_subdirectory(src/play)
add_subdirectory(src/script)
add_subdirectory(src/script_lua)
add_subdirectory(src/gpu)
add_subdirectory(shaders)
add_subdirectory(src/render)
add_subdirectory(src/io)
if(VX_ENABLE_PRESENT)
    add_subdirectory(src/present)
endif()
if(VX_ENABLE_EDITOR)
    add_subdirectory(src/editor)
endif()
add_subdirectory(src/app)

if(VX_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
