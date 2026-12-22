// --gui-test: a scripted session through the real window loop. It resizes the window, switches render
// resolution and vsync and edits the world through commands, so that CI can check F8, F9 and F13 under
// validation on a virtual display. Not part of vx_app_support: it needs vx_present.
#pragma once

#include "core/settings.h"
#include "core/world.h"
#include "present/display.h"
#include "present/window.h"
#include "render/renderer.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace vx::app {

class GuiTest {
public:
    struct Actions { // what a step may do, besides resizing the window
        std::vector<Command>& commands;
        std::function<void(const GraphicsSettings&)> changeSettings; // as if made in the settings tab
    };

    GuiTest(present::Window& window, const World& world, const render::Renderer& renderer, const present::Display& display);

    // Call once per frame in the UI phase. Returns false when the script is over.
    bool step(const Actions& actions);
    const std::vector<std::string>& failures() const { return failures_; }

private:
    void expect(bool condition, const char* what);

    present::Window& window_;
    const World& world_;
    const render::Renderer& renderer_;
    const present::Display& display_;
    uint32_t frame_ = 0;
    std::size_t nextStep_ = 0;
    GraphicsSettings settings_;
    Uuid lamp_, model_;
    std::size_t entitiesAtStart_ = 0;
    std::vector<std::string> failures_;
};

} // namespace vx::app
