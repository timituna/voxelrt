// What the user sees and may do with each graphics setting (design v4 3.1, 12.1). The fields and their ranges come from the
// visit() lists in settings.h; everything here goes by their names. The Settings panel, the command line and the script
// reference use it.
#pragma once

#include "core/settings.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace vx {

struct SettingInfo {
    const char* field;
    const char* group;
    const char* label;
    const char* help;
    const char* pass = nullptr; // whose GPU time it decides about, as in the Stats panel
    bool hitches = false;       // a change can take a moment
};

std::span<const SettingInfo> settingInfos(); // of RenderSettings, group by group
const SettingInfo* settingInfo(std::string_view field);

// Why a setting has no effect with the others as they are; empty: it has one.
std::string whyUnused(const RenderSettings& settings, std::string_view field);

// The values of a mode with a preset. The size of the picture and the frame rate to aim for are not part of it.
RenderSettings presetOf(RenderMode mode, Preset preset);
inline RenderSettings defaultsOf(RenderMode mode) { return presetOf(mode, Preset::Medium); }
void apply(const RenderSettings& preset, RenderSettings& settings); // keeps what is not part of a preset
std::optional<Preset> matchingPreset(RenderMode mode, const RenderSettings& settings);
bool isPartOfPreset(std::string_view field);

// "render_scale", "renderScale" and "RenderScale" are the same. False: there is no such setting, or `problem` says why the
// value is not possible.
bool setByText(RenderSettings& settings, std::string_view name, std::string_view value, std::string& problem);
template <class E> std::optional<E> choiceByName(std::span<const char* const> names, std::string_view text);

// Letter case, spaces and underscores make no difference.
bool isSameName(std::string_view a, std::string_view b);

template <class E> std::optional<E> choiceByName(std::span<const char* const> names, std::string_view text) {
    for (std::size_t i = 0; i < names.size(); ++i)
        if (isSameName(names[i], text)) return static_cast<E>(i);
    return std::nullopt;
}

} // namespace vx
