// The editor service: draws all panels and turns what the user does into Commands (design 6.4, 9).
#pragma once

#include "core/commands.h"
#include "core/settings.h"
#include "core/world.h"

#include <imgui.h>

#include <memory>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace vx::editor {

// Facts from the other modules, for display only.
struct FrameInfo {
    ImTextureID sceneTexture = ImTextureID_Invalid;
    glm::uvec2 renderSize{0};
    GraphicsSettings settings;             // in use, including command-line overrides
    std::optional<glm::uvec2> customSize;  // --size WxH replaces settings.render.resolution
    std::map<std::string, std::string, std::less<>> unavailableSettings; // field name -> why
    uint32_t samples = 0;

    struct Pass {
        const char* name;
        double ms;
    };
    std::vector<Pass> gpuPasses;
    std::string deviceName, deviceDriver;
    std::string deviceWarning; // e.g. software rendering
    std::string renderProblem; // why no model is shown
    uint64_t memoryUsed = 0, memoryBudget = 0; // bytes
    bool validationActive = false;
    uint32_t validationMessages = 0;
};

struct Output {
    std::vector<Command> commands;               // applied in phase 3
    std::optional<GraphicsSettings> settings;    // not part of the World, not undoable
    bool resolutionPicked = false;               // drop customSize
};

class Editor {
public:
    Editor();
    ~Editor();

    // Phase 2. Reads the world, never changes it.
    Output draw(const World& world, const FrameInfo& frame);

    void reportError(std::string message);              // a rejected command, shown over the viewport
    void onEntityDestroyed(const EntityDestroyed& event); // connected to World::events()

    // Size of the viewport panel's image area in framebuffer pixels, for "match viewport".
    glm::uvec2 viewportPixels() const;

    void select(Uuid entity);
    Uuid selection() const;

    struct State; // internal, see panels.h

private:
    std::unique_ptr<State> state_;
};

} // namespace vx::editor
