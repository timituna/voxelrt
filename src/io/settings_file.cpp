#include "io/settings_file.h"

#include "core/log.h"
#include "core/settings_info.h"
#include "io/files.h"
#include "io/json_visit.h"

#include <algorithm>

namespace vx::io {
namespace {

constexpr int kVersion = 2;   // 1: up to 0.5, one set of values, "render", which is that of Fast mode now
constexpr int kPresetVersion = 1;

struct RangeClamp { // the file may be edited by hand
    void operator()(const char*, bool&) {}
    template <class E> void operator()(const char*, E&, Choices) {}
    void operator()(const char*, uint32_t&, OneOf) {}
    void operator()(const char*, uint32_t& value, Range r) {
        value = std::clamp(value, static_cast<uint32_t>(r.min), static_cast<uint32_t>(r.max));
    }
    void operator()(const char*, float& value, Range r) { value = std::clamp(value, r.min, r.max); }
};

template <class T> void read(const Json& root, const char* name, T& settings) {
    const auto it = root.find(name);
    if (it == root.end()) return;
    JsonReader reader(*it);
    visit(settings, reader);
    if (!reader.problem().empty()) log::warn("settings: {}.{}, using the default", name, reader.problem());
    RangeClamp clamp;
    visit(settings, clamp);
}

Json parse(const std::filesystem::path& file) {
    const std::vector<std::byte> bytes = readFile(file);
    const auto* text = reinterpret_cast<const char*>(bytes.data());
    return Json::parse(text, text + bytes.size());
}

const char* nameOf(RenderMode mode) { return kRenderModeNames[std::size_t(mode)]; }

RenderMode readMode(const Json& root) {
    const auto it = root.find("mode");
    if (it == root.end() || !it->is_string()) return RenderMode::Fast;
    return choiceByName<RenderMode>(kRenderModeNames, it->get<std::string>()).value_or(RenderMode::Fast);
}

Json presetToJson(const UserPreset& preset) { return {{"name", preset.name}, {"mode", nameOf(preset.mode)}, {"settings", writeFields(preset.settings)}}; }

UserPreset presetFromJson(const Json& root) {
    UserPreset preset;
    preset.name = root.value("name", std::string("Preset"));
    preset.mode = readMode(root);
    preset.settings = defaultsOf(preset.mode);
    read(root, "settings", preset.settings);
    return preset;
}

} // namespace

GraphicsSettings loadSettings(const std::filesystem::path& file) {
    std::error_code error;
    if (!std::filesystem::exists(file, error)) return {};
    try {
        const Json root = parse(file);
        const int version = root.value("version", 0);
        if (version != 1 && version != kVersion) throw std::runtime_error("unknown version");
        GraphicsSettings settings;
        settings.mode = readMode(root);
        read(root, version == 1 ? "render" : "fast", settings.fast);
        read(root, "pathTraced", settings.pathTraced);
        read(root, "display", settings.display);
        read(root, "capture", settings.capture);
        read(root, "captureLight", settings.capture.render);
        if (const auto presets = root.find("presets"); presets != root.end() && presets->is_array())
            for (const Json& preset : *presets) settings.presets.push_back(presetFromJson(preset));
        return settings;
    } catch (const std::exception& problem) {
        log::warn("{} is damaged, using the default settings: {}", file.string(), problem.what());
        return {};
    }
}

void saveSettings(const std::filesystem::path& file, const GraphicsSettings& settings) {
    Json root{{"version", kVersion}, {"mode", nameOf(settings.mode)}, {"fast", writeFields(settings.fast)}, {"pathTraced", writeFields(settings.pathTraced)}, {"display", writeFields(settings.display)}, {"capture", writeFields(settings.capture)}, {"captureLight", writeFields(settings.capture.render)}};
    root["presets"] = Json::array();
    for (const UserPreset& preset : settings.presets) root["presets"].push_back(presetToJson(preset));
    try {
        replaceFile(file, root.dump(2) + "\n");
    } catch (const std::exception& problem) {
        log::warn("cannot save the settings: {}", problem.what());
    }
}

UserPreset loadPreset(const std::filesystem::path& file) {
    try {
        const Json root = parse(file);
        if (!root.is_object() || !root.contains("settings") || root.value("version", 0) != kPresetVersion) throw std::runtime_error("this file has no graphics preset");
        return presetFromJson(root);
    } catch (const Json::exception&) {
        throw std::runtime_error("this file has no graphics preset");
    }
}

void savePreset(const std::filesystem::path& file, const UserPreset& preset) {
    Json root{{"version", kPresetVersion}};
    root.update(presetToJson(preset));
    replaceFile(file, root.dump(2) + "\n");
}

} // namespace vx::io
