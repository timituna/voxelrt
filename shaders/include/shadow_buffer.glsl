// How the shadows of the main lights are stored: for each light a whole picture, 8 bits for each colour of what arrives, and in
// the last 8 bits how many frames it is made of.
#ifndef VX_SHADOW_BUFFER_GLSL
#define VX_SHADOW_BUFFER_GLSL

uint shadowPlace(ivec2 pixel, uint light) {
    return uint(pixel.x) + frame.outputSize.x * (uint(pixel.y) + frame.outputSize.y * light);
}
uint packShadow(vec3 arrived, float frames) {
    return packUnorm4x8(vec4(arrived, frames / 255.0));
}
vec4 unpackShadow(uint stored) {   // a: frames
    return unpackUnorm4x8(stored) * vec4(1.0, 1.0, 1.0, 255.0);
}

#endif
