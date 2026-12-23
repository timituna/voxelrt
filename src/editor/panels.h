// Internal to vx_editor: the state shared by the panels and one function per panel.
// Everything here is editor-only and therefore not part of the World (design 5.1).
#pragma once

#include "editor/actions.h"
#include "editor/editor.h"
#include "editor/field_editor.h"
#include "editor/viewport_image.h"

#include <array>
#include <optional>
#include <string>
#include <utility>

namespace vx::editor {

inline constexpr const char* kViewportWindow = "Viewport";
inline constexpr const char* kSceneWindow = "Scene";
inline constexpr const char* kInspectorWindow = "Inspector";
inline constexpr const char* kVoxelWindow = "Voxels";
inline constexpr const char* kMaterialsWindow = "Materials";
inline constexpr const char* kStatsWindow = "Stats";
inline constexpr const char* kSettingsWindow = "Settings";

struct CameraControl {
    float speed = 60.0f; // voxels per second. Changed only by the toolbar, where it is visible
    bool looking = false;
};

// ---- tools (ADR-0033) -----------------------------------------------------------------------------
enum class Tool { Select, Place, Erase, Paint, PickMaterial, BoxFill, BoxErase, SelectBox, SelectSame };
inline constexpr std::array kTools{Tool::Select,  Tool::Place,    Tool::Erase,     Tool::Paint,     Tool::PickMaterial,
                                   Tool::BoxFill, Tool::BoxErase, Tool::SelectBox, Tool::SelectSame};
inline bool isSelecting(Tool tool) { // these show the arrows that move what is selected
    return tool == Tool::Select || tool == Tool::SelectBox || tool == Tool::SelectSame;
}

enum class Combine { Replace, Add, Remove }; // a new selection with the one before

struct Stroke { // a drag with one of the tools; all cells are those of the world
    Tool tool = Tool::Place;
    uint64_t gesture = 0;    // all of it is one undo step
    int axis = 1, side = 1;  // of the clicked face, and where it looks
    int layer = 0;           // Place and Erase stay in one layer of cells ...
    float plane = 0.0f;      // ... and follow the mouse on the clicked face
    glm::ivec3 firstCell{0}, lastCell{0};
    ImVec2 lastMouse;
    CellSet visited;         // Place and Erase: each cell once, not everything that lies on top of each other there
    int depth = 0;           // Box select: layers above the clicked face (negative: below); 0 = whatever stands on it
    Combine combine = Combine::Replace;
};

struct ToolState {
    Tool active = Tool::Select;
    Uuid material = kDefaultMaterial; // the brushes use it and the material editor shows it
    bool sameMaterial = true, connected = true; // Select same

    VoxelSelection selected;
    uint64_t modelRevision = 0;       // of its voxels, when the selection was last compared with them
    std::optional<CellSet> preview;   // what would be selected if the drag ended now
    std::optional<glm::ivec3> shift;  // the arrows are moving the selected voxels by this much

    struct Click { // waits for the renderer to say what is there
        PickQuestion question;
        ImVec2 mouse;
        bool isDouble = false, withCtrl = false;
    };
    uint64_t lastQuestion = 0;
    std::optional<Click> click;
    std::optional<PickAnswer> hover;
    std::optional<Stroke> stroke;
    bool usingGizmo = false, overGizmo = false;
    uint64_t gizmoGesture = 0;
};

struct Notice { // a message over the viewport
    std::string text;
    double time = -1e9;
};

// ---- dialogs ----------------------------------------------------------------------------------------
struct AssetRename { // in the Materials panel
    Uuid id;
    std::string text;
    bool focus = false;
};

struct SunCache { // like EulerCache: what was typed stays, also straight overhead, where every direction is the same
    Uuid entity;
    SunAngles angles;
};

struct Editor::State {
    Uuid selection;      // an entity; selected voxels are in `tools`
    Uuid openGroup;      // null: new voxels are loose. Otherwise they belong to this group
    Uuid renaming;       // entity whose name is being edited in the tree
    std::string renameText;
    bool focusRename = false;

    EulerCache euler;
    SunCache sun;
    CameraControl camera;
    ToolState tools;
    glm::ivec3 typedCell{0}; // in the Voxels panel, in the world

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
    Uuid materialToDelete; // it is in use, so the user is asked
    bool openDeleteMaterial = false;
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
    // The same for an action that may turn out to be impossible. Returns whether it was done.
    bool act(std::string name, Plan plan) const {
        if (!plan.problem.empty()) notify("Not possible: " + plan.problem + ".");
        act(std::move(name), std::move(plan.commands));
        return plan.problem.empty();
    }
    // A change made with a widget that may go on in the next frame: a slider, a text field.
    void change(std::string name, std::vector<Command> commands) const;

    void request(Request r) const { out.requests.push_back(r); }
    void notify(std::string text) const { state.notice = {std::move(text), ImGui::GetTime()}; }
};

bool isBusy(const Editor::State& state); // see Editor::isBusy()

// Starts a new gesture if another widget is active than the last time.
uint64_t currentGesture(Editor::State& state);

void drawViewportPanel(const PanelContext& c);
void drawScenePanel(const PanelContext& c);
void drawInspectorPanel(const PanelContext& c);
void drawVoxelPanel(const PanelContext& c);
void drawVoxelSelection(const PanelContext& c);           // in the inspector
void drawVoxelInfo(const PanelContext& c, Uuid entity); // how many voxels a group has, and how large it is
void drawMaterialsPanel(const PanelContext& c);
void drawStatsPanel(const PanelContext& c);
void drawSettingsPanel(const PanelContext& c);

void drawMenuBar(const PanelContext& c);
void drawDialogs(const PanelContext& c);
void drawDeleteMaterialDialog(const PanelContext& c);

// ---- selecting and grouping (selection.cpp) ---------------------------------------------------------
Uuid home(const Editor::State& state); // where new voxels go, and whose voxels can be selected
void selectEntity(const PanelContext& c, Uuid entity, bool keepVoxels = false); // leaves the open group if it is not in there
void selectVoxels(const PanelContext& c, Uuid entity, CellSet cells, bool keepEntity = false);
void openGroup(const PanelContext& c, Uuid group);
void leaveGroup(const PanelContext& c, bool completely); // or only to the group around it
bool hasSelectedVoxels(const Editor::State& state);
void selectAll(const PanelContext& c); // all loose voxels, or those of the open group
bool canUngroup(const PanelContext& c);
bool isTargetGroup(const PanelContext& c); // the selected entity is a group that could take the selected voxels
void refreshSelection(const PanelContext& c); // drops what does not exist any more

// What the menus, buttons and keys do with whatever is selected.
void deleteSelection(const PanelContext& c);
void duplicateSelection(const PanelContext& c, bool linked);
void groupSelection(const PanelContext& c); // into a new group, or into the selected one
void ungroupSelection(const PanelContext& c); // selected voxels leave the open group

// WASD/QE + right-drag, writing the active camera's Transform through commands.
void updateFlyCamera(const PanelContext& c, bool imageHovered, bool viewportFocused);

// Everything that happens on the image: tools, selection, gizmo and what is drawn over it.
void drawToolButtons(const PanelContext& c);
void updateTools(const PanelContext& c, const ViewportImage& image);
void drawOverlay(const PanelContext& c, const ViewportImage& image);
void updateGizmo(const PanelContext& c, const ViewportImage& image); // the sun has rings instead of arrows. Before updateTools: it comes first at a click

} // namespace vx::editor
