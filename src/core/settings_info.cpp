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
    {"shadows", "Light", "Shadows", "Hard: one ray for each light. Soft: they get wider with the distance, depending on the size of the light. In Fast mode that is grainy. Off: light goes through walls."},
    {"mainLamps", "Light", "Main lamps", "How many of the lamps that are marked as important get a shadow of their own, which is never grainy or late, and show their beam in haze. Each one costs a ray per pixel."},
    {"otherLights", "Light", "Other lights", "All, up to a limit: each one costs a ray per pixel. Chosen at random: the cost is the same with ten lamps and with a thousand."},
    {"maxLights", "Light", "Lights", "How many point lights and spotlights are used: first those that are marked as important, then the ones nearest to the camera. Each one costs a ray per pixel."},
    {"lightSamples", "Light", "Random lights", "How many of the other lights are chosen for each pixel. More means less grain."},
    {"bounces", "Light", "Bounces", "How often light goes on from one surface to the next. 0: light from the sky is only guessed. Each bounce costs about two rays per pixel."},
    {"guessBounces", "Light", "Guess further bounces", "Adds a little light in place of the bounces that are not followed. Off: closed rooms are darker."},
    {"glowLights", "Light", "Glowing voxels", "Voxels that glow light their surroundings, if their material says so."},
    {"ambientOcclusion", "Light", "Ambient occlusion", "Corners and narrow places get less light from the sky. One ray per pixel.", "light", true},
    {"aoDistance", "Light", "Occlusion distance", "How far away something can still darken a place, in voxels."},
    {"aoStrength", "Light", "Occlusion strength", "How dark closed in places become."},
    {"limitDots", "Light", "Limit bright dots", "Cuts off very bright light that random paths find now and then. It loses a little light."},
    {"filterLight", "Noise", "Filter light", "Smooths the grain of ambient occlusion and bounced light across faces, without touching edges and textures.", "filter", true},
    {"filterReflections", "Noise", "Filter reflections", "Smooths the grain of blurry reflections.", "filter"},
    {"filterShadows", "Noise", "Filter shadows", "Smooths the grain of soft shadows.", "shadow filter"},
    {"filterStrength", "Noise", "Filter strength", "Each step reaches twice as far.", "filter"},
    {"historyFrames", "Noise", "Earlier frames", "How many earlier frames are used again at most. More means less grain, and light that changes more slowly.", "history"},
    {"extraPaths", "Noise", "Extra paths", "How many more paths a pixel gets where no earlier frame can help, such as behind something that has moved."},
    {"bending", "Glass and water", "Bending", "Light changes its direction in glass and water, if the material says so."},
    {"frosting", "Glass and water", "Frosted glass", "Glass with frosting blurs what is behind it."},
    {"ripples", "Glass and water", "Ripples", "Small waves on the surface of water."},
    {"glassWays", "Glass and water", "Ways per pixel", "One: each pixel shows either what is reflected or what is behind the glass, in turns, and the filter joins them. Both: slower, with less grain."},
    {"waterShadows", "Glass and water", "Surface shadows", "Shadows of highlights on the surface of glass and water. Light that falls through them has shadows in any case.", "first surfaces", true},
    {"caustics", "Glass and water", "Caustics", "Ripples gather the light of the sun and of main lamps into bright patterns on what is under water.", "caustics", true},
    {"causticSize", "Glass and water", "Caustics detail", "How sharp these patterns can be.", "caustics"},
    {"glassCaustics", "Glass and water", "Caustics of glass and metal", "Experimental: glass and shiny metal throw bright patterns, too. Clear lines need a bump image on the material. It can be grainy while something moves.", "photons", true},
    {"photons", "Glass and water", "Photons", "How many bits of light are sent to glass and metal in every frame. More means less grain.", "photons"},
    {"photonDistance", "Glass and water", "Distance of these caustics", "How far away from the camera glass and metal still throw patterns, in voxels. Nearby ones get clearer if it is small.", "photons"},
    {"maxTransparentSurfaces", "Glass and water", "Surfaces per ray", "How many transparent surfaces a ray passes through. Behind that, glass is drawn as opaque.", "first surfaces"},
    {"reflections", "Reflections", "Reflections", "Surfaces show what is around them. Without it, they reflect only the colour of the sky.", "reflections", true},
    {"blurryReflections", "Reflections", "Blurry", "Rough surfaces reflect in many directions. It looks grainy while something moves.", "reflections", true},
    {"reflectionRoughness", "Reflections", "Highest roughness", "Surfaces that are rougher reflect only the colour of the sky.", "reflections"},
    {"haze", "Haze", "Haze", "Shows the haze and fog of the scene settings.", "haze", true},
    {"beams", "Haze", "Beams", "The sun and main lamps show their beams in haze.", "haze", true},
    {"hazeGrid", "Haze", "Grid", "How exactly things throw shadows into beams.", "haze grid"},
    {"hazeFrames", "Haze", "Frames per update", "After how many frames every part of the grid has been looked at again. More is faster, but shadows in beams are later.", "haze grid"},
    {"automaticExposure", "Camera", "Automatic exposure", "The picture gets brighter in the dark and darker in bright light, if the camera of the scene wants that.", "exposure", true},
    {"fixedExposure", "Camera", "Fixed exposure", "How bright the picture is instead."},
    {"glow", "Camera", "Glow", "Light spreads around what is very bright, if the camera of the scene wants that.", "glow", true},
    {"backgroundBlur", "Camera", "Background blur", "What is nearer or farther than the focus gets blurred, if the camera of the scene wants that.", "background blur", true},
    {"colourImages", "Surface detail", "Colour images", "Draws the images of materials."},
    {"bumpImages", "Surface detail", "Bump images", "Light falls on fine relief that materials have as an image."},
    {"roughnessImages", "Surface detail", "Roughness images", "Materials can have shiny and dull places."},
    {"glowImages", "Surface detail", "Glow images", "Parts of a material can glow. Off: it glows everywhere in the colour of its image."},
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
    const bool usesPaths = s.usesPaths();
    if (isOneOf({"ambientOcclusion", "aoDistance", "aoStrength"}) && s.bounces > 0) return "Bounced light does this already.";
    if (field == "filterLight" && !s.ambientOcclusion && !usesPaths) return "There is nothing to smooth without \"Ambient occlusion\".";
    if (field == "filterStrength" && (!s.filterLight || (!s.ambientOcclusion && !usesPaths))) return "Needs \"Filter light\".";
    if (isOneOf({"filterReflections", "filterShadows", "historyFrames", "extraPaths", "limitDots", "lightSamples", "glassWays", "bending", "frosting", "ripples", "caustics", "glassCaustics"}) && !usesPaths)
        return "Needs \"Bounces\", \"Glowing voxels\" or lights that are chosen at random.";
    if (field == "caustics" && (!s.bending || !s.ripples)) return "Needs \"Bending\" and \"Ripples\".";
    if (field == "causticSize" && !s.caustics) return "Needs \"Caustics\".";
    if (isOneOf({"photons", "photonDistance"}) && !s.glassCaustics) return "Needs \"Caustics of glass and metal\".";
    if (field == "beams" && !s.haze) return "Needs \"Haze\".";
    if (isOneOf({"hazeGrid", "hazeFrames"}) && (!s.haze || !s.beams)) return "Needs \"Haze\" and \"Beams\".";
    if (field == "fixedExposure" && s.automaticExposure) return "The exposure is automatic.";
    if (field == "guessBounces" && s.bounces == 0) return "Needs \"Bounces\".";
    if (field == "lightSamples" && s.otherLights == OtherLights::All) return "Needs \"Other lights\" to be chosen at random.";
    if (field == "maxLights" && s.otherLights == OtherLights::Random) return "All lights are used.";
    if (field == "filterReflections" && (!s.reflections || !s.blurryReflections)) return "Needs blurry reflections.";
    if (field == "filterShadows" && s.shadows != Shadows::Soft) return "Only soft shadows have grain.";
    if (field == "extraPaths" && s.historyFrames == 0) return "Needs \"Earlier frames\".";
    if (field == "waterShadows" && s.shadows == Shadows::Off) return "Needs \"Shadows\".";
    if (isOneOf({"blurryReflections", "reflectionRoughness"}) && !s.reflections) return "Needs \"Reflections\".";
    return {};
}

