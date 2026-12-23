#include "editor/editor.h"

#include "editor/panels.h"
#include "editor/widgets.h"

#include <ImGuizmo.h>
#include <imgui_internal.h> // DockBuilder: the default layout

namespace vx::editor {
namespace {

void buildDefaultLayout(ImGuiID dockspace) {
    ImGui::DockBuilderRemoveNode(dockspace);
    ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace, ImGui::GetMainViewport()->WorkSize);
    ImGuiID center = dockspace, left = 0, right = 0, leftBottom = 0, rightBottom = 0;
    ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.19f, &left, &center);
    ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.28f, &right, &center);
    ImGui::DockBuilderSplitNode(left, ImGuiDir_Down, 0.55f, &leftBottom, &left);
    ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.36f, &rightBottom, &right);
    ImGui::DockBuilderDockWindow(kSceneWindow, left);
    ImGui::DockBuilderDockWindow(kMaterialsWindow, leftBottom);
    ImGui::DockBuilderDockWindow(kVoxelWindow, leftBottom);
    ImGui::DockBuilderDockWindow(kInspectorWindow, right);
    ImGui::DockBuilderDockWindow(kSettingsWindow, right);
    ImGui::DockBuilderDockWindow(kStatsWindow, rightBottom);
    ImGui::DockBuilderDockWindow(kViewportWindow, center);
    ImGui::DockBuilderFinish(dockspace);
}

// A layout that was stored before a panel existed would leave that panel floating over the others.
bool isLayoutComplete() {
    for (const char* name : {kSceneWindow, kMaterialsWindow, kVoxelWindow, kInspectorWindow, kSettingsWindow, kStatsWindow, kViewportWindow})
        if (!ImGui::FindWindowSettingsByID(ImHashStr(name))) return false;
    return true;
}

} // namespace

uint64_t currentGesture(Editor::State& state) {
    const ImGuiID active = ImGui::GetActiveID();
    if (active != state.gestureWidget) {
        state.gestureWidget = active;
        ++state.gesture;
    }
    return active == 0 ? 0 : state.gesture;
}

void PanelContext::change(std::string name, std::vector<Command> commands) const {
    out.edits.push_back({std::move(name), std::move(commands), currentGesture(state), true});
}

Editor::Editor() : state_(std::make_unique<State>()) {}
Editor::~Editor() = default;

Output Editor::draw(const World& world, const FrameInfo& frame) {
    Output out;
    const PanelContext context{world, frame, *state_, out};
    currentGesture(*state_); // notices that a widget was released since the last frame
    refreshSelection(context);

    ImGuizmo::BeginFrame();
    drawMenuBar(context);

    const ImGuiID dockspace = ImGui::GetID("dockspace");
    if (state_->resetLayout || !ImGui::DockBuilderGetNode(dockspace) || (!state_->layoutChecked && !isLayoutComplete())) {
        buildDefaultLayout(dockspace);
        state_->resetLayout = false;
    }
    state_->layoutChecked = true;
    ImGui::DockSpaceOverViewport(dockspace);

    drawScenePanel(context);
    drawMaterialsPanel(context);
    drawVoxelPanel(context);
    drawInspectorPanel(context);
    drawSettingsPanel(context);
    drawStatsPanel(context);
    drawViewportPanel(context);
    drawDialogs(context);
    return out;
}

void Editor::reset() {
    const CameraControl camera = state_->camera;
    state_ = std::make_unique<State>();
    state_->camera.speed = camera.speed;
}

void Editor::showMessage(std::string message) {
    state_->notice = {.text = std::move(message), .time = ImGui::GetTime()};
}

void Editor::showProblems(std::string title, std::vector<std::string> lines) {
    state_->problemsTitle = std::move(title);
    state_->problems = std::move(lines);
    state_->openProblems = true;
}

void Editor::askAboutUnsavedChanges(std::string before) {
    state_->unsavedBefore = std::move(before);
    state_->openUnsaved = true;
}

void Editor::onFolderChosen(std::string path) {
    state_->openPath = std::move(path);
}

void Editor::onVoxFileChosen(std::string path) {
    state_->importPath = std::move(path);
}

void Editor::onEntityDestroyed(const EntityDestroyed& event) {
    if (state_->selection == event.id) state_->selection = {};
    if (state_->openGroup == event.id) state_->openGroup = {};
    if (state_->renaming == event.id) state_->renaming = {};
}

bool isBusy(const Editor::State& state) {
    return ImGui::IsAnyItemActive() || state.tools.stroke || state.tools.click || state.tools.usingGizmo;
}
bool Editor::isBusy() const {
    return editor::isBusy(*state_);
}

glm::uvec2 Editor::viewportPixels() const {
    return state_->viewportPixels;
}

void Editor::select(Uuid entity) {
    state_->selection = entity;
    state_->openGroup = {};
    state_->tools.selected = {.entity = {}, .cells = {}, .revision = state_->tools.selected.revision + 1};
}

Highlight Editor::highlight() const {
    const ToolState& tools = state_->tools;
    const CellSet& cells = tools.preview ? *tools.preview : tools.selected.cells;
    Highlight result{.front = state_->openGroup, .entity = {}, .revision = tools.selected.revision};
    if (cells.empty()) return result;
    result.entity = tools.preview ? home(*state_) : tools.selected.entity;
    result.cells = &cells;
    return result;
}

Uuid Editor::selection() const {
    return state_->selection;
}

} // namespace vx::editor
