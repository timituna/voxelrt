#include "app/settings_control.h"

#include "io/settings_file.h"

#include <utility>

namespace vx::app {

SettingsControl::SettingsControl(std::filesystem::path file, const Options& flags) : file_(std::move(file)) {
    if (!file_.empty()) saved_ = io::loadSettings(file_);
    stored_ = current_ = saved_;
    if (flags.reflections) current_.render.reflections = *flags.reflections;
    if (flags.vsync) current_.display.vsync = *flags.vsync;
    if (flags.matchViewport) current_.render.resolution = RenderResolution::MatchViewport;
    else if (flags.size == glm::uvec2(1280, 720)) current_.render.resolution = RenderResolution::R720p;
    else if (flags.size == glm::uvec2(1920, 1080)) current_.render.resolution = RenderResolution::R1080p;
    else customSize_ = flags.size;
}

void SettingsControl::change(const GraphicsSettings& wanted) {
    copyChangedFields(current_.render, wanted.render, saved_.render);
    copyChangedFields(current_.display, wanted.display, saved_.display);
    current_ = wanted;
}

void SettingsControl::saveIfChanged() {
    if (file_.empty() || saved_ == stored_) return;
    io::saveSettings(file_, saved_);
    stored_ = saved_; // also after a failure: one warning is enough
}

RenderSettings headlessSettings(const Options& flags) {
    RenderSettings settings;
    if (flags.reflections) settings.reflections = *flags.reflections;
    return settings;
}

} // namespace vx::app
