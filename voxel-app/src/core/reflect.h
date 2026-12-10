#pragma once
#include <string_view>
#include <variant>

#include "core/components.h"

// Field reflection (design §5.5): each component lists its fields once, and
// every feature that walks fields (inspector, save/load, later scripting) uses
// that list. A visitor is any callable v(name, field) or v(name, field, hint).
namespace vx {

struct Range {  // numeric limits for sliders / validation
    float min = 0.0f;
    float max = 1.0f;
};
struct Color {};    // vec3 is an RGB color
struct Degrees {};  // float is shown in degrees, stored in radians

template <class V> void visit(Name& c, V& v) { v("name", c.value); }
template <class V> void visit(Hierarchy& c, V& v) {
    v("parent", c.parent);
    v("order", c.order);
}
template <class V> void visit(Transform& c, V& v) {
    v("position", c.position);
    v("rotation", c.rotation);
    v("scale", c.scale, Range{0.001f, 1000.0f});
}
template <class V> void visit(Disabled&, V&) {}
template <class V> void visit(VoxelModelRef& c, V& v) { v("model", c.model); }
template <class V> void visit(Camera& c, V& v) {
    v("fovY", c.fovY, Degrees{});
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
    v("ambient", c.ambient, Range{0.0f, 4.0f});
    v("maxSteps", c.maxSteps);
}

template <class T> constexpr std::string_view componentName();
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

// Compile-time coverage: every AnyComponent alternative has visit() and a name.
namespace detail {
struct NullVisitor {
    template <class... A>
    void operator()(A&&...) {}
};
template <class T>
concept Reflected = requires(T& c, NullVisitor& v) {
    visit(c, v);
    componentName<T>();
};
template <class... T>
constexpr bool allReflected(std::variant<T...>*) {
    return (Reflected<T> && ...);
}
}  // namespace detail
static_assert(detail::allReflected(static_cast<AnyComponent*>(nullptr)),
              "every AnyComponent alternative needs visit() and componentName()");

}  // namespace vx
