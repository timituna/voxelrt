// Graphics options (design v2 3.1, ADR-0025): plain data that belongs to the user and their machine, not
// to the project. The settings tab, the settings file and "Reset to defaults" are all generated from
// visit(). A renderer constant that a user could reasonably want to tune belongs here, not in a shader.
#pragma once

#include "core/attributes.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace vx {

enum class RenderResolution : uint32_t { R720p, R1080p, R1440p, R4K, MatchViewport };
inline constexpr const char* kRenderResolutionNames[] = {"720p", "1080p", "1440p", "4K", "Match viewport"}; // all names are also used in the file
enum class Upscaler : uint32_t { Simple, Temporal };
inline constexpr const char* kUpscalerNames[] = {"Simple", "Temporal"};
enum class Shadows : uint32_t { Off, Hard, Soft };
inline constexpr const char* kShadowsNames[] = {"Off", "Hard", "Soft"};
enum class OtherLights : uint32_t { All, Random };
inline constexpr const char* kOtherLightsNames[] = {"All, up to a limit", "Chosen at random"};
enum class GlassWays : uint32_t { One, Both };
inline constexpr const char* kGlassWaysNames[] = {"One", "Both"};
enum class WaterShadows : uint32_t { None, One, All };
inline constexpr const char* kWaterShadowsNames[] = {"None", "One light", "All lights"};
enum class LightCutoff : uint32_t { Low, Medium, High };
inline constexpr const char* kLightCutoffNames[] = {"Low", "Medium", "High"};
enum class RenderMode : uint32_t { Fast, PathTraced };
inline constexpr const char* kRenderModeNames[] = {"Fast", "Path traced"};
enum class Preset : uint32_t { Low, Medium, High, Ultra };
inline constexpr const char* kPresetNames[] = {"Low", "Medium", "High", "Ultra"};

inline constexpr uint32_t kSampleCounts[] = {1, 2, 4, 8, 16};
enum class HazeGrid : uint32_t { Coarse, Medium, Fine };
inline constexpr const char* kHazeGridNames[] = {"Coarse", "Medium", "Fine"};
inline constexpr uint32_t kHazeFrames[] = {1, 2, 4, 8, 16};
inline constexpr uint32_t kCausticSizes[] = {128, 256, 512};
inline constexpr uint32_t kPhotonCounts[] = {50000, 100000, 250000, 500000, 1000000};

// Everything that costs time or changes the picture can be adjusted (design v4 3.1). What each field means for the user, its
// group and what it needs is in settings_info.h. The initial values are those of Fast mode with the preset "Medium".
struct RenderSettings {
    RenderResolution resolution = RenderResolution::R1080p; // of the picture. It is made of fewer pixels than that:
    bool automaticScale = true;   // renderScale does not count then
    uint32_t renderScale = 100;   // of the width and the height, in percent
    uint32_t targetFps = 60;
    bool matchRefreshRate = false; // of the display, instead of targetFps
    uint32_t lowestScale = 67, highestScale = 100;
    Upscaler upscaler = Upscaler::Temporal;
    float sharpness = 0.3f;
    uint32_t samplesPerPixel = 1; // in every frame. The cost rises in proportion

    Shadows shadows = Shadows::Hard;
    uint32_t mainLamps = 3;  // of those that are marked as important: they get a shadow of their own, and show their beam
    OtherLights otherLights = OtherLights::All;
    uint32_t maxLights = 8;  // point lights and spotlights, with the main ones; important ones first, then those near the camera
    uint32_t lightSamples = 1; // for each pixel, if they are chosen at random
    uint32_t bounces = 0;
    bool guessBounces = true; // what more of them would add
    bool glowLights = false; // voxels with emission light their surroundings
    bool ambientOcclusion = true;
    uint32_t aoDistance = 48; // voxels
    float aoStrength = 1.0f;

    bool limitDots = true;   // of light that bounced

    bool filterLight = true;
    bool filterReflections = true;
    bool filterShadows = true;
    uint32_t filterStrength = 2; // how often: each time reaches twice as far
    uint32_t historyFrames = 0;  // that are reused at most
    uint32_t extraPaths = 0;     // where there are none yet

