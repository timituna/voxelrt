#include "editor/editor.h"

#include "editor/panels.h"
#include "editor/widgets.h"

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
    ImGui::DockBuilderDockWindow(kVoxelWindow, leftBottom);
    ImGui::DockBuilderDockWindow(kInspectorWindow, right);
    ImGui::DockBuilderDockWindow(kSettingsWindow, right);
    ImGui::DockBuilderDockWindow(kStatsWindow, rightBottom);
    ImGui::DockBuilderDockWindow(kViewportWindow, center);
    ImGui::DockBuilderFinish(dockspace);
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

    drawMenuBar(context);

    const ImGuiID dockspace = ImGui::GetID("dockspace");
    if (state_->resetLayout || !ImGui::DockBuilderGetNode(dockspace)) {
        buildDefaultLayout(dockspace);
        state_->resetLayout = false;
    }
    ImGui::DockSpaceOverViewport(dockspace);

    drawScenePanel(context);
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
    state_->message = std::move(message);
    state_->messageTime = ImGui::GetTime();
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

void Editor::onEntityDestroyed(const EntityDestroyed& event) {
    if (state_->selection == event.id) state_->selection = {};
    if (state_->renaming == event.id) state_->renaming = {};
}

bool Editor::isBusy() const {
    return ImGui::IsAnyItemActive();
}

glm::uvec2 Editor::viewportPixels() const {
    return state_->viewportPixels;
}

void Editor::select(Uuid entity) {
    state_->selection = entity;
}

Uuid Editor::selection() const {
    return state_->selection;
}

} // namespace vx::editor
