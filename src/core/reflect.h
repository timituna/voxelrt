// Field reflection (design 5.5, ADR-0022): each component lists its fields once, and every feature
// that walks fields (inspector and validation in v1, save/load in v2, scripting later) uses the list.
//
// A visitor is any object callable as v(name, field) and v(name, field, attribute).
#pragma once

#include "core/assets.h"
#include "core/attributes.h"
#include "core/components.h"

#include <array>
#include <string_view>

namespace vx {

// ---- field lists --------------------------------------------------------------------------------
template <class V> void visit(Name& c, V& v) {
    v("value", c.value);
}
template <class V> void visit(Transform& c, V& v) {
    v("position", c.position);
    v("rotation", c.rotation);
}
template <class V> void visit(Disabled&, V&) {}
template <class V> void visit(GroupRef& c, V& v) {
    v("definition", c.definition, AssetRef{});
}
template <class V> void visit(Camera& c, V& v) {
    v("fovY", c.fovY, Angle{0.0175f, 3.0f});
    v("maxDistance", c.maxDistance, Range{1.0f, 100000.0f});
}
template <class V> void visit(ActiveCamera&, V&) {}
template <class V> void visit(SunLight& c, V& v) {
    v("color", c.color, Color{});
    v("intensity", c.intensity, Range{0.0f, 100.0f});
    v("size", c.size, Angle{0.0f, 0.7854f});
}
inline constexpr const char* kFalloffNames[] = {"By range", "Physical"};
template <class V> void visit(PointLight& c, V& v) {
    v("color", c.color, Color{});
    v("intensity", c.intensity, Range{0.0f, 100.0f});
    v("range", c.range, Range{0.0f, 1000.0f});
    v("important", c.important);
    v("size", c.size, Range{0.0f, 100.0f});
    v("falloff", c.falloff, Choices{kFalloffNames});
}
template <class V> void visit(SpotLight& c, V& v) {
    v("color", c.color, Color{});
    v("intensity", c.intensity, Range{0.0f, 1000.0f});
    v("range", c.range, Range{0.0f, 10000.0f});
    v("innerAngle", c.innerAngle, Angle{0.0f, 1.5533f});
    v("outerAngle", c.outerAngle, Angle{0.0f, 1.5533f});
    v("important", c.important);
    v("size", c.size, Range{0.0f, 100.0f});
    v("falloff", c.falloff, Choices{kFalloffNames});
}
template <class V> void visit(Scripts& c, V& v) {
    v("list", c.list);
}
template <class V> void visit(Collision& c, V& v) {
    v("solid", c.solid);
}
template <class V> void visit(Character& c, V& v) {
    v("width", c.width, Range{0.5f, 256.0f});
    v("height", c.height, Range{0.5f, 256.0f});
    v("jumpHeight", c.jumpHeight, Range{0.0f, 1000.0f});
    v("stepHeight", c.stepHeight, Range{0.0f, 64.0f});
}
template <class V> void visit(FollowCamera& c, V& v) {
    v("target", c.target, ObjectRef{});
    v("distance", c.distance, Range{0.0f, 10000.0f});
    v("height", c.height, Range{-1000.0f, 1000.0f});
    v("turnSpeed", c.turnSpeed, Angle{0.0f, 12.566371f});
    v("lowestAngle", c.lowestAngle, Angle{-1.553343f, 1.553343f});
    v("highestAngle", c.highestAngle, Angle{-1.553343f, 1.553343f});
}
template <class V> void visit(Wave& w, V& v, const std::array<const char*, 4>& names = {"height", "length", "speed", "direction"}) {
    v(names[0], w.height, Range{0.0f, 256.0f});
    v(names[1], w.length, Range{2.0f, 10000.0f});
    v(names[2], w.speed, Range{0.0f, 1000.0f});
    v(names[3], w.direction, Angle{-6.283186f, 6.283186f});
}
template <class V> void visit(Water& c, V& v) {
    v("width", c.width, Range{1.0f, 2048.0f});
    v("length", c.length, Range{1.0f, 2048.0f});
    v("depth", c.depth, Range{1.0f, 1024.0f});
    v("material", c.material, MaterialRef{});
    constexpr std::array<std::array<const char*, 4>, kWaves> kNames{{{"wave1Height", "wave1Length", "wave1Speed", "wave1Direction"},
                                                                     {"wave2Height", "wave2Length", "wave2Speed", "wave2Direction"},
                                                                     {"wave3Height", "wave3Length", "wave3Speed", "wave3Direction"},
                                                                     {"wave4Height", "wave4Length", "wave4Speed", "wave4Direction"}}};
    for (std::size_t i = 0; i < kWaves; ++i) visit(c.waves[i], v, kNames[i]);
    v("rippleStrength", c.rippleStrength, Range{0.0f, 1.0f});
    v("rippleSize", c.rippleSize, Range{4.0f, 64.0f});
    v("rippleSpeed", c.rippleSpeed, Range{0.0f, 10.0f});
}
inline constexpr const char* kParticleSourceNames[] = {"Point", "Box", "Shore"};
inline constexpr const char* kParticleContactNames[] = {"Pass through", "Stop", "Disappear"};
template <class V> void visit(ParticleEmitter& c, V& v) {
    v("source", c.source, Choices{kParticleSourceNames});
    v("boxSize", c.boxSize);
    v("water", c.water, ObjectRef{});
    v("emitting", c.emitting);
    v("rate", c.rate, Range{0.0f, 100000.0f});
    v("burst", c.burst, Range{0.0f, 16384.0f});
    v("lifetime", c.lifetime, Range{0.02f, 1000.0f});
    v("size", c.size, Range{0.05f, 64.0f});
    v("speed", c.speed, Range{0.0f, 10000.0f});
    v("direction", c.direction);
    v("spread", c.spread, Angle{0.0f, 3.141593f});
    v("gravity", c.gravity, Range{-100.0f, 100.0f});
    v("startColor", c.startColor, Color{});
    v("endColor", c.endColor, Color{});
    v("contact", c.contact, Choices{kParticleContactNames});
}
template <class V> void visit(CameraEffects& c, V& v) {
    v("exposure", c.exposure, Range{0.01f, 100.0f});
    v("automaticExposure", c.automaticExposure);
    v("exposureSpeed", c.exposureSpeed, Range{0.1f, 10.0f});
    v("lowestExposure", c.lowestExposure, Range{0.01f, 100.0f});
    v("highestExposure", c.highestExposure, Range{0.01f, 100.0f});
    v("glow", c.glow, Range{0.0f, 1.0f});
    v("glowSize", c.glowSize, Range{0.0f, 1.0f});
    v("blur", c.blur, Range{0.0f, 1.0f});
    v("focusDistance", c.focusDistance, Range{0.0f, 10000.0f});
}
template <class V> void visit(Environment& c, V& v) {
    v("sky", c.sky, Choices{kSkyKindNames});
    v("skyTop", c.skyTop, Color{});
    v("skyBottom", c.skyBottom, Color{});
    v("ambient", c.ambient, Range{0.0f, 10.0f});
    v("visibility", c.visibility, Range{0.0f, 100000.0f});
    v("hazeColor", c.hazeColor, Color{});
    v("glare", c.glare, Range{0.0f, 1.0f});
    v("fogStrength", c.fogStrength, Range{0.0f, 1.0f});
    v("fogHeight", c.fogHeight, Range{-10000.0f, 10000.0f});
    v("skyImage", c.skyImage, ImageRef{});
    v("skyBrightness", c.skyBrightness, Range{0.0f, 100.0f});
    v("skyRotation", c.skyRotation, Angle{-3.141593f, 3.141593f});
    v("timeOfDay", c.timeOfDay, Range{0.0f, 24.0f});
    v("sunHeight", c.sunHeight, Angle{0.0f, 1.570797f});
    v("north", c.north, Angle{-3.141593f, 3.141593f});
    v("air", c.air, Range{0.0f, 1.0f});
}

// Not a component, but edited, saved and validated in the same way.
template <class V> void visit(MaterialAsset& m, V& v) {
    v("albedo", m.albedo, Color{});
    v("roughness", m.roughness, Range{0.0f, 1.0f});
    v("metallic", m.metallic, Range{0.0f, 1.0f});
    v("emission", m.emission, Range{0.0f, 1000.0f});
    v("transmission", m.transmission, Range{0.0f, 1.0f});
    v("tintDistance", m.tintDistance, Range{0.01f, 10000.0f});
    v("bending", m.bending, Range{1.0f, 3.0f});
    v("frosting", m.frosting, Range{0.0f, 1.0f});
    v("castsCaustics", m.castsCaustics);
    v("lightsSurroundings", m.lightsSurroundings);
    v("layout", m.layout, Choices{kTextureLayoutNames});
    v("imageTop", m.images[std::size_t(Side::Top)], ImageRef{});
    v("imageBottom", m.images[std::size_t(Side::Bottom)], ImageRef{});
    v("imageNorth", m.images[std::size_t(Side::North)], ImageRef{});
    v("imageSouth", m.images[std::size_t(Side::South)], ImageRef{});
    v("imageEast", m.images[std::size_t(Side::East)], ImageRef{});
    v("imageWest", m.images[std::size_t(Side::West)], ImageRef{});
    v("imageSize", m.imageSize, Range{0.125f, 4096.0f});
    v("filter", m.filter, Choices{kTextureFilterNames});
    v("bumpsTop", m.bumps[std::size_t(Side::Top)], ImageRef{});
    v("bumpsBottom", m.bumps[std::size_t(Side::Bottom)], ImageRef{});
    v("bumpsNorth", m.bumps[std::size_t(Side::North)], ImageRef{});
    v("bumpsSouth", m.bumps[std::size_t(Side::South)], ImageRef{});
    v("bumpsEast", m.bumps[std::size_t(Side::East)], ImageRef{});
    v("bumpsWest", m.bumps[std::size_t(Side::West)], ImageRef{});
    v("flipBumps", m.flipBumps);
    v("roughnessTop", m.roughnessImages[std::size_t(Side::Top)], ImageRef{});
    v("roughnessBottom", m.roughnessImages[std::size_t(Side::Bottom)], ImageRef{});
    v("roughnessNorth", m.roughnessImages[std::size_t(Side::North)], ImageRef{});
    v("roughnessSouth", m.roughnessImages[std::size_t(Side::South)], ImageRef{});
    v("roughnessEast", m.roughnessImages[std::size_t(Side::East)], ImageRef{});
    v("roughnessWest", m.roughnessImages[std::size_t(Side::West)], ImageRef{});
    v("glowTop", m.glowImages[std::size_t(Side::Top)], ImageRef{});
    v("glowBottom", m.glowImages[std::size_t(Side::Bottom)], ImageRef{});
    v("glowNorth", m.glowImages[std::size_t(Side::North)], ImageRef{});
    v("glowSouth", m.glowImages[std::size_t(Side::South)], ImageRef{});
    v("glowEast", m.glowImages[std::size_t(Side::East)], ImageRef{});
    v("glowWest", m.glowImages[std::size_t(Side::West)], ImageRef{});
}

// ---- names --------------------------------------------------------------------------------------
template <class T> constexpr std::string_view componentName() = delete;
template <> constexpr std::string_view componentName<Name>() { return "Name"; }
template <> constexpr std::string_view componentName<Transform>() { return "Transform"; }
template <> constexpr std::string_view componentName<Disabled>() { return "Disabled"; }
template <> constexpr std::string_view componentName<GroupRef>() { return "GroupRef"; }
template <> constexpr std::string_view componentName<Camera>() { return "Camera"; }
template <> constexpr std::string_view componentName<ActiveCamera>() { return "ActiveCamera"; }
template <> constexpr std::string_view componentName<SunLight>() { return "SunLight"; }
template <> constexpr std::string_view componentName<PointLight>() { return "PointLight"; }
template <> constexpr std::string_view componentName<Environment>() { return "Environment"; }
template <> constexpr std::string_view componentName<SpotLight>() { return "SpotLight"; }
template <> constexpr std::string_view componentName<Scripts>() { return "Scripts"; }
template <> constexpr std::string_view componentName<Collision>() { return "Collision"; }
template <> constexpr std::string_view componentName<Character>() { return "Character"; }
template <> constexpr std::string_view componentName<FollowCamera>() { return "FollowCamera"; }
template <> constexpr std::string_view componentName<Water>() { return "Water"; }
template <> constexpr std::string_view componentName<ParticleEmitter>() { return "ParticleEmitter"; }
template <> constexpr std::string_view componentName<CameraEffects>() { return "CameraEffects"; }

// Name of the component type with the given AnyComponent index.
constexpr std::string_view componentName(std::size_t typeIndex) {
    std::string_view name = "?";
    forEachComponentType([&]<class T>(std::type_identity<T>) {
        if (componentIndex<T>() == typeIndex) name = componentName<T>();
    });
    return name;
}

} // namespace vx
