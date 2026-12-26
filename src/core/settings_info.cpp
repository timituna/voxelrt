#include "core/settings_info.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <format>
#include <map>

namespace vx {
namespace {

constexpr SettingInfo kInfos[]{
    {"resolution", "Resolution", "Output size", "The size of the picture in pixels. Independent of the size of the window: the picture is scaled to fit.", nullptr, true},
    {"automaticScale", "Resolution", "Automatic scale", "Computes fewer pixels when the graphics card is too slow for the chosen frame rate, and more when it has time left. "
     "It changes nothing but the render scale, so a heavy scene can still run slower than that."},
    {"renderScale", "Resolution", "Render scale", "How many pixels are computed before the upscaler makes the picture out of them, in percent of its width and height."},
    {"targetFps", "Resolution", "Frame rate", "What the automatic scale aims for, in frames per second."},
    {"matchRefreshRate", "Resolution", "Match display", "Aims for the refresh rate of the display instead."},
    {"lowestScale", "Resolution", "Lowest scale", "The automatic scale does not go below this, in percent."},
    {"highestScale", "Resolution", "Highest scale", "The automatic scale does not go above this, in percent."},
    {"upscaler", "Resolution", "Upscaler", "Simple: uses only the current frame. Temporal: also uses the frames before it, so that edges are smooth and details stay sharp.", "upscaler", true},
    {"sharpness", "Resolution", "Sharpness", "Sharpens the picture after the upscaler.", "finish"},
    {"samplesPerPixel", "Resolution", "Samples per pixel", "How many rays each pixel gets in every frame. The cost rises in proportion. A picture that stands still becomes smooth by itself."},
    {"shadows", "Light", "Shadows", "Hard: one ray for each light. Off: light goes through walls.", "light"},
    {"maxLights", "Light", "Lights", "How many point lights and spotlights are used: first those that are marked as important, then the ones nearest to the camera. Each one costs a ray per pixel.", "light"},
    {"ambientOcclusion", "Light", "Ambient occlusion", "Corners and narrow places get less light from the sky. One ray per pixel.", "light", true},
    {"aoDistance", "Light", "Occlusion distance", "How far away something can still darken a place, in voxels."},
    {"aoStrength", "Light", "Occlusion strength", "How dark closed in places become."},
    {"filterLight", "Noise", "Filter light", "Smooths the grain of ambient occlusion across faces, without touching edges and textures.", "filter", true},
    {"filterStrength", "Noise", "Filter strength", "Each step reaches twice as far.", "filter"},
    {"waterShadows", "Glass and water", "Surface shadows", "Shadows of highlights on the surface of glass and water. Light that falls through them has shadows in any case.", "first surfaces", true},
    {"maxTransparentSurfaces", "Glass and water", "Surfaces per ray", "How many transparent surfaces a ray passes through. Behind that, glass is drawn as opaque.", "first surfaces"},
    {"reflections", "Reflections", "Reflections", "Surfaces show what is around them. Without it, they reflect only the colour of the sky.", "reflections", true},
    {"blurryReflections", "Reflections", "Blurry", "Rough surfaces reflect in many directions. It looks grainy while something moves.", "reflections", true},
    {"reflectionRoughness", "Reflections", "Highest roughness", "Surfaces that are rougher reflect only the colour of the sky.", "reflections"},
    {"colourImages", "Surface detail", "Colour images", "Draws the images of materials."},
    {"maxSteps", "Tracing", "Steps per ray", "How many cells a ray may visit before it gives up. Lower is faster, but distant voxels disappear."},
    {"lightCutoff", "Tracing", "Skip weak light", "How much light behind glass and water may be left out because it is hard to see. Higher is faster."},
};

struct Kept { // the fields that a preset leaves alone
    static constexpr std::string_view kFields[] = {"resolution", "automaticScale", "renderScale", "targetFps", "matchRefreshRate"};
};

struct TextSetter { // visits the fields and sets the one with this name
    std::string_view name, text;
    std::string& problem;
    bool found = false;

    bool isIt(const char* field) { return !found && isSameName(field, name) && (found = true); }

    void operator()(const char* field, bool& value) {
        if (!isIt(field)) return;
        const bool isOn = isSameName(text, "on") || isSameName(text, "true"), isOff = isSameName(text, "off") || isSameName(text, "false");
        if (isOn || isOff) value = isOn;
        else problem = std::format("'{}' is not on or off", text);
    }
    template <class T> void number(T& value, Range range) {
        T read{};
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), read);
        if (error == std::errc{} && end == text.data() + text.size() && float(read) >= range.min && float(read) <= range.max) value = read;
        else problem = std::format("'{}' is not a number from {} to {}", text, range.min, range.max);
    }
    void operator()(const char* field, uint32_t& value, Range range) {
        if (isIt(field)) number(value, range);
    }
    void operator()(const char* field, float& value, Range range) {
        if (isIt(field)) number(value, range);
    }
    void operator()(const char* field, uint32_t& value, OneOf choices) {
        if (!isIt(field)) return;
        std::string all;
        for (const unsigned choice : choices.values) {
            if (std::to_string(choice) == text) {
                value = choice;
                return;
            }
            all += std::format("{}{}", all.empty() ? "" : ", ", choice);
        }
        problem = std::format("'{}' is not one of {}", text, all);
    }
    template <class E> void operator()(const char* field, E& value, Choices choices) {
        if (!isIt(field)) return;
        std::string all;
        for (std::size_t i = 0; i < choices.names.size(); ++i) {
            if (isSameName(choices.names[i], text)) {
                value = static_cast<E>(i);
                return;
            }
            all += std::format("{}{}", all.empty() ? "" : ", ", choices.names[i]);
        }
        problem = std::format("'{}' is not one of {}", text, all);
    }
};

