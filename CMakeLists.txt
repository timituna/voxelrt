cmake_minimum_required(VERSION 3.28)
project(voxelrt VERSION 0.1.0 LANGUAGES CXX CUDA)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CUDA_STANDARD 17)
set(CMAKE_CUDA_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

option(VRT_WARNINGS_AS_ERRORS "Treat warnings as errors (our targets only)" OFF)
option(VRT_VK_VALIDATION "Enable Vulkan validation layers at runtime" OFF)
option(VRT_USE_SYSTEM_SDL3 "Use a system SDL3 instead of the pinned FetchContent build" OFF)

include(cmake/warnings.cmake)
include(cmake/vulkan_config.cmake)
include(cmake/cuda_config.cmake)
include(cmake/dependencies.cmake)

# ---- generated version header -------------------------------------------------
set(VRT_CUDA_BASELINE "13.0.88")
set(VRT_DRIVER_BASELINE "580.178.04")
set(VRT_VULKAN_SDK_BASELINE "1.4.363.1")
set(VRT_VULKAN_API_TARGET "1.3")
set(VRT_SDL_BASELINE "3.4.20")
execute_process(COMMAND git rev-parse --short HEAD
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE VRT_GIT_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET RESULT_VARIABLE _git_rc)
if(NOT _git_rc EQUAL 0)
    set(VRT_GIT_COMMIT "unknown")
endif()
configure_file(include/vrt/version.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/vrt/version.h @ONLY)

# ---- core contract library ----------------------------------------------------
add_library(vrt_core INTERFACE)
target_include_directories(vrt_core INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_BINARY_DIR}/generated
    ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(vrt_core INTERFACE cxx_std_20)
add_library(vrt::core ALIAS vrt_core)

add_subdirectory(src/util)
add_subdirectory(src/platform)
add_subdirectory(src/render)
add_subdirectory(src/present)
add_subdirectory(src/interop)
add_subdirectory(src/engine)
add_subdirectory(src/app)

enable_testing()
add_subdirectory(tests)

message(STATUS "voxelrt ${PROJECT_VERSION} | CUDA baseline ${VRT_CUDA_BASELINE} | Vulkan target ${VRT_VULKAN_API_TARGET}")
