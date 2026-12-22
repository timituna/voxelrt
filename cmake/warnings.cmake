# Warnings apply to our own targets only; third-party code is included as SYSTEM.
function(vx_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 $<$<BOOL:${VX_WARNINGS_AS_ERRORS}>:/WX>)
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion
            -Wnon-virtual-dtor -Woverloaded-virtual -Wunused
            -Wno-missing-field-initializers # Vulkan structs are zero-initialised on purpose
            $<$<CXX_COMPILER_ID:GNU>:-Wno-maybe-uninitialized> # false positives with std::variant at -O2
            $<$<BOOL:${VX_WARNINGS_AS_ERRORS}>:-Werror>)
    endif()
endfunction()
