# vx_shaders: rebuild this target while the app runs to hot-reload the shader (dev builds).
set(spirv "")
vx_compile_shader(spirv SOURCE trace.comp OUTPUT trace.comp.spv)
vx_compile_shader(spirv SOURCE trace.comp OUTPUT trace.printf.comp.spv DEFINES VX_DEBUG_PRINTF=1)
add_custom_target(vx_shaders ALL DEPENDS ${spirv})
