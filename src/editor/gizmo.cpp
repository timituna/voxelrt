// The arrows that move what is selected and the rings that turn the sun (design v2 6.5, ADR-0033).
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
    // them: Ctrl+click adds to the selection and a double-click opens a group. Disabling them would turn them grey.
    ImVec2& mouse = ImGui::GetIO().MousePos;
    const ImVec2 actual = mouse;
    const bool isFree = image.hovered && !ImGui::GetIO().KeyCtrl && !ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    if (!isFree && !tools.usingGizmo) mouse = {-1e6f, -1e6f};
    ImGuizmo::Manipulate(glm::value_ptr(image.cameraFromWorld), glm::value_ptr(projection), operation, ImGuizmo::WORLD, glm::value_ptr(matrix));
    tools.overGizmo = isFree && ImGuizmo::IsOver();
    mouse = actual;

    if (ImGuizmo::IsUsing() && !tools.usingGizmo) tools.gizmoGesture = ++c.state.gesture; // one drag, one undo step
    tools.usingGizmo = ImGuizmo::IsUsing();
    return tools.usingGizmo;
}

// The arrows of a group are in the middle of its voxels, wherever its position is.
void moveEntity(const PanelContext& c, const ViewportImage& image, Entity entity, const WorldTransform& pose) {
    const glm::vec3 position(pose.worldFromLocal[3]);
    const std::optional<CellBox> box = boundsOf(c.world, c.state.selection);
    const glm::vec3 offset = box ? glm::vec3(box->lo + box->hi) * 0.5f - position : glm::vec3(0.0f);
    glm::mat4 matrix = glm::translate(glm::mat4(1.0f), position + offset);
    if (!manipulate(c, image, ImGuizmo::TRANSLATE, matrix)) return;
    const Transform moved = movedTo(c.world, c.state.selection, glm::vec3(matrix[3]) - offset);
    if (moved == c.world.registry().get<Transform>(entity)) return;
    c.out.edits.push_back({"Move " + quoted(nameOf(c.world.registry(), entity)), {SetComponent{c.state.selection, moved}}, c.state.tools.gizmoGesture, true});
}

// Shows where the selected voxels would go. They move when the button is released: on the way they would
// replace everything they pass.
void moveVoxelSelection(const PanelContext& c, const ViewportImage& image) {
    ToolState& tools = c.state.tools;
    const std::optional<PlacedVoxels> placed = placedVoxels(c.world, tools.selected.entity);
    const std::optional<CellBox> box = tools.selected.cells.bounds();
    if (!placed || !box) return;
    const glm::vec3 middle = glm::vec3(box->lo + box->hi) * 0.5f + glm::vec3(placed->origin);
    glm::mat4 matrix = glm::translate(glm::mat4(1.0f), middle + glm::vec3(tools.shift.value_or(glm::ivec3(0))));
    if (manipulate(c, image, ImGuizmo::TRANSLATE, matrix)) {
        tools.shift = glm::ivec3(glm::round(glm::vec3(matrix[3]) - middle));
        return;
    }
    const glm::ivec3 shift = std::exchange(tools.shift, std::nullopt).value_or(glm::ivec3(0));
    if (shift == glm::ivec3(0) || !c.act("Move voxels", shiftVoxels(c.world, tools.selected, shift))) return;
    selectVoxels(c, tools.selected.entity, tools.selected.cells.movedBy(shift), true);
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
void turnSun(const PanelContext& c, const ViewportImage& image, Entity entity, const WorldTransform& pose) {
    const glm::vec3 middle = middleOfView(c, image);
    const glm::vec3 towards = glm::normalize(glm::vec3(pose.worldFromLocal[2]));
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
    const Transform next = sunTurnedTo(c.world, c.state.selection, sunAngles(glm::vec3(matrix[2])));
    c.out.edits.push_back({"Turn " + quoted(nameOf(c.world.registry(), entity)), {SetComponent{c.state.selection, next}}, c.state.tools.gizmoGesture, true});
}

} // namespace

void updateGizmo(const PanelContext& c, const ViewportImage& image) {
    ToolState& tools = c.state.tools;
    const entt::registry& registry = c.world.registry();
    const Entity entity = c.world.find(c.state.selection);
    const WorldTransform* pose = entity == entt::null ? nullptr : registry.try_get<WorldTransform>(entity);
    const bool isPossible = isSelecting(tools.active) && image.hasCamera && !tools.stroke;
    const bool movesVoxels = isPossible && hasSelectedVoxels(c.state);
    const bool movesEntity = isPossible && !movesVoxels && pose && registry.all_of<Transform>(entity) && c.state.selection != image.cameraEntity &&
                             c.state.selection != kLooseVoxels;
    if (!movesVoxels && !movesEntity) {
        tools.usingGizmo = tools.overGizmo = false;
        tools.shift.reset();
        return;
    }
    ImGui::GetWindowDrawList()->PushClipRect(image.min, image.max, true);
    if (movesVoxels) moveVoxelSelection(c, image);
    else if (registry.all_of<SunLight>(entity)) turnSun(c, image, entity, *pose);
    else moveEntity(c, image, entity, *pose);
    ImGui::GetWindowDrawList()->PopClipRect();
}

} // namespace vx::editor
