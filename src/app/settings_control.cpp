#include "app/settings_control.h"

#include "core/settings_info.h"
#include "io/settings_file.h"

#include <utility>

namespace vx::app {
namespace {

void applyFlags(const Options& flags, RenderSettings& settings, RenderMode mode) {
    if (flags.preset) apply(presetOf(mode, *flags.preset), settings);
    if (flags.reflections) settings.reflections = *flags.reflections;
    std::string problem; // parseOptions() has made sure that there is none
    for (const auto& [name, value] : flags.settings) setByText(settings, name, value, problem);
}

} // namespace

SettingsControl::SettingsControl(std::filesystem::path file, const Options& flags) : file_(std::move(file)) {
    if (!file_.empty()) saved_ = io::loadSettings(file_);
    stored_ = current_ = saved_;
    if (flags.renderMode) current_.mode = *flags.renderMode;
    applyFlags(flags, current_.render(), current_.mode);
    if (flags.vsync) current_.display.vsync = *flags.vsync;
    if (flags.matchViewport) current_.render().resolution = RenderResolution::MatchViewport;
    else if (flags.size == glm::uvec2(1280, 720)) current_.render().resolution = RenderResolution::R720p;
    else if (flags.size == glm::uvec2(1920, 1080)) current_.render().resolution = RenderResolution::R1080p;
    else if (flags.size == glm::uvec2(2560, 1440)) current_.render().resolution = RenderResolution::R1440p;
    else if (flags.size == glm::uvec2(3840, 2160)) current_.render().resolution = RenderResolution::R4K;
    else customSize_ = flags.size;
}

void SettingsControl::change(const GraphicsSettings& wanted) {
    if (wanted.mode != current_.mode) saved_.mode = wanted.mode;
    copyChangedFields(current_.fast, wanted.fast, saved_.fast);
    copyChangedFields(current_.pathTraced, wanted.pathTraced, saved_.pathTraced);
    saved_.presets = wanted.presets;
    copyChangedFields(current_.display, wanted.display, saved_.display);
    saved_.capture = wanted.capture;
    current_ = wanted;
}

void SettingsControl::saveIfChanged() {
    if (file_.empty() || saved_ == stored_) return;
    io::saveSettings(file_, saved_);
    stored_ = saved_; // also after a failure: one warning is enough
}

RenderSettings headlessSettings(const Options& flags) {
    const RenderMode mode = flags.renderMode.value_or(RenderMode::Fast);
    RenderSettings settings = defaultsOf(mode);
    settings.automaticScale = false; // the picture must not depend on the speed of the machine
    settings.renderScale = 100;
    applyFlags(flags, settings, mode);
    return settings;
}

CaptureSettings headlessCapture(const Options& flags) {
    CaptureSettings capture;
    const glm::uvec2 size = flags.size.value_or(glm::uvec2(1280, 720));
    capture.width = size.x;
    capture.height = size.y;
    capture.samples = flags.samples.value_or(64);
    capture.denoise = flags.denoise;
    capture.format = flags.headlessOutput.ends_with(".hdr") ? CaptureFormat::Hdr : CaptureFormat::Png;
    capture.render.bounces = 8; // the most that --set accepts
    applyFlags(flags, capture.render, RenderMode::PathTraced);
    capture.bounces = capture.render.bounces;
    return capture;
}

} // namespace vx::app
