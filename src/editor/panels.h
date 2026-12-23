// Internal to vx_editor: the state shared by the panels and one function per panel.
// Everything here is editor-only and therefore not part of the World (design 5.1).
#pragma once

#include "editor/actions.h"
#include "editor/editor.h"
#include "editor/field_editor.h"
#include "editor/viewport_image.h"

#include <array>
#include <string>
#include <utility>

namespace vx::editor {

inline constexpr const char* kViewportWindow = "Viewport";
inline constexpr const char* kSceneWindow = "Scene";
inline constexpr const char* kInspectorWindow = "Inspector";
inline constexpr const char* kVoxelWindow = "Voxel Editor";
inline constexpr const char* kModelsWindow = "Models";
inline constexpr const char* kMaterialsWindow = "Materials";
inline constexpr const char* kStatsWindow = "Stats";
inline constexpr const char* kSettingsWindow = "Settings";

struct CameraControl {
    float speed = 60.0f; // voxels per second. Changed only by the toolbar, where it is visible
    bool looking = false;
};

// ---- tools (design v2 6.4) ------------------------------------------------------------------------
enum class Tool { Select, Place, Erase, Paint, PickMaterial, BoxFill, BoxErase };
inline constexpr std::array kTools{Tool::Select, Tool::Place, Tool::Erase, Tool::Paint, Tool::PickMaterial, Tool::BoxFill, Tool::BoxErase};

struct Stroke { // a drag with one of the brushes or box tools
    Tool tool = Tool::Place;
    Uuid entity;
    uint64_t gesture = 0; // all of it is one undo step
    uint8_t slot = 0;
    int axis = 1;         // Place and Erase stay in one layer of cells ...
    int layer = 0;
    float plane = 0.0f;   // ... and follow the mouse on the clicked face
    glm::ivec3 lastCell{0};
    glm::ivec3 firstCell{0}; // the box goes from here to lastCell
    ImVec2 lastMouse;
};

struct SunCache { // like EulerCache: what was typed stays, also straight overhead, where every direction is the same
    Uuid entity;
    SunAngles angles;
};

struct VoxelRef { // one voxel of an entity's model
    Uuid entity;
    glm::ivec3 cell{0};
};

struct ToolState {
    Tool active = Tool::Select;
    Uuid material = kDefaultMaterial; // the brushes use it and the material editor shows it
    std::optional<VoxelRef> clicked;  // the voxel last clicked with Select

    struct Click { // waits for the renderer to say what is there
        PickQuestion question;
        ImVec2 mouse;
    };
    uint64_t lastQuestion = 0;
    std::optional<Click> click;
    std::optional<PickAnswer> hover;
    std::optional<Stroke> stroke;
    bool usingGizmo = false;
    uint64_t gizmoGesture = 0;
};

// A message over the viewport, possibly with a button that solves the problem.
struct Notice {
    enum class Fix { None, ResizeModel, RemoveUnusedSlots };
    std::string text;
    double time = -1e9;
    Fix fix = Fix::None;
    Uuid model;
    glm::ivec3 side{0}; // where the model is too small
};

// ---- dialogs ----------------------------------------------------------------------------------------
struct NewModelDialog {
    bool open = false;
    std::string name;
    glm::ivec3 dims{int(kDefaultModelDim)};
    bool addToScene = true;
};
struct ResizeDialog {
    bool open = false;
    Uuid model;
    glm::ivec3 dims{0};
    glm::ivec3 sides{1};
};
struct DeleteAssetDialog {
    bool open = false;
    Uuid asset; // a model or a material that is in use
};
struct AssetRename { // in the Models or Materials panel
    Uuid id;
    std::string text;
    bool focus = false;
};

struct Editor::State {
    Uuid selection;
    Uuid renaming;       // entity whose name is being edited in the tree
    std::string renameText;
    bool focusRename = false;

    EulerCache euler;
    SunCache sun;
    CameraControl camera;
    ToolState tools;
    glm::ivec3 typedCell{0}; // in the Voxel Editor panel

    // Undo steps: everything that happens while one widget stays active belongs to one gesture.
    uint64_t gesture = 0;
    ImGuiID gestureWidget = 0;

    glm::uvec2 viewportPixels{0};
    Notice notice;
    bool resetLayout = false, layoutChecked = false;

    // dialogs
    bool openProjectSettings = false, openOpenProject = false, openImport = false, openUnsaved = false, openProblems = false;
    std::string openPath, importPath, unsavedBefore, problemsTitle;
    std::vector<std::string> problems;
    NewModelDialog newModel;
    ResizeDialog resize;
    DeleteAssetDialog deleteAsset;
    AssetRename assetRename;
};

struct PanelContext {
    const World& world;
    const FrameInfo& frame;
    Editor::State& state;
    Output& out;

    // One complete user action, such as a menu item or a button: always an undo step of its own.
    void act(std::string name, std::vector<Command> commands) const {
        if (!commands.empty()) out.edits.push_back({std::move(name), std::move(commands), 0, true});
    }
    // A change made with a widget that may go on in the next frame: a slider, a text field.
    void change(std::string name, std::vector<Command> commands) const;

    void request(Request r) const { out.requests.push_back(r); }
    void notify(std::string text, Notice::Fix fix = Notice::Fix::None, Uuid model = {}, glm::ivec3 side = {}) const {
        state.notice = {std::move(text), ImGui::GetTime(), fix, model, side};
    }
};

bool isBusy(const Editor::State& state); // see Editor::isBusy()

// Starts a new gesture if another widget is active than the last time.
uint64_t currentGesture(Editor::State& state);

void drawViewportPanel(const PanelContext& c);
void drawScenePanel(const PanelContext& c);
void drawInspectorPanel(const PanelContext& c);
void drawVoxelPanel(const PanelContext& c);
void drawModelsPanel(const PanelContext& c);
void drawMaterialsPanel(const PanelContext& c);
void drawStatsPanel(const PanelContext& c);
void drawSettingsPanel(const PanelContext& c);

void drawMenuBar(const PanelContext& c);
void drawDialogs(const PanelContext& c);
void drawAssetDialogs(const PanelContext& c);

// Deletes or duplicates the selection, if that is possible. For the keyboard, wherever the focus is.
void deleteSelection(const PanelContext& c);
void duplicateSelection(const PanelContext& c);
void addModelToScene(const PanelContext& c, Uuid model, const std::string& name, std::vector<Command> before = {});
void openResizeDialog(const PanelContext& c, Uuid model, glm::ivec3 side = {}); // side: grow there by one chunk

// WASD/QE + right-drag, writing the active camera's Transform through commands.
void updateFlyCamera(const PanelContext& c, bool imageHovered, bool viewportFocused);

// Everything that happens on the image: tools, selection, gizmo and what is drawn over it.
void drawToolButtons(const PanelContext& c);
void updateTools(const PanelContext& c, const ViewportImage& image);
void drawOverlay(const PanelContext& c, const ViewportImage& image);
void updateGizmo(const PanelContext& c, const ViewportImage& image); // the sun has rings instead of arrows. Before updateTools: it comes first at a click

} // namespace vx::editor
