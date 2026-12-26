// --gui-test: a scripted session through the real window loop. It resizes the window, switches render
// resolution and vsync and edits the project, so that CI can check all of that under validation on a
// virtual display. Not part of vx_app_support: it needs vx_present.
#pragma once

#include "app/game.h"
#include "app/session.h"
#include "core/settings.h"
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
        std::vector<Edit>& edits;
        std::function<void(const GraphicsSettings&)> changeSettings; // as if made in the settings tab
        std::function<void(bool)> play;                              // Play or Stop
        std::function<void(bool)> capture;                           // Start or Stop in the dialog
        Game* game = nullptr;                                        // while it runs
    };

    GuiTest(present::Window& window, Session& session, const render::Renderer& renderer, const present::Display& display);

    // Call once per frame in the UI phase. Returns false when the script is over.
    bool step(const Actions& actions);
    void whileHidden(); // called instead of step() while the window cannot be seen
    std::optional<render::PickRequest> pickRequest() const { return pick_; }
    void onPick(const render::Pick& pick) { picked_ = pick; }
    const std::vector<std::string>& failures() const { return failures_; }

private:
    void expect(bool condition, const char* what);

    present::Window& window_;
    Session& session_;
    const World& world_;
    const render::Renderer& renderer_;
    const present::Display& display_;
    uint32_t frame_ = 0;
    std::size_t nextStep_ = 0;
    GraphicsSettings settings_;
    std::optional<render::PickRequest> pick_;
    std::optional<render::Pick> picked_;
    Uuid lamp_, group_;       // group_: a definition
    MaterialNumber material_; // one that the group does not consist of
    std::size_t entitiesAtStart_ = 0;
    VkDeviceSize memory_ = 0;
    uint64_t uploads_ = 0;
    int waitsWhileHidden_ = 0;
    uint32_t samplesWhenHidden_ = 0;
    std::vector<std::string> failures_;
};

} // namespace vx::app
