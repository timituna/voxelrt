// The move gizmo (design v2 6.5).
#include "editor/panels.h"

#include <ImGuizmo.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace vx::editor {

void updateGizmo(const PanelContext& c, const ViewportImage& image) {
    ToolState& tools = c.state.tools;
    const Entity entity = c.world.find(c.state.selection);
    const WorldTransform* pose = entity == entt::null ? nullptr : c.world.registry().try_get<WorldTransform>(entity);
    const bool shown = tools.active == Tool::Select && image.hasCamera && pose && c.world.registry().all_of<Transform>(entity) &&
                       c.state.selection != image.cameraEntity;
    if (!shown) {
        tools.usingGizmo = false;
        return;
    }
    ImGuizmo::SetDrawlist();
    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetRect(image.min.x, image.min.y, image.max.x - image.min.x, image.max.y - image.min.y);
    ImGuizmo::AllowAxisFlip(false); // the arrows always point to +x, +y and +z
    ImGuizmo::Enable(image.hovered || tools.usingGizmo);

    const glm::vec3 before(pose->worldFromLocal[3]);
    glm::mat4 matrix = glm::translate(glm::mat4(1.0f), before);
    const glm::mat4 projection = glm::perspective(image.fovY, image.aspect(), 0.1f, 10000.0f);
    ImGuizmo::Manipulate(glm::value_ptr(image.cameraFromWorld), glm::value_ptr(projection), ImGuizmo::TRANSLATE, ImGuizmo::WORLD,
                         glm::value_ptr(matrix));

    if (ImGuizmo::IsUsing() && !tools.usingGizmo) tools.gizmoGesture = ++c.state.gesture; // one drag, one undo step
    tools.usingGizmo = ImGuizmo::IsUsing();
    if (!tools.usingGizmo) return;
    const Transform moved = movedTo(c.world, c.state.selection, glm::vec3(matrix[3]));
    if (moved == c.world.registry().get<Transform>(entity)) return;
    c.out.edits.push_back({"Move " + quoted(nameOf(c.world.registry(), entity)), {SetComponent{c.state.selection, moved}}, tools.gizmoGesture, true});
}

} // namespace vx::editor
