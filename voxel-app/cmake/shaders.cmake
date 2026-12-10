# GLSL -> SPIR-V with glslc (design §11.1). The .spv files land next to the
# binary in bin/shaders/, where the app finds them via SDL_GetBasePath().
find_program(VX_GLSLC glslc HINTS $ENV{VULKAN_SDK}/bin REQUIRED)
find_program(VX_SPIRV_VAL spirv-val HINTS $ENV{VULKAN_SDK}/bin)

function(vx_add_shaders target)
    cmake_parse_arguments(ARG "" "" "SOURCES;INCLUDE_DIRS" ${ARGN})
    set(out_dir ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders)
    set(outputs)
    set(include_flags)
    foreach(dir IN LISTS ARG_INCLUDE_DIRS)
        list(APPEND include_flags -I${dir})
    endforeach()
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        set(opt_flags -g -O0)
    else()
        set(opt_flags -O)
    endif()
    foreach(src IN LISTS ARG_SOURCES)
        get_filename_component(name ${src} NAME)
        set(spv ${out_dir}/${name}.spv)
        set(dep ${CMAKE_CURRENT_BINARY_DIR}/${name}.d)
        add_custom_command(
            OUTPUT ${spv}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${out_dir}
            COMMAND ${VX_GLSLC} --target-env=vulkan1.3 ${opt_flags} ${include_flags}
                    -MD -MF ${dep} -o ${spv} ${CMAKE_CURRENT_SOURCE_DIR}/${src}
            DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${src}
            DEPFILE ${dep}
            COMMENT "glslc ${name}"
            VERBATIM)
        list(APPEND outputs ${spv})
    endforeach()
    add_custom_target(${target} ALL DEPENDS ${outputs})
endfunction()
