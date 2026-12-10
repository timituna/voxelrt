#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>

#include "core/commands.h"
#include "core/world.h"

// Editor (design §2, §6.4): ImGui panels and camera control. It never mutates
// the World: it reads `const World&` and emits Commands, which the app applies
// in phase 3. Input comes only through ImGui IO (no SDL here).
namespace vx::editor {

enum class RenderResolution { k720p, k1080p, kMatchViewport };

struct Stats {  // filled by the app, shown read-only
    double cpuFrameMs = 0.0;
    double gpuTraceMs = -1.0;
    double fps = 0.0;
    std::string device;
    std::string deviceType;
    std::string presentMode;
    uint32_t renderWidth = 0;
    uint32_t renderHeight = 0;
    uint32_t samples = 0;
    uint32_t validationMessages = 0;
    bool validation = false;
    bool reflections = false;
};

struct ViewportState {
    bool hovered = false;
    ImVec2 sizePixels{0, 0};  // panel content size in framebuffer pixels
};

class Editor {
public:
    // Phase 2. Draws all panels and returns the Commands they emitted.
    std::vector<Command> drawUi(const World& world, ImTextureID sceneTexture, ImVec2 sceneSize,
                                const Stats& stats, float dt);

    RenderResolution resolution() const { return resolution_; }
    const ViewportState& viewport() const { return viewport_; }

private:
    void drawViewport(ImTextureID texture, ImVec2 sceneSize);
    void drawStats(const Stats& stats);
    void drawScene(const World& world);
    std::optional<Command> flyCamera(const World& world, float dt);

    RenderResolution resolution_ = RenderResolution::k720p;  // design O3
    ViewportState viewport_;
    bool looking_ = false;     // right mouse drag started inside the viewport
    bool layoutDone_ = false;
    Uuid selected_{};
};

}  // namespace vx::editor
