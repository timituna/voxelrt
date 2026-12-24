// The arrows that move what is selected and the rings that turn the sun (design v2 6.5, v2.5 5).
#include "editor/panels.h"

#include <ImGuizmo.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <cmath>
#include <utility>

namespace vx::editor {
namespace {

// One step of a drag. Returns true while the user moves something; `matrix` is then the new pose.
bool manipulate(const PanelContext& c, const ViewportImage& image, ImGuizmo::OPERATION operation, glm::mat4& matrix) {
    ToolState& tools = c.state.tools;
    ImGuizmo::SetDrawlist();
    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetRect(image.min.x, image.min.y, image.max.x - image.min.x, image.max.y - image.min.y);
    ImGuizmo::AllowAxisFlip(false); // the arrows always point to +x, +y and +z
    const glm::mat4 projection = glm::perspective(image.fovY, image.aspect(), 0.1f, 10000.0f);
    // Keep the mouse away from the handles when something else has it, or when the click is for what is behind
    // them: with a key it changes the selection, and a double-click opens a group. Disabling them would turn them grey.
    ImVec2& mouse = ImGui::GetIO().MousePos;
    const ImVec2 actual = mouse;
    const bool isFree = image.hovered && combineByKeys() == Combine::Replace && !ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !tools.choosesGroup;
    if (!isFree && !tools.usingGizmo) mouse = {-1e6f, -1e6f};
    ImGuizmo::Manipulate(glm::value_ptr(image.cameraFromWorld), glm::value_ptr(projection), operation, ImGuizmo::WORLD, glm::value_ptr(matrix));
    tools.overGizmo = isFree && ImGuizmo::IsOver();
    mouse = actual;

    if (ImGuizmo::IsUsing() && !tools.usingGizmo) tools.gizmoGesture = ++c.state.gesture; // one drag, one undo step
    tools.usingGizmo = ImGuizmo::IsUsing();
    return tools.usingGizmo;
}

bool isMovable(const PanelContext& c, const ViewportImage& image, Uuid id) {
    const Entity entity = c.world.find(id);
    return entity != entt::null && id != image.cameraEntity && c.world.registry().all_of<Transform>(entity) && !c.world.registry().all_of<SunLight>(entity);
}

// Everything that would move, as it is now.
std::optional<Move> beginMove(const PanelContext& c, const ViewportImage& image) {
    const Editor::State& state = c.state;
    Selection moved;
    Move move;
    std::optional<CellBox> box;
    if (!state.selection.cells.empty()) box = solidBounds(state.shown); // of the same cells, but quicker
    move.isWhole = box.has_value();
    if (state.floating) move.offset = state.floating->offset;
    for (const Uuid id : state.selection.entities) {
        if (!isMovable(c, image, id)) continue;
        moved.entities.push_back(id);
        move.entities.emplace_back(id, c.world.registry().get<Transform>(c.world.find(id)));
        move.isWhole |= isGroup(c.world, id) || c.world.registry().all_of<Water>(c.world.find(id));
    }
    const Level level = c.level();
    const bool isOneEntity = !box && moved.entities.size() == 1 && !isGroup(c.world, moved.entities[0]);
    if (box) box = box->movedBy(level.origin + move.offset);
    if (const std::optional<CellBox> others = boundsOf(c.world, level, moved)) box = box ? together(*box, *others) : *others;
    if (!box) return std::nullopt;
    move.box = *box;
    move.middle = glm::vec3(box->lo + box->hi) * 0.5f;
    if (isOneEntity) // exactly on its position
        move.middle = glm::vec3(c.world.registry().get<WorldTransform>(c.world.find(moved.entities[0])).worldFromLocal[3]);
    return move;
}

// The arrows are in the middle of what is selected.
void moveSelection(const PanelContext& c, const ViewportImage& image, std::optional<Move> now) {
    ToolState& tools = c.state.tools;
    const Move& shown = tools.move ? *tools.move : *now;
    glm::mat4 matrix = glm::translate(glm::mat4(1.0f), shown.middle + shown.delta);
    if (!manipulate(c, image, ImGuizmo::TRANSLATE, matrix)) return tools.move.reset();
    if (!tools.move) {
        tools.move = std::move(*now);
        // Voxels that float already keep their step until they are put down.
        tools.move->gesture = c.state.floating ? c.state.floating->gesture : tools.gizmoGesture;
    }
    moveSelected(c, *tools.move, glm::vec3(matrix[3]) - tools.move->middle);
}

// The middle of the scene, or a point in front of the camera while that is not in view.
glm::vec3 middleOfView(const PanelContext& c, const ViewportImage& image) {
    if (const std::optional<CellBox> scene = boundsOfScene(c.world)) {
        const glm::vec3 middle = glm::vec3(scene->lo + scene->hi) * 0.5f;
        const ImVec2 margin((image.max.x - image.min.x) * 0.15f, (image.max.y - image.min.y) * 0.2f);
        const std::optional<ImVec2> at = image.onScreen(middle);
        if (at && at->x > image.min.x + margin.x && at->x < image.max.x - margin.x && at->y > image.min.y + margin.y && at->y < image.max.y - margin.y)
            return middle;
    }
    return glm::vec3(image.worldFromCamera[3]) - glm::normalize(glm::vec3(image.worldFromCamera[2])) * 100.0f;
}

// The sun is infinitely far away: it has a direction but no position. The rings around the middle of the
// scene turn it, and an arrow shows where the light comes from.
void turnSun(const PanelContext& c, const ViewportImage& image, Uuid id) {
    const Entity entity = c.world.find(id);
    const glm::vec3 middle = middleOfView(c, image);
    const glm::vec3 towards = glm::normalize(glm::vec3(c.world.registry().get<WorldTransform>(entity).worldFromLocal[2]));
    const float depth = std::max(1.0f, -(image.cameraFromWorld * glm::vec4(middle, 1.0f)).z);
    const float length = depth * std::tan(image.fovY * 0.5f) * 0.5f;

    ImDrawList& list = *ImGui::GetWindowDrawList();
    constexpr ImU32 kSunColor = IM_COL32(255, 205, 70, 255);
    const glm::vec3 sun = middle + towards * length;
    image.line(list, sun, middle, IM_COL32(0, 0, 0, 150), 5.0f);
    image.line(list, sun, middle, kSunColor, 2.5f);
    const std::optional<ImVec2> tip = image.onScreen(middle), at = image.onScreen(sun);
    const float em = ImGui::GetFontSize();
    if (at) {
        list.AddCircleFilled(*at, em * 0.55f, kSunColor);
        list.AddCircle(*at, em * 0.55f, IM_COL32(0, 0, 0, 170), 0, 1.5f);
    }
    if (const float d = tip && at ? std::hypot(at->x - tip->x, at->y - tip->y) : 0.0f; d > em) { // else it points at the camera
        const float x = (at->x - tip->x) / d * em * 0.9f, y = (at->y - tip->y) / d * em * 0.9f;
        list.AddTriangleFilled(*tip, {tip->x + x - y * 0.45f, tip->y + y + x * 0.45f}, {tip->x + x + y * 0.45f, tip->y + y - x * 0.45f}, kSunColor);
    }

    glm::mat4 matrix(glm::mat4_cast(sunRotation(sunAngles(towards))));
    matrix[3] = glm::vec4(middle, 1.0f);
    ImGuizmo::SetGizmoSizeClipSpace(0.2f);
    const bool turned = manipulate(c, image, ImGuizmo::ROTATE_X | ImGuizmo::ROTATE_Y | ImGuizmo::ROTATE_Z, matrix);
    ImGuizmo::SetGizmoSizeClipSpace(0.1f); // the default
    if (!turned || glm::dot(glm::normalize(glm::vec3(matrix[2])), towards) > 0.9999999f) return;
    Transform next = c.world.registry().get<Transform>(entity);
    next.rotation = sunRotation(sunAngles(glm::vec3(matrix[2])));
    const EntityKey key = keyOf(c.world.registry(), entity);
    c.out.edits.push_back({"Turn " + c.name(id), {SetComponent{key.id, next, key.owner}}, c.state.tools.gizmoGesture, true});
}

} // namespace

void updateGizmo(const PanelContext& c, const ViewportImage& image) {
    ToolState& tools = c.state.tools;
    const Selection& selection = c.state.selection;
    const entt::registry& registry = c.world.registry();
    const bool isPossible = isSelecting(tools.active) && image.hasCamera && !tools.stroke && !(c.state.floating && c.state.floating->isLanding);
    const Entity only = selection.cells.empty() && selection.entities.size() == 1 ? c.world.find(selection.entities[0]) : Entity{entt::null};
    const bool isSun = isPossible && only != entt::null && registry.all_of<SunLight, WorldTransform>(only);
    std::optional<Move> now = isPossible && !isSun ? beginMove(c, image) : std::nullopt;
    if (!isSun && !now) {
        tools.usingGizmo = tools.overGizmo = false;
        tools.move.reset();
        return;
    }
    ImGui::GetWindowDrawList()->PushClipRect(image.min, image.max, true);
    if (isSun) turnSun(c, image, selection.entities[0]);
    else moveSelection(c, image, std::move(now));
    ImGui::GetWindowDrawList()->PopClipRect();
}

} // namespace vx::editor