    bool bending = false;
    bool frosting = false;
    bool ripples = false;
    GlassWays glassWays = GlassWays::One;
    WaterShadows waterShadows = WaterShadows::None; // of light on the surface of glass and water
    bool caustics = false;       // of water with ripples
    uint32_t causticSize = 256;  // edge of a map of them
    bool glassCaustics = false;  // of glass and metal, by photons
    uint32_t photons = 250000;   // in each frame
    uint32_t photonDistance = 128; // voxels from the camera, of what gets some
    uint32_t maxTransparentSurfaces = 8; // per ray; the next one is drawn as opaque

    bool reflections = false;
    bool blurryReflections = false; // on rough surfaces: they need many samples
    float reflectionRoughness = 0.5f; // the highest that still gets a ray

    bool haze = true;        // if the scene has some
    bool beams = true;       // of the main lights in it
    HazeGrid hazeGrid = HazeGrid::Coarse; // how well things throw shadows in them
    uint32_t hazeFrames = 8; // until every part of the grid has been looked at again

    // What the camera of the scene has, see CameraEffects:
    bool automaticExposure = true;
    float fixedExposure = 1.0f; // instead of it
    bool glow = true;
    bool backgroundBlur = true;

    bool colourImages = true;
    bool bumpImages = true;
    bool roughnessImages = true;
    bool glowImages = true;

    uint32_t maxSteps = 512; // DDA step limit per ray
    LightCutoff lightCutoff = LightCutoff::Medium;

    // Whether light follows paths from surface to surface. Otherwise the quick passes of Fast mode do everything.
    constexpr bool usesPaths() const { return bounces > 0 || glowLights || otherLights == OtherLights::Random; }
    bool operator==(const RenderSettings&) const = default;
};
// What Path traced mode starts with.
constexpr RenderSettings pathTracedSettings() {
    RenderSettings s;
    s.targetFps = 30;
    s.lowestScale = 50;
    s.shadows = Shadows::Soft;
    s.otherLights = OtherLights::Random;
    s.bounces = 2;
    s.glowLights = true;
    s.filterStrength = 4;
    s.historyFrames = 32;
    s.extraPaths = 3;
    s.bending = s.frosting = s.ripples = true;
    s.waterShadows = WaterShadows::One;
    s.hazeGrid = HazeGrid::Medium;
    s.reflections = s.blurryReflections = true;
    s.reflectionRoughness = 1.0f;
    s.lightCutoff = LightCutoff::Low;
    return s;
}
// Large still pictures with many samples (design v4 4).
enum class CaptureFormat : uint32_t { Png, Hdr };
inline constexpr const char* kCaptureFormatNames[] = {"PNG", "HDR"};
constexpr RenderSettings captureSettings() {
    RenderSettings s = pathTracedSettings();
    s.limitDots = s.guessBounces = false;
    s.waterShadows = WaterShadows::All;
    s.caustics = true;
    s.causticSize = 512;
    s.glassCaustics = true;
    s.photons = 1000000;
    s.photonDistance = 1024;
    s.maxTransparentSurfaces = 32;
    s.maxSteps = 4096;
    return s;
}
struct CaptureSettings {
    uint32_t width = 1920, height = 1080;
    uint32_t samples = 512;  // of each pixel; 0: until the user stops it
    uint32_t bounces = 8;    // instead of those in `render`
    CaptureFormat format = CaptureFormat::Png;
    bool denoise = false;    // takes out the grain that is left at the end
    RenderSettings render = captureSettings(); // the parts about light and materials
    bool operator==(const CaptureSettings&) const = default;
};
struct DisplaySettings {
    bool vsync = true;
    bool operator==(const DisplaySettings&) const = default;
};
struct UserPreset { // that the user has saved under a name
    std::string name;
    RenderMode mode = RenderMode::Fast;
    RenderSettings settings;
    bool operator==(const UserPreset&) const = default;
};
struct GraphicsSettings {
    RenderMode mode = RenderMode::Fast;
    RenderSettings fast, pathTraced = pathTracedSettings(); // each mode remembers its own values
    DisplaySettings display;
    CaptureSettings capture;
    std::vector<UserPreset> presets;

