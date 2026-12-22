// Internal to vx_editor: the state shared by the panels and one function per panel.
// Everything here is editor-only and therefore not part of the World (design 5.1).
#pragma once

#include "editor/editor.h"

#include <glm/gtc/quaternion.hpp>

#include <string>

namespace vx::editor {

inline constexpr const char* kViewportWindow = "Viewport";
inline constexpr const char* kSceneWindow = "Scene";
inline constexpr const char* kInspectorWindow = "Inspector";
inline constexpr const char* kVoxelWindow = "Voxel Editor";
inline constexpr const char* kStatsWindow = "Stats";

struct EulerCache { // Euler angles are ambiguous: keep what the user typed while it matches the entity
    Uuid entity;
    glm::quat rotation{1, 0, 0, 0};
    glm::vec3 degrees{0.0f};
};

struct VoxelTool {
    glm::ivec3 position{0};
    int material = 1;
    glm::ivec3 newDims{0};
    Uuid dimsOf; // the model newDims was initialised from
    glm::uvec3 dimsSeen{0};
};

struct CameraControl {
    float speed = 60.0f; // world units per second. Changed only by the toolbar, where it is visible
    bool looking = false;
};

struct Editor::State {
    Uuid selection;
    Uuid renaming;       // entity whose name is being edited in the tree
    std::string renameText;
    bool focusRename = false;

    EulerCache euler;
    VoxelTool voxel;
    CameraControl camera;

    glm::uvec2 viewportPixels{0};
    std::string error;
    double errorTime = -1e9;
    bool resetLayout = false;
};

struct PanelContext {
    const World& world;
    const FrameInfo& frame;
    Editor::State& state;
    Output& out;

    void emit(Command command) const { out.commands.push_back(std::move(command)); }
};

void drawViewportPanel(const PanelContext& c);
void drawScenePanel(const PanelContext& c);
void drawInspectorPanel(const PanelContext& c);
void drawVoxelPanel(const PanelContext& c);
void drawStatsPanel(const PanelContext& c);

// WASD/QE + right-drag, writing the active camera's Transform through commands.
void updateFlyCamera(const PanelContext& c, bool imageHovered, bool viewportFocused);

} // namespace vx::editor