bool isPartOfPreset(std::string_view field) { return std::ranges::find(Kept::kFields, field) == std::end(Kept::kFields); }

namespace {
RenderSettings pathTracedPreset(Preset preset) {
    RenderSettings s = pathTracedSettings();
    switch (preset) {
    case Preset::Low:
        s.highestScale = 67;
        s.mainLamps = 1;
        s.bounces = 1;
        s.filterStrength = 5;
        s.extraPaths = 1;
        s.maxTransparentSurfaces = 4;
        s.waterShadows = WaterShadows::None;
        s.reflectionRoughness = 0.5f;
        s.hazeGrid = HazeGrid::Coarse;
        s.backgroundBlur = false;
        s.maxSteps = 384;
        s.lightCutoff = LightCutoff::Medium;
        break;
    case Preset::Medium: break;
    case Preset::High:
        s.lowestScale = 67;
        s.mainLamps = 4;
        s.lightSamples = 2;
        s.bounces = 3;
        s.hazeFrames = 4;
        s.maxSteps = 768;
        break;
    case Preset::Ultra:
        s.lowestScale = 100;
        s.mainLamps = 8;
        s.lightSamples = 4;
        s.bounces = 5;
        s.glassWays = GlassWays::Both;
        s.waterShadows = WaterShadows::All;
        s.maxTransparentSurfaces = 16;
        s.caustics = true;
        s.hazeGrid = HazeGrid::Fine;
        s.hazeFrames = 4;
        s.maxSteps = 1024;
        break;
    }
    return s;
}
} // namespace

RenderSettings presetOf(RenderMode mode, Preset preset) {
    if (mode == RenderMode::PathTraced) return pathTracedPreset(preset);
    RenderSettings s;
    switch (preset) {
    case Preset::Low:
        s.lowestScale = 50;
        s.highestScale = 75;
        s.maxLights = 4;
        s.filterStrength = 3;
        s.maxTransparentSurfaces = 4;
        s.backgroundBlur = false;
        s.hazeFrames = 16;
        s.maxSteps = 384;
        s.lightCutoff = LightCutoff::High;
        break;
    case Preset::Medium: break;
    case Preset::High:
        s.lowestScale = 75;
        s.maxLights = 12;
        s.waterShadows = WaterShadows::One;
        s.reflections = true;
        s.hazeGrid = HazeGrid::Medium;
        s.maxSteps = 768;
        break;
    case Preset::Ultra:
        s.lowestScale = 100;
        s.maxLights = 24;
        s.waterShadows = WaterShadows::All;
        s.maxTransparentSurfaces = 16;
        s.reflections = true;
        s.hazeGrid = HazeGrid::Medium;
        s.hazeFrames = 4;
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
