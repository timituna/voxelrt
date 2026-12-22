// Field reflection (design 5.5, ADR-0022): each component lists its fields once, and every feature
// that walks fields (inspector and validation in v1, save/load in v2, scripting later) uses the list.
//
// A visitor is any object callable as v(name, field) and v(name, field, attribute).
#pragma once

#include "core/components.h"

#include <string_view>

namespace vx {

// ---- attributes: how a field may be edited and which values are valid ---------------------------
struct Range { // inclusive
    float min, max;
};
struct Color {};     // linear RGB, components >= 0
struct Angle {       // stored in radians, shown in degrees
    float min, max;
};
struct EntityRef {}; // Uuid of an entity; zero = none
struct AssetRef {};  // Uuid of a voxel model asset; zero = none

// ---- field lists --------------------------------------------------------------------------------
template <class V> void visit(Name& c, V& v) {
    v("value", c.value);
}
template <class V> void visit(Hierarchy& c, V& v) {
    v("parent", c.parent, EntityRef{});
    v("order", c.order);
}
template <class V> void visit(Transform& c, V& v) {
    v("position", c.position);
    v("rotation", c.rotation);
    v("scale", c.scale, Range{0.001f, 1000.0f});
}
template <class V> void visit(Disabled&, V&) {}
template <class V> void visit(VoxelModelRef& c, V& v) {
    v("model", c.model, AssetRef{});
}
template <class V> void visit(Camera& c, V& v) {
    v("fovY", c.fovY, Angle{0.0175f, 3.0f});
    v("maxDistance", c.maxDistance, Range{1.0f, 100000.0f});
}
template <class V> void visit(ActiveCamera&, V&) {}
template <class V> void visit(SunLight& c, V& v) {
    v("color", c.color, Color{});
    v("intensity", c.intensity, Range{0.0f, 100.0f});
}
template <class V> void visit(PointLight& c, V& v) {
    v("color", c.color, Color{});
    v("intensity", c.intensity, Range{0.0f, 100.0f});
    v("range", c.range, Range{0.0f, 1000.0f});
}
template <class V> void visit(Environment& c, V& v) {
    v("skyTop", c.skyTop, Color{});
    v("skyBottom", c.skyBottom, Color{});
    v("ambient", c.ambient, Range{0.0f, 10.0f});
    v("maxSteps", c.maxSteps, Range{1.0f, 4096.0f});
}

// ---- names --------------------------------------------------------------------------------------
template <class T> constexpr std::string_view componentName() = delete;
template <> constexpr std::string_view componentName<Name>() { return "Name"; }
template <> constexpr std::string_view componentName<Hierarchy>() { return "Hierarchy"; }
template <> constexpr std::string_view componentName<Transform>() { return "Transform"; }
template <> constexpr std::string_view componentName<Disabled>() { return "Disabled"; }
template <> constexpr std::string_view componentName<VoxelModelRef>() { return "VoxelModelRef"; }
template <> constexpr std::string_view componentName<Camera>() { return "Camera"; }
template <> constexpr std::string_view componentName<ActiveCamera>() { return "ActiveCamera"; }
template <> constexpr std::string_view componentName<SunLight>() { return "SunLight"; }
template <> constexpr std::string_view componentName<PointLight>() { return "PointLight"; }
template <> constexpr std::string_view componentName<Environment>() { return "Environment"; }

// Name of the component type with the given AnyComponent index.
constexpr std::string_view componentName(std::size_t typeIndex) {
    std::string_view name = "?";
    forEachComponentType([&]<class T>(std::type_identity<T>) {
        if (componentIndex<T>() == typeIndex) name = componentName<T>();
    });
    return name;
}

} // namespace vx
