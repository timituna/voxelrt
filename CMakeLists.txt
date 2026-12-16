cmake_minimum_required(VERSION 3.28)
project(voxel_app VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

include(FetchContent)

# 1. Pinned Dependencies (§11.2)
FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG        1.0.1)

FetchContent_Declare(entt
    GIT_REPOSITORY https://github.com/skypjack/entt.git
    GIT_TAG        v3.14.0)

FetchContent_Declare(vulkan_headers
    GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
    GIT_TAG        v1.3.296)

FetchContent_Declare(vk_bootstrap
    GIT_REPOSITORY https://github.com/charles-lunarg/vk-bootstrap.git
    GIT_TAG        v1.3.296)

FetchContent_Declare(vma
    GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
    GIT_TAG        v3.1.0)

FetchContent_Declare(sdl3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG        release-3.2.0)

FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        docking)

FetchContent_Declare(stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG        master)

set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(glm entt vulkan_headers vk_bootstrap vma sdl3 imgui stb)

find_package(Vulkan REQUIRED) # Provides libvulkan loader + glslc

# Dear ImGui static library (Docking + SDL3 + Vulkan backends)
add_library(vx_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
)
target_include_directories(vx_imgui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_link_libraries(vx_imgui PUBLIC SDL3::SDL3 Vulkan::Headers Vulkan::Vulkan)

# 2. Module Targets (§4.2 Dependency DAG)

# vx_core: std + glm + EnTT ONLY
add_library(vx_core STATIC
    src/core/world.cpp
    src/core/transforms.cpp
)
target_include_directories(vx_core PUBLIC src)
target_link_libraries(vx_core PUBLIC glm::glm EnTT::EnTT)

# vx_gpu: Vulkan 1.3 + vk-bootstrap (PRIVATE) + VMA (PRIVATE)
add_library(vx_gpu STATIC
    src/gpu/context.cpp
)
target_include_directories(vx_gpu PUBLIC src)
target_link_libraries(vx_gpu
    PUBLIC  Vulkan::Headers Vulkan::Vulkan vx_core
    PRIVATE vk-bootstrap::vk-bootstrap GPUOpen::VulkanMemoryAllocator
)

# vx_render: compute pipeline + extract (EnTT isolated to extract.cpp)
add_library(vx_render STATIC
    src/render/extract.cpp
    src/render/renderer.cpp
)
target_include_directories(vx_render PUBLIC src)
target_link_libraries(vx_render PUBLIC vx_gpu vx_core)

# vx_present: SDL3 + swapchain + ImGui backends (no link to vx_render)
add_library(vx_present STATIC
    src/present/display.cpp
)
target_include_directories(vx_present PUBLIC src)
target_link_libraries(vx_present
    PUBLIC  vx_gpu SDL3::SDL3
    PRIVATE vx_imgui vk-bootstrap::vk-bootstrap
)
# vx_editor: Pure ImGui panels + command emitter (no Vulkan/SDL/VMA/IO)
add_library(vx_editor STATIC
    src/editor/editor.cpp
)
target_include_directories(vx_editor PUBLIC src)
target_link_libraries(vx_editor PUBLIC vx_imgui vx_core)

# vx_io: stb (PRIVATE) + serialization
add_library(vx_io STATIC
    src/io/png_writer.cpp
)
target_include_directories(vx_io PUBLIC src)
target_include_directories(vx_io PRIVATE ${stb_SOURCE_DIR})
target_link_libraries(vx_io PUBLIC vx_core)

# vx_app: Single integrator owning main.cpp
add_executable(vx_app src/app/main.cpp)
set_target_properties(vx_app PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)
target_link_libraries(vx_app PRIVATE
    vx_core vx_gpu vx_render vx_present vx_editor vx_io SDL3::SDL3
)

# 3. GLSL -> SPIR-V Compilation Rule (§11.1)
find_program(GLSLC_EXECUTABLE glslc HINTS "$ENV{VULKAN_SDK}/bin" REQUIRED)
set(SHADER_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/shaders/trace.comp")
set(SHADER_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(SHADER_OUTPUTS "${SHADER_OUTPUT_DIR}/trace.comp.spv")

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(GLSLC_FLAGS --target-env=vulkan1.3 -g -O0)
else()
    set(GLSLC_FLAGS --target-env=vulkan1.3 -O)
endif()

add_custom_command(
    OUTPUT  "${SHADER_OUTPUTS}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${SHADER_OUTPUT_DIR}"
    COMMAND "${GLSLC_EXECUTABLE}" ${GLSLC_FLAGS}
            -I "${CMAKE_CURRENT_SOURCE_DIR}/shaders/include"
            -I "${CMAKE_CURRENT_SOURCE_DIR}/src/core"
            -MD -MF "${CMAKE_CURRENT_BINARY_DIR}/trace.comp.d"
            "${SHADER_SOURCES}" -o "${SHADER_OUTPUTS}"
    DEPENDS "${SHADER_SOURCES}"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/include/common.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/include/dda.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/include/tonemap.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/core/gpu_shared.h"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/trace.comp.d"
    COMMENT "Compiling GLSL trace.comp -> SPIR-V"
)
add_custom_target(vx_shaders ALL DEPENDS "${SHADER_OUTPUTS}")
add_dependencies(vx_app vx_shaders)