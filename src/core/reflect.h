#pragma once
#include "core/components.h"
#include <string_view>

namespace vx {

struct Range { float min = 0.0f; float max = 1.0f; };
struct Color {};

template <class T> constexpr std::string_view componentName();
template <> constexpr std::string_view componentName<Name>()          { return "Name"; }
template <> constexpr std::string_view componentName<Hierarchy>()     { return "Hierarchy"; }
template <> constexpr std::string_view componentName<Transform>()     { return "Transform"; }
template <> constexpr std::string_view componentName<Disabled>()      { return "Disabled"; }
template <> constexpr std::string_view componentName<VoxelModelRef>() { return "VoxelModelRef"; }
template <> constexpr std::string_view componentName<Camera>()        { return "Camera"; }
template <> constexpr std::string_view componentName<ActiveCamera>()  { return "ActiveCamera"; }
template <> constexpr std::string_view componentName<SunLight>()      { return "SunLight"; }
template <> constexpr std::string_view componentName<PointLight>()    { return "PointLight"; }
template <> constexpr std::string_view componentName<Environment>()   { return "Environment"; }

template <class V> void visit(Name& c, V& v)          { v("value", c.value); }
template <class V> void visit(Hierarchy& c, V& v)     { v("parent", c.parent); v("order", c.order); }
template <class V> void visit(Transform& c, V& v) {
    v("position", c.position);
    v("rotation", c.rotation);
    v("scale",    c.scale, Range{0.001f, 1000.0f});
}
template <class V> void visit(Disabled&, V&)          {}
template <class V> void visit(VoxelModelRef& c, V& v) { v("model", c.model); }
template <class V> void visit(Camera& c, V& v) {
    v("fovY",        c.fovY,        Range{0.1f, 3.0f});
    v("maxDistance", c.maxDistance, Range{1.0f, 10000.0f});
}
template <class V> void visit(ActiveCamera&, V&)      {}
template <class V> void visit(SunLight& c, V& v) {
    v("color",     c.color,     Color{});
    v("intensity", c.intensity, Range{0.0f, 50.0f});
}
template <class V> void visit(PointLight& c, V& v) {
    v("color",     c.color,     Color{});
    v("intensity", c.intensity, Range{0.0f, 100.0f});
    v("range",     c.range,     Range{0.0f, 1000.0f});
}
template <class V> void visit(Environment& c, V& v) {
    v("skyTop",    c.skyTop,    Color{});
    v("skyBottom", c.skyBottom, Color{});
    v("ambient",   c.ambient,   Range{0.0f, 5.0f});
    v("maxSteps",  c.maxSteps);
}

} // namespace vx