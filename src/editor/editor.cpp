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
    ImGuiID center = dockspace, left = 0, right = 0, leftBottom = 0, rightBottom = 0, below = 0;
    ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.19f, &left, &center);
    ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.28f, &right, &center);
    ImGui::DockBuilderSplitNode(left, ImGuiDir_Down, 0.55f, &leftBottom, &left);
    ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.36f, &rightBottom, &right);
    ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.18f, &below, &center);
    ImGui::DockBuilderDockWindow(kConsoleWindow, below);
    ImGui::DockBuilderDockWindow(kSceneWindow, left);
    ImGui::DockBuilderDockWindow(kMaterialsWindow, leftBottom);
    ImGui::DockBuilderDockWindow(kBlueprintsWindow, leftBottom);
    ImGui::DockBuilderDockWindow(kVoxelWindow, leftBottom);
    ImGui::DockBuilderDockWindow(kInspectorWindow, right);
    ImGui::DockBuilderDockWindow(kSettingsWindow, right);
    ImGui::DockBuilderDockWindow(kInputWindow, right);
    ImGui::DockBuilderDockWindow(kStatsWindow, rightBottom);
    ImGui::DockBuilderDockWindow(kViewportWindow, center);
    ImGui::DockBuilderFinish(dockspace);
}

// A layout that was stored before a panel existed would leave that panel floating over the others.
bool isLayoutComplete() {
    for (const char* name : {kSceneWindow, kMaterialsWindow, kBlueprintsWindow, kVoxelWindow, kInspectorWindow, kSettingsWindow, kInputWindow, kStatsWindow, kConsoleWindow, kViewportWindow})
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

void PanelContext::act(std::string name, std::vector<Command> commands) const {
    if (commands.empty()) return;
    putDown(*this); // comes first: the move is a step of its own
    out.edits.push_back({std::move(name), std::move(commands), 0, true});
}
bool PanelContext::act(std::string name, Plan plan) const {
    if (!plan.problem.empty()) notify("Not possible: " + plan.problem + ".");
    else act(std::move(name), std::move(plan.commands));
    return plan.problem.empty();
}
void PanelContext::request(Request r) const {
    if (r == Request::Save || r == Request::CloseProject || r == Request::Quit || r == Request::Play) putDown(*this);
    out.requests.push_back(r);
}
void PanelContext::change(std::string name, std::vector<Command> commands) const {
    putDown(*this);
    out.edits.push_back({std::move(name), std::move(commands), currentGesture(state), true});
}

Editor::Editor() : state_(std::make_unique<State>()) {}
Editor::~Editor() = default;

Output Editor::draw(const World& world, const FrameInfo& frame) {
    Output out;
    const PanelContext context{world, frame, *state_, out};
    currentGesture(*state_); // notices that a widget was released since the last frame
    out.previewWaves = state_->previewWaves && !context.isPlaying();
    refresh(context);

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
    drawBlueprintsPanel(context);
    drawVoxelPanel(context);
    drawInspectorPanel(context);
    drawSettingsPanel(context);
    drawInputPanel(context);
    drawStatsPanel(context);
    drawConsolePanel(context);
    drawViewportPanel(context);
    drawDialogs(context);
    if (out.openProject || out.importVox || out.unsavedAnswer) putDown(context);
    return out;
}

void Editor::reset() {
    edited_.reset();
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

void Editor::addProblems(std::string title, std::vector<std::string> lines) {
    if (!state_->openProblems) return showProblems(std::move(title), std::move(lines));
    state_->problems.insert(state_->problems.end(), lines.begin(), lines.end());
}

void Editor::askAboutUnsavedChanges(std::string before) {
    state_->unsavedBefore = std::move(before);
    state_->openUnsaved = true;
}

void Editor::onFolderChosen(std::string path) {
    state_->openPath = std::move(path);
}

void Editor::onImageChosen(std::string path) {
    state_->image.path = std::move(path);
}
void Editor::onVoxFileChosen(std::string path) {
    state_->importPath = std::move(path);
}

void Editor::onEntityDestroyed(const EntityDestroyed& event) {
    if (state_->renaming == event.id) state_->renaming = {};
}

void Editor::onEditRefused(const Edit& edit, const std::string& reason) {
    showMessage("Not possible: " + reason);
    state_->made.reset();
    std::optional<Floating>& floating = state_->floating;
    if (state_->tools.move && state_->tools.move->gesture == edit.gesture) state_->tools.move->isRefused = true;
    if (!floating || floating->gesture != edit.gesture) return;
    if (floating->isLanding) { // nothing is lost: they float on
        floating->isLanding = false;
        state_->deferred = nullptr;
    } else if (!floating->isLifted) { // they are still in the world
        if (floating->isCopy) state_->selection = {};
        floating.reset();
        state_->isShownCurrent = false;
    }
}

bool isBusy(const Editor::State& state) {
    return ImGui::IsAnyItemActive() || state.tools.stroke || state.tools.click || state.tools.usingGizmo || state.deferred;
}
bool Editor::isBusy() const {
    return editor::isBusy(*state_);
}

std::optional<Edit> Editor::unfinishedMove(const World& world) const {
    return landing(world, *state_);
}
std::optional<Edit> Editor::finishMove(const World& world) {
    std::optional<Edit> edit = landing(world, *state_);
    if (edit) state_->floating->isLanding = true;
    return edit;
}

glm::uvec2 Editor::viewportPixels() const {
    return state_->viewportPixels;
}

void Editor::select(Uuid entity) {
    state_->openGroup = {};
    state_->selection = {{}, {entity}};
    state_->made.reset();
    state_->floating.reset();
    state_->isShownCurrent = false;
}

Uuid Editor::selectedEntity() const {
    const Selection& selection = state_->selection;
    return selection.entities.size() == 1 ? selection.entities[0] : Uuid{};
}

void Editor::beginPlay() {
    state_->tools.stroke.reset(); // what the mouse was doing is over
    state_->tools.click.reset();
    state_->tools.move.reset();
    edited_ = std::exchange(state_, std::make_unique<State>());
    state_->camera.speed = edited_->camera.speed;
    state_->tools.lastQuestion = edited_->tools.lastQuestion; // so that no answer is taken for that to another question
    state_->tools.material = edited_->tools.material;
    state_->layoutChecked = true;
    state_->viewportPixels = edited_->viewportPixels;
    if (edited_->selection.entities.size() == 1) state_->selection.entities = edited_->selection.entities;
}

void Editor::endPlay() {
    if (!edited_) return;
    edited_->camera.speed = state_->camera.speed;
    edited_->tools.lastQuestion = state_->tools.lastQuestion;
    edited_->viewportPixels = state_->viewportPixels;
    edited_->linesSeen = state_->linesSeen;
    edited_->notice = state_->notice;
    state_ = std::move(edited_);
}

ViewAdditions Editor::additions(const World& world) {
    ViewAdditions result{.openGroup = state_->openGroup, .cameraEffects = state_->previewEffects};
    const std::optional<Level> level = levelOf(world, state_->openGroup);
    if (!level || state_->shown.chunks.empty()) return result;
    result.selection = &state_->shown;
    result.selectionOrigin = level->origin + (state_->floating ? state_->floating->offset : glm::ivec3(0));
    return result;
}

} // namespace vx::editor
