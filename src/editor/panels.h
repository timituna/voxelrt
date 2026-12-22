// Internal to vx_editor: the state shared by the panels and one function per panel.
// Everything here is editor-only and therefore not part of the World (design 5.1).
#pragma once

#include "editor/editor.h"
#include "editor/field_editor.h"

#include <initializer_list>
#include <string>
#include <utility>

namespace vx::editor {

inline constexpr const char* kViewportWindow = "Viewport";
inline constexpr const char* kSceneWindow = "Scene";
inline constexpr const char* kInspectorWindow = "Inspector";
inline constexpr const char* kVoxelWindow = "Voxel Editor";
inline constexpr const char* kStatsWindow = "Stats";
inline constexpr const char* kSettingsWindow = "Settings";

struct VoxelTool {
    glm::ivec3 position{0};
    int material = 1;
    glm::ivec3 newDims{0};
    Uuid dimsOf; // the model newDims was initialised from
    glm::uvec3 dimsSeen{0};
};

struct CameraControl {
    float speed = 60.0f; // voxels per second. Changed only by the toolbar, where it is visible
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

    // Undo steps: everything that happens while one widget stays active belongs to one gesture.
    uint64_t gesture = 0;
    ImGuiID gestureWidget = 0;

    glm::uvec2 viewportPixels{0};
    std::string message;
    double messageTime = -1e9;
    bool resetLayout = false;

    // dialogs
    bool openProjectSettings = false, openOpenProject = false, openUnsaved = false, openProblems = false;
    std::string openPath, unsavedBefore, problemsTitle;
    std::vector<std::string> problems;
};

struct PanelContext {
    const World& world;
    const FrameInfo& frame;
    Editor::State& state;
    Output& out;

    // One complete user action, such as a menu item or a button: always an undo step of its own.
    void act(std::string name, std::vector<Command> commands) const {
        out.edits.push_back({std::move(name), std::move(commands), 0, true});
    }
    // A change made with a widget that may go on in the next frame: a slider, a text field.
    void change(std::string name, std::vector<Command> commands) const;

    void request(Request r) const { out.requests.push_back(r); }
};

// Starts a new gesture if another widget is active than the last time.
uint64_t currentGesture(Editor::State& state);

void drawViewportPanel(const PanelContext& c);
void drawScenePanel(const PanelContext& c);
void drawInspectorPanel(const PanelContext& c);
void drawVoxelPanel(const PanelContext& c);
void drawStatsPanel(const PanelContext& c);
void drawSettingsPanel(const PanelContext& c);

void drawMenuBar(const PanelContext& c);
void drawDialogs(const PanelContext& c);

// WASD/QE + right-drag, writing the active camera's Transform through commands.
void updateFlyCamera(const PanelContext& c, bool imageHovered, bool viewportFocused);

} // namespace vx::editor
