#include "io/settings_file.h"

#include "core/log.h"
#include "io/files.h"
#include "io/json_visit.h"

#include <algorithm>

namespace vx::io {
namespace {

constexpr int kVersion = 1;

struct RangeClamp { // the file may be edited by hand
    void operator()(const char*, bool&) {}
    template <class E> void operator()(const char*, E&, Choices) {}
    void operator()(const char*, uint32_t&, OneOf) {}
    void operator()(const char*, uint32_t& value, Range r) {
        value = std::clamp(value, static_cast<uint32_t>(r.min), static_cast<uint32_t>(r.max));
    }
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

} // namespace

GraphicsSettings loadSettings(const std::filesystem::path& file) {
    std::error_code error;
    if (!std::filesystem::exists(file, error)) return {};
    try {
        const std::vector<std::byte> bytes = readFile(file);
        const auto* text = reinterpret_cast<const char*>(bytes.data());
        const Json root = Json::parse(text, text + bytes.size());
        if (root.value("version", 0) != kVersion) throw std::runtime_error("unknown version");
        GraphicsSettings settings;
        read(root, "render", settings.render);
        read(root, "display", settings.display);
        return settings;
    } catch (const std::exception& problem) {
        log::warn("{} is damaged, using the default settings: {}", file.string(), problem.what());
        return {};
    }
}

void saveSettings(const std::filesystem::path& file, const GraphicsSettings& settings) {
    const Json root{{"version", kVersion}, {"render", writeFields(settings.render)}, {"display", writeFields(settings.display)}};
    try {
        replaceFile(file, root.dump(2) + "\n");
    } catch (const std::exception& problem) {
        log::warn("cannot save the settings: {}", problem.what());
    }
}

} // namespace vx::io