    RenderSettings& of(RenderMode which) { return which == RenderMode::Fast ? fast : pathTraced; }
    const RenderSettings& of(RenderMode which) const { return which == RenderMode::Fast ? fast : pathTraced; }
    RenderSettings& render() { return of(mode); } // of the current mode
    const RenderSettings& render() const { return of(mode); }
    bool operator==(const GraphicsSettings&) const = default;
};

template <class V> void visit(RenderSettings& s, V& v) {
    v("resolution", s.resolution, Choices{kRenderResolutionNames});
    v("automaticScale", s.automaticScale);
    v("renderScale", s.renderScale, Range{33.0f, 100.0f});
    v("targetFps", s.targetFps, Range{10.0f, 500.0f});
    v("matchRefreshRate", s.matchRefreshRate);
    v("lowestScale", s.lowestScale, Range{33.0f, 100.0f});
    v("highestScale", s.highestScale, Range{33.0f, 100.0f});
    v("upscaler", s.upscaler, Choices{kUpscalerNames});
    v("sharpness", s.sharpness, Range{0.0f, 1.0f});
    v("samplesPerPixel", s.samplesPerPixel, OneOf{kSampleCounts});
    v("shadows", s.shadows, Choices{kShadowsNames});
    v("mainLamps", s.mainLamps, Range{0.0f, 16.0f});
    v("otherLights", s.otherLights, Choices{kOtherLightsNames});
    v("maxLights", s.maxLights, Range{1.0f, 64.0f});
    v("lightSamples", s.lightSamples, Range{1.0f, 8.0f});
    v("bounces", s.bounces, Range{0.0f, 8.0f});
    v("guessBounces", s.guessBounces);
    v("glowLights", s.glowLights);
    v("ambientOcclusion", s.ambientOcclusion);
    v("aoDistance", s.aoDistance, Range{1.0f, 512.0f});
    v("aoStrength", s.aoStrength, Range{0.0f, 1.0f});
    v("limitDots", s.limitDots);
    v("filterLight", s.filterLight);
    v("filterReflections", s.filterReflections);
    v("filterShadows", s.filterShadows);
    v("filterStrength", s.filterStrength, Range{1.0f, 5.0f});
    v("historyFrames", s.historyFrames, Range{0.0f, 64.0f});
    v("extraPaths", s.extraPaths, Range{0.0f, 3.0f});
    v("bending", s.bending);
    v("frosting", s.frosting);
    v("ripples", s.ripples);
    v("glassWays", s.glassWays, Choices{kGlassWaysNames});
    v("waterShadows", s.waterShadows, Choices{kWaterShadowsNames});
    v("caustics", s.caustics);
    v("causticSize", s.causticSize, OneOf{kCausticSizes});
    v("glassCaustics", s.glassCaustics);
    v("photons", s.photons, OneOf{kPhotonCounts});
    v("photonDistance", s.photonDistance, Range{16.0f, 1024.0f});
    v("maxTransparentSurfaces", s.maxTransparentSurfaces, Range{1.0f, 32.0f});
    v("reflections", s.reflections);
    v("blurryReflections", s.blurryReflections);
    v("reflectionRoughness", s.reflectionRoughness, Range{0.0f, 1.0f});
    v("haze", s.haze);
    v("beams", s.beams);
    v("hazeGrid", s.hazeGrid, Choices{kHazeGridNames});
    v("hazeFrames", s.hazeFrames, OneOf{kHazeFrames});
    v("automaticExposure", s.automaticExposure);
    v("fixedExposure", s.fixedExposure, Range{0.05f, 20.0f});
    v("glow", s.glow);
    v("backgroundBlur", s.backgroundBlur);
    v("colourImages", s.colourImages);
    v("bumpImages", s.bumpImages);
    v("roughnessImages", s.roughnessImages);
    v("glowImages", s.glowImages);
    v("maxSteps", s.maxSteps, Range{16.0f, 4096.0f});
    v("lightCutoff", s.lightCutoff, Choices{kLightCutoffNames});
}
template <class V> void visit(CaptureSettings& s, V& v) {
    v("width", s.width, Range{16.0f, 7680.0f});
    v("height", s.height, Range{16.0f, 7680.0f});
    v("samples", s.samples, Range{0.0f, 1000000.0f});
    v("bounces", s.bounces, Range{0.0f, 32.0f});
    v("format", s.format, Choices{kCaptureFormatNames});
    v("denoise", s.denoise);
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
