# GLSL -> SPIR-V with glslc (design 11.1). The .spv files are written next to the binary, which is
# what makes shader hot reload work: rebuild the vx_shaders target while the app is running.
find_program(VX_GLSLC NAMES glslc)
if(NOT VX_GLSLC)
    message(FATAL_ERROR
        "glslc was not found. Install it:\n"
        "  Fedora: sudo dnf install glslc\n"
        "  Ubuntu: sudo apt install glslc")
endif()
find_program(VX_SPIRV_VAL NAMES spirv-val)
if(NOT VX_SPIRV_VAL)
    message(STATUS "spirv-val not found: SPIR-V modules are not validated at build time (package: spirv-tools)")
endif()

# vx_compile_shader(<out-list> SOURCE <file> OUTPUT <name.spv> [DEFINES <A=1> ...])
function(vx_compile_shader out_list)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "SOURCE;OUTPUT" "DEFINES")
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/${arg_SOURCE}")
    set(output "${VX_BIN_DIR}/shaders/${arg_OUTPUT}")
    set(depfile "${CMAKE_CURRENT_BINARY_DIR}/${arg_OUTPUT}.d")
    list(TRANSFORM arg_DEFINES PREPEND "-D")

    # Compile to a temporary name and rename at the end: the running app never sees a broken module.
    set(partial "${CMAKE_CURRENT_BINARY_DIR}/${arg_OUTPUT}")
    set(validate "")
    if(VX_SPIRV_VAL)
        set(validate COMMAND "${VX_SPIRV_VAL}" --target-env vulkan1.3 --scalar-block-layout "${partial}")
    endif()

    add_custom_command(
        OUTPUT "${output}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${VX_BIN_DIR}/shaders"
        COMMAND "${VX_GLSLC}" --target-env=vulkan1.3 -Werror
                "$<IF:$<CONFIG:Debug>,-g;-O0,-O>"
                -I "${CMAKE_SOURCE_DIR}/src/core" -I "${CMAKE_CURRENT_SOURCE_DIR}"
                ${arg_DEFINES}
                -MD -MF "${depfile}" -MT "${output}"
                -o "${partial}" "${source}"
        ${validate}
        COMMAND "${CMAKE_COMMAND}" -E rename "${partial}" "${output}"
        DEPENDS "${source}"
        DEPFILE "${depfile}"
        COMMENT "glslc ${arg_OUTPUT}"
        COMMAND_EXPAND_LISTS
        VERBATIM)
    set(${out_list} ${${out_list}} "${output}" PARENT_SCOPE)
endfunction()