struct ByName { // the address of each field
    std::map<std::string_view, std::pair<void*, std::size_t>> fields;
    template <class F, class... Attribute> void operator()(const char* name, F& field, Attribute&&...) { fields.emplace(name, std::pair{static_cast<void*>(&field), sizeof(F)}); }
};

} // namespace

std::span<const SettingInfo> settingInfos() { return kInfos; }

const SettingInfo* settingInfo(std::string_view field) {
    const auto it = std::ranges::find_if(kInfos, [&](const SettingInfo& info) { return field == info.field; });
    return it == std::end(kInfos) ? nullptr : it;
}

std::string whyUnused(const RenderSettings& s, std::string_view field) {
    const auto isOneOf = [&](std::initializer_list<std::string_view> fields) { return std::ranges::find(fields, field) != fields.end(); };
    if (field == "renderScale" && s.automaticScale) return "The scale is chosen automatically.";
    if (isOneOf({"targetFps", "matchRefreshRate", "lowestScale", "highestScale"}) && !s.automaticScale) return "Needs \"Automatic scale\".";
    if (field == "targetFps" && s.matchRefreshRate) return "The display decides, see \"Match display\".";
    if (isOneOf({"aoDistance", "aoStrength"}) && !s.ambientOcclusion) return "Needs \"Ambient occlusion\".";
    if (field == "filterLight" && !s.ambientOcclusion) return "There is nothing to smooth without \"Ambient occlusion\".";
    if (field == "filterStrength" && (!s.filterLight || !s.ambientOcclusion)) return "Needs \"Filter light\".";
    if (field == "waterShadows" && s.shadows == Shadows::Off) return "Needs \"Shadows\".";
    if (isOneOf({"blurryReflections", "reflectionRoughness"}) && !s.reflections) return "Needs \"Reflections\".";
    return {};
}

bool isPartOfPreset(std::string_view field) { return std::ranges::find(Kept::kFields, field) == std::end(Kept::kFields); }

RenderSettings presetOf(RenderMode, Preset preset) {
    RenderSettings s;
    switch (preset) {
    case Preset::Low:
        s.lowestScale = 50;
        s.highestScale = 75;
        s.maxLights = 4;
        s.filterStrength = 3;
        s.maxTransparentSurfaces = 4;
        s.maxSteps = 384;
        s.lightCutoff = LightCutoff::High;
        break;
    case Preset::Medium: break;
    case Preset::High:
        s.lowestScale = 75;
        s.maxLights = 12;
        s.waterShadows = WaterShadows::One;
        s.reflections = true;
        s.maxSteps = 768;
        break;
    case Preset::Ultra:
        s.lowestScale = 100;
        s.maxLights = 24;
        s.waterShadows = WaterShadows::All;
        s.maxTransparentSurfaces = 16;
        s.reflections = true;
        s.maxSteps = 1024;
        s.lightCutoff = LightCutoff::Low;
        break;
    }
    return s;
}

void apply(const RenderSettings& preset, RenderSettings& settings) {
    RenderSettings source = preset;
    ByName from, to;
    visit(source, from);
    visit(settings, to);
    for (const auto& [name, field] : from.fields)
        if (isPartOfPreset(name)) std::memcpy(to.fields.at(name).first, field.first, field.second);
}

std::optional<Preset> matchingPreset(RenderMode mode, const RenderSettings& settings) {
    for (const Preset preset : {Preset::Low, Preset::Medium, Preset::High, Preset::Ultra}) {
        RenderSettings with = settings;
        apply(presetOf(mode, preset), with);
        if (with == settings) return preset;
    }
    return std::nullopt;
}

bool setByText(RenderSettings& settings, std::string_view name, std::string_view value, std::string& problem) {
    TextSetter setter{name, value, problem};
    visit(settings, setter);
    if (!setter.found) problem = std::format("there is no setting '{}'", name);
    return setter.found && problem.empty();
}

bool isSameName(std::string_view a, std::string_view b) {
    const auto next = [](std::string_view text, std::size_t& i) -> int {
        while (i < text.size() && (text[i] == '_' || text[i] == ' ')) ++i;
        return i < text.size() ? std::tolower(static_cast<unsigned char>(text[i++])) : -1;
    };
    for (std::size_t i = 0, j = 0;;) {
        const int left = next(a, i), right = next(b, j);
        if (left != right) return false;
        if (left == -1) return true;
    }
}

} // namespace vx
