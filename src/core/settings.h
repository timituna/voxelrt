// Graphics options (design v2 3.1, ADR-0025): plain data that belongs to the user and their machine, not
// to the project. The settings tab, the settings file and "Reset to defaults" are all generated from
// visit(). A renderer constant that a user could reasonably want to tune belongs here, not in a shader.
#pragma once

#include "core/attributes.h"

#include <cstdint>
#include <cstring>
#include <type_traits>
#include <utility>
#include <vector>

namespace vx {

enum class RenderResolution : uint32_t { R720p, R1080p, MatchViewport };
inline constexpr const char* kRenderResolutionNames[] = {"720p", "1080p", "Match viewport"}; // also used in the file

inline constexpr uint32_t kSampleCounts[] = {1, 2, 4, 8, 16};

struct RenderSettings {
    RenderResolution resolution = RenderResolution::R720p;
    uint32_t samplesPerPixel = 1; // in every frame. The cost rises in proportion
    bool reflections = false;
    uint32_t maxSteps = 512; // DDA step limit per ray
    uint32_t maxTransparentSurfaces = 8; // per ray; the next one is drawn as opaque
    uint32_t maxLights = 8;  // point lights and spotlights; important ones first, then those near the camera
    bool operator==(const RenderSettings&) const = default;
};
struct DisplaySettings {
    bool vsync = true;
    bool operator==(const DisplaySettings&) const = default;
};
struct GraphicsSettings {
    RenderSettings render;
    DisplaySettings display;
    bool operator==(const GraphicsSettings&) const = default;
};

template <class V> void visit(RenderSettings& s, V& v) {
    v("resolution", s.resolution, Choices{kRenderResolutionNames});
    v("samplesPerPixel", s.samplesPerPixel, OneOf{kSampleCounts});
    v("reflections", s.reflections);
    v("maxSteps", s.maxSteps, Range{16.0f, 4096.0f});
    v("maxTransparentSurfaces", s.maxTransparentSurfaces, Range{1.0f, 32.0f});
    v("maxLights", s.maxLights, Range{1.0f, 64.0f});
}
template <class V> void visit(DisplaySettings& s, V& v) {
    v("vsync", s.vsync);
}

struct FieldCollector { // address and size of every visited field
    std::vector<std::pair<void*, std::size_t>> fields;
    template <class F, class... Attribute> void operator()(const char*, F& field, Attribute&&...) {
        static_assert(std::is_trivially_copyable_v<F>);
        fields.push_back({&field, sizeof(F)});
    }
};

// Copies the fields that differ between `before` and `after` into `target`, and leaves the others alone.
template <class T> void copyChangedFields(T before, T after, T& target) {
    FieldCollector old, now, out;
    visit(before, old);
    visit(after, now);
    visit(target, out);
    for (std::size_t i = 0; i < now.fields.size(); ++i) {
        const auto [source, size] = now.fields[i];
        if (std::memcmp(old.fields[i].first, source, size) != 0) std::memcpy(out.fields[i].first, source, size);
    }
}

} // namespace vx
