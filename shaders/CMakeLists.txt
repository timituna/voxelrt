# vx_shaders: rebuild this target while the app runs to hot-reload the shaders (dev builds). One file for each pass.
set(spirv "")
foreach(pass IN ITEMS pick primary light reflect filter combine sky haze_grid haze light_grid caustics photons shadows paths reuse history light_filter front_history front_filter shadow_history shadow_filter resolve upscale blur glow meter finish capture_add capture_traits capture_clean capture_show capture_save)
    vx_compile_shader(spirv SOURCE ${pass}.comp OUTPUT ${pass}.comp.spv)
endforeach()
vx_compile_shader(spirv SOURCE primary.comp OUTPUT primary.printf.comp.spv DEFINES VX_DEBUG_PRINTF=1)
add_custom_target(vx_shaders ALL DEPENDS ${spirv})
