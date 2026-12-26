// Internal to vx_editor: the state shared by the panels and one function per panel.
// Everything here is editor-only and therefore not part of the World (design 5.1).
#pragma once

#include "editor/actions.h"
#include "editor/editor.h"
#include "editor/field_editor.h"
#include "editor/viewport_image.h"

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vx::editor {

inline constexpr const char* kViewportWindow = "Viewport";
inline constexpr const char* kSceneWindow = "Scene";
inline constexpr const char* kInspectorWindow = "Inspector";
inline constexpr const char* kInputWindow = "Input";
inline constexpr const char* kVoxelWindow = "Voxels";
inline constexpr const char* kMaterialsWindow = "Materials";
inline constexpr const char* kBlueprintsWindow = "Blueprints";
inline constexpr const char* kStatsWindow = "Stats";
inline constexpr const char* kSettingsWindow = "Settings";
inline constexpr const char* kConsoleWindow = "Console";

inline constexpr const char* kBlueprintDrag = "VX_BLUEPRINT"; // drag and drop: the Uuid of a definition

struct CameraControl {
    float speed = 60.0f; // voxels per second. Changed only by the toolbar, where it is visible
    bool looking = false;
};

struct PanelContext;

// ---- tools (design v2.5 3 and 4) --------------------------------------------------------------------
enum class Tool { Select, Place, Erase, Paint, PickMaterial, BoxFill, BoxErase, BoxSelect, BrushSelect, Connected };
inline constexpr std::array kTools{Tool::Select,  Tool::Place,    Tool::Erase,     Tool::Paint,       Tool::PickMaterial,
                                   Tool::BoxFill, Tool::BoxErase, Tool::BoxSelect, Tool::BrushSelect, Tool::Connected}; // keys 1 to 9 and 0
inline bool isSelecting(Tool tool) { // these show the arrows that move what is selected
    return tool == Tool::Select || tool == Tool::BoxSelect || tool == Tool::BrushSelect || tool == Tool::Connected;
}

enum class Combine { Replace, Add, Remove }; // a new selection with the one before

struct Stroke { // a drag with one of the tools; cells are those of the world
    Tool tool = Tool::Place;
    uint64_t gesture = 0;    // all of it is one undo step
    int axis = 1, side = 1;  // of the clicked face, and where it looks
    int layer = 0;           // Place and Erase stay in one layer of cells ...
    float plane = 0.0f;      // ... and follow the mouse on the clicked face
    glm::ivec3 firstCell{0}, lastCell{0};
    ImVec2 lastMouse;
    CellSet visited;         // each cell once, not everything that lies on top of each other there

    // Boxes: the drag draws a rectangle on the face; then the mouse moves the far side until the next click.
    bool setsDepth = false;
    int depth = 0;           // layers in front of the face; negative: behind it
    int wheel = 0;           // turned by so much, for looking along the axis
    glm::vec3 corner{0.0f};  // where the mouse was on the face at the end of the drag
    ImVec2 releasedAt;
    bool hasMoved = false;

    Combine combine = Combine::Replace; // of the tools that select
    std::optional<Selection> before;    // Brush select: what the painted voxels are combined with
    CellBox foundIn;                    // Box select: the box for which `found` says what is in it
    std::string found;
};

struct Move { // a drag of the arrows
    uint64_t gesture = 0;
    glm::vec3 middle{0.0f};  // of what is moved, at the start
    glm::vec3 delta{0.0f};   // so far
    glm::ivec3 offset{0};    // of the floating voxels, at the start
    std::vector<std::pair<Uuid, Transform>> entities; // at the start
    CellBox box;             // likewise
    bool isWhole = false;    // by whole voxels
    bool isRefused = false;
};

struct ToolState {
    Tool active = Tool::Select;
    MaterialNumber material = kDefaultNumber; // the brushes use it and the material editor shows it
    bool sameMaterial = true;                 // Connected
    bool choosesGroup = false;                // the next click says to which group the selection is added

    struct Click { // waits for the renderer to say what is there
        PickQuestion question;
        ImVec2 mouse;
        bool isDouble = false;
        Combine combine = Combine::Replace;
    };
    uint64_t lastQuestion = 0;
    std::optional<Click> click;
    std::optional<PickAnswer> hover;
    std::optional<Stroke> stroke;
    std::optional<Move> move;
    bool usingGizmo = false, overGizmo = false;
    uint64_t gizmoGesture = 0;
};

// Selected voxels that were moved or copied. They are not in the world until they are put down, so nothing that
// they pass on the way is damaged (design v2.5 4). Everything until then is one undo step.
struct Floating {
    glm::ivec3 offset{0};   // from Selection::cells
    uint64_t gesture = 0;
    std::string name;       // of the undo step
    bool isCopy = false;    // the originals are still in the world
    bool hasStep = false;   // the history has a step with this gesture
    bool isLifted = false;  // the edit that took them out of the world was performed
    bool isLanding = false; // the edit that puts them down is on its way
};

struct Notice { // a message over the viewport
    std::string text;
    double time = -1e9;
};

// ---- dialogs ----------------------------------------------------------------------------------------
struct AssetRename { // in the Materials and Blueprints panels
    Uuid id;
    std::string text;
    bool focus = false;
};

struct SunCache { // like EulerCache: what was typed stays, also straight overhead, where every direction is the same
    Uuid entity;
    SunAngles angles;
};

struct NewScript { // the dialog that asks for its name
    Uuid entity; // that gets it
    std::string name;
    bool open = false;
};

struct WantedKey { // the dialog that waits for a key
    std::string action;
    std::size_t place = 0; // among the keys of the action
    bool open = false;
};
struct EditedText { // a name that is not finished yet
    std::size_t index = ~std::size_t{0}; // of the entry it belongs to
    std::string text;
};

// What an edit of this frame makes, to be selected in the next one, when it exists.
struct Made {
    Uuid openGroup;
    Selection selection;
};

struct Editor::State {
    Uuid openGroup;      // null: new voxels are loose. Otherwise they belong to this group
    Selection selection; // on the level of the open group; all of it exists
    std::optional<Made> made;
    std::optional<Floating> floating;
    VoxelVolume shown;   // a copy of the selected voxels: the renderer draws it over everything else
    uint64_t shownNumber = 0; // of its last change
    bool isShownCurrent = true;
    std::pair<uint64_t, uint64_t> seenVoxels; // identity and revision of the level's voxels when the selection was last compared with them
    std::function<void(const PanelContext&)> deferred; // waits until nothing floats any more

    Uuid renaming; // entity whose name is being edited in the tree
    std::string renameText;
    bool focusRename = false;
    Uuid showInTree; // scroll there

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
    bool showsDetail = false; // of materials: the images besides those for the colour
    bool openProjectSettings = false, openOpenProject = false, openImport = false, openImage = false, openUnsaved = false, openProblems = false;
    std::string openPath, importPath, unsavedBefore, problemsTitle;
    ImageChoice image; // that the user is choosing a file for
    std::vector<std::string> problems;
    MaterialNumber newMaterial = kAir;      // becomes the active one as soon as it exists
    MaterialNumber materialToDelete = kAir; // it is in use, so the user is asked
    bool openDeleteMaterial = false;
    bool openCapture = false;
    Uuid blueprintToDelete;
    bool openDeleteBlueprint = false;
    AssetRename assetRename;
    NewScript newScript;
    WantedKey wantedKey;
    EditedText actionName; // in the Input panel

    bool previewWaves = false; // design v3 8.1
    bool previewEffects = true; // those of the camera, while the scene is edited

    // play (design v3 3)
    HeldValue held;
    double inputSince = -1.0; // when the game got the keyboard and the mouse; negative: it does not have them
    uint64_t linesSeen = 0; // in the console
    bool scrollConsole = false;
};

struct PanelContext {
    const World& world;
    const FrameInfo& frame;
    Editor::State& state;
    Output& out;

    // One complete user action, such as a menu item or a button: always an undo step of its own. What it does must
    // not depend on voxels that float at the moment: see whenSettled().
    void act(std::string name, std::vector<Command> commands) const;
    // The same for an action that may turn out to be impossible. Returns whether it was done.
    bool act(std::string name, Plan plan) const;
    // A change made with a widget that may go on in the next frame: a slider, a text field.
    void change(std::string name, std::vector<Command> commands) const;

    void request(Request r) const; // the app performs the edits of the frame first
    bool isPlaying() const { return frame.play != PlayState::Edit; } // running or paused: only values can be changed
    void notify(std::string text) const { state.notice = {std::move(text), ImGui::GetTime()}; }

    Level level() const { return *levelOf(world, state.openGroup); } // refresh() makes sure that it exists
    std::string name(Uuid entity) const { return quoted(nameOf(world.registry(), world.find(entity))); }
};

bool isBusy(const Editor::State& state); // see Editor::isBusy()

// Starts a new gesture if another widget is active than the last time.
uint64_t currentGesture(Editor::State& state);

void drawViewportPanel(const PanelContext& c);
void drawScenePanel(const PanelContext& c);
void drawInspectorPanel(const PanelContext& c);
void drawVoxelPanel(const PanelContext& c);
void drawVoxelSelection(const PanelContext& c);                 // in the inspector
void drawVoxelInfo(const PanelContext& c, const VoxelVolume& volume); // how many, how large, and of which materials
void drawMaterialsPanel(const PanelContext& c);
void drawBlueprintsPanel(const PanelContext& c);
void drawStatsPanel(const PanelContext& c);
void drawSettingsPanel(const PanelContext& c);
void drawConsolePanel(const PanelContext& c);
void drawInputPanel(const PanelContext& c);
void drawKeyDialog(const PanelContext& c);

// ---- play (play_controls.cpp, script_editor.cpp) ------------------------------------------------------
void drawPlayControls(const PanelContext& c); // in the menu bar
void playShortcuts(const PanelContext& c);
void drawPlayNotice(const PanelContext& c);   // at the top of a panel whose changes are lost at the end
void drawPlayFrame();                         // around the window that is being drawn

// The fields of a Scripts component. Returns true if something was changed.
bool drawScripts(const PanelContext& c, Entity entity, Scripts& scripts);
// A list of the objects that something of `entity` can mean. Returns true if another one was chosen.
bool drawObjectChoice(const PanelContext& c, Entity entity, const char* name, Uuid& value);
// `nothing` is what null is called, and `target` where an image goes that the user adds here. True: `image` is another one.
bool chooseImage(const PanelContext& c, const char* name, Uuid& image, const char* nothing, const ImageChoice& target);
void drawScriptMenu(const PanelContext& c, Uuid entity); // the items: attach one of them, or a new one
void drawNewScriptDialog(const PanelContext& c);

void drawMenuBar(const PanelContext& c);
void drawDialogs(const PanelContext& c);
void drawCaptureDialog(const PanelContext& c);
void drawDeleteMaterialDialog(const PanelContext& c);
void drawDeleteBlueprintDialog(const PanelContext& c);

// ---- what is selected (selection.cpp) ---------------------------------------------------------------
// At the start of each frame: drops what does not exist any more, and does what was waiting for that.
void refresh(const PanelContext& c);

// Does it now, or in the next frame if voxels have to be put down first. Everything that reads or changes the
// voxels or the selection goes through here.
void whenSettled(const PanelContext& c, std::function<void(const PanelContext&)> action);
bool putDown(const PanelContext& c); // false: nothing floats
std::optional<Edit> landing(const World& world, const Editor::State& state); // the edit that puts them down

void select(const PanelContext& c, Selection selection); // only when settled, and only what exists
void selectMade(const PanelContext& c, Selection selection); // what the edits of this frame make
void selectEntity(const PanelContext& c, Uuid entity, Combine how = Combine::Replace); // on whatever level it is: opens the group around it
void deselect(const PanelContext& c);
void selectAll(const PanelContext& c); // all voxels of the level
Selection combined(const Selection& before, const Selection& now, Combine how);
Combine combineByKeys(); // Shift adds, Alt or Ctrl removes

void openGroup(const PanelContext& c, Uuid group); // null: back to the scene
void leaveGroup(const PanelContext& c);            // to the level above
std::string describe(const PanelContext& c, std::size_t voxels, const std::vector<Uuid>& entities); // "12 voxels, 2 groups"
std::string describeSelection(const PanelContext& c);
std::string memoryWarning(const FrameInfo& f); // empty: there is enough left on the graphics card

// What the menus, buttons and keys do with whatever is selected.
void deleteSelected(const PanelContext& c);
void duplicateSelected(const PanelContext& c, bool linked);
void groupSelected(const PanelContext& c);
void addSelectedTo(const PanelContext& c, Uuid group);
void takeOutSelected(const PanelContext& c);
void ungroupSelected(const PanelContext& c);
void paintSelected(const PanelContext& c);
void makeSelectedIndependent(const PanelContext& c);
bool hasSelectedGroup(const PanelContext& c);
Uuid selectedGroup(const PanelContext& c); // if that is all that is selected
void undo(const PanelContext& c);

// The edits of a drag that moves the selection by `delta` since its start.
void moveSelected(const PanelContext& c, Move& move, glm::vec3 delta);

// WASD/QE + right-drag, writing the active camera's Transform through commands.
void updateFlyCamera(const PanelContext& c, bool imageHovered, bool viewportFocused);

// Everything that happens on the image: tools, selection, gizmo and what is drawn over it.
void drawToolButtons(const PanelContext& c);
void setTool(const PanelContext& c, Tool tool);
void updateTools(const PanelContext& c, const ViewportImage& image);
void selectInPlay(const PanelContext& c, const ViewportImage& image); // instead of the tools
void drawInPlay(const PanelContext& c, const ViewportImage& image);   // instead of the overlay
void drawOverlay(const PanelContext& c, const ViewportImage& image);
void acceptBlueprint(const PanelContext& c, const ViewportImage& image); // dropped on the image. Right after drawing that
void updateGizmo(const PanelContext& c, const ViewportImage& image); // the sun has rings instead of arrows. Before updateTools: it comes first at a click

} // namespace vx::editor
