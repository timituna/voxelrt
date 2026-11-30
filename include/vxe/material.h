#pragma once
#include <cstdint>

#include "vrt/math.h"

// One material model for every cube. Looks such as matte, plastic, metal or
// glowing are not separate types; they are different values of these
// parameters (metallic/roughness model, the same idea as glTF 2.0 PBR).
// Trivially copyable so the material table can be copied to the GPU as is.
namespace vxe {

using MaterialId = uint32_t;
inline constexpr MaterialId kInvalidMaterial = 0xffffffffu;

struct Material {
    // Diffuse color for dielectrics, reflection tint for metals. Linear RGB, 0..1.
    vrt::Vec3 baseColor{0.8f, 0.8f, 0.8f};
    // 0 = dielectric (plastic, stone, wood), 1 = metal. Values in between blend.
    float metallic = 0.0f;
    // 0 = mirror-smooth, 1 = fully rough/matte.
    float roughness = 0.5f;
    // Reflectance of dielectrics at normal incidence. 0.5 maps to F0 = 0.04
    // (most plastics/stone); 1.0 maps to F0 = 0.08 (gems). Ignored for metals.
    float specular = 0.5f;
    // Light emitted by the surface, independent of any light source.
    vrt::Vec3 emissiveColor{1.0f, 1.0f, 1.0f};
    float emissiveStrength = 0.0f;
    // 1 = solid, 0 = fully clear. Light passing through is tinted by baseColor.
    // Neighbouring cubes with the same transparent material act as one volume
    // (no inner faces), so water, glass or ice can be built from many cubes.
    float opacity = 1.0f;

    // Convenience starting points; every field can still be changed afterwards.
    static Material matte(vrt::Vec3 color) {
        Material m;
        m.baseColor = color;
        m.roughness = 0.9f;
        return m;
    }
    static Material plastic(vrt::Vec3 color, float roughness = 0.35f) {
        Material m;
        m.baseColor = color;
        m.roughness = roughness;
        return m;
    }
    static Material metal(vrt::Vec3 color, float roughness = 0.2f) {
        Material m;
        m.baseColor = color;
        m.metallic = 1.0f;
        m.roughness = roughness;
        return m;
    }
    static Material transparent(vrt::Vec3 color, float opacity, float roughness = 0.05f) {
        Material m;
        m.baseColor = color;
        m.opacity = opacity;
        m.roughness = roughness;
        return m;
    }
    static Material emissive(vrt::Vec3 color, float strength) {
        Material m;
        m.baseColor = color * 0.1f;  // dark body so the glow, not sunlight, dominates
        m.roughness = 0.9f;
        m.emissiveColor = color;
        m.emissiveStrength = strength;
        return m;
    }
};

}  // namespace vxe
