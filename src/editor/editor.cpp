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

Editor::Editor() : state_(std::make_unique<State>()) {}
Editor::~Editor() = default;

Output Editor::draw(const World& world, const FrameInfo& frame) {
    Output out;
    const PanelContext context{world, frame, *state_, out};

    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("View")) {
            if (ImGui::MenuItem("Reset layout")) state_->resetLayout = true;
            ImGui::EndMenu();
        }
        ImGui::EndMainMenuBar();
    }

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
    return out;
}

void Editor::reportError(std::string message) {
    state_->error = std::move(message);
    state_->errorTime = ImGui::GetTime();
}

void Editor::onEntityDestroyed(const EntityDestroyed& event) {
    if (state_->selection == event.id) state_->selection = {};
    if (state_->renaming == event.id) state_->renaming = {};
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
