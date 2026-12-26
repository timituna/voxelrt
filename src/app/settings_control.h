// The user's graphics settings and what this run really uses (design v2 3.3). Command-line flags change
// the second, never the first.
#pragma once

#include "app/options.h"
#include "core/settings.h"

#include <filesystem>
#include <optional>

namespace vx::app {

class SettingsControl {
public:
    // An empty path means: start from the defaults and store nothing.
    SettingsControl(std::filesystem::path file, const Options& flags);

    const GraphicsSettings& current() const { return current_; }
    std::optional<glm::uvec2> customSize() const { return customSize_; } // --size WxH, until another one is chosen

    void change(const GraphicsSettings& wanted); // from the settings tab
    void dropCustomSize() { customSize_.reset(); }
    void saveIfChanged(); // cheap when there is nothing to do

private:
    std::filesystem::path file_;
    GraphicsSettings saved_, stored_, current_; // to be stored, on disk, in use
    std::optional<glm::uvec2> customSize_;
};

// Settings for a run without a window: the built-in defaults plus flags, never the user's file.
RenderSettings headlessSettings(const Options& flags);
CaptureSettings headlessCapture(const Options& flags); // for --capture

} // namespace vx::app
