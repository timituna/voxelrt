// The selected entity's components, drawn generically from their visit() field lists (design 5.5).
// A new component type needs no change here.
#include "core/reflect.h"
#include "core/systems.h"
#include "editor/field_editor.h"
#include "editor/panels.h"

#include <format>
#include <string>

namespace vx::editor {
namespace {

// Things the component's fields cannot say: v1 renders one model and one sun.
void drawNotes(const PanelContext& c, Entity entity, std::size_t type) {
    const auto explain = [&](Entity rendered, const char* what) {
        if (rendered == entity) return;
        if (rendered == entt::null || c.world.registry().all_of<Disabled>(entity)) return;
        warningText(std::format("Not shown: v1 renders one {}, and \"{}\" comes first in the scene. Disable that one to see this.",
                                what, nameOf(c.world.registry(), rendered))
                        .c_str());
    };
    if (type == componentIndex<VoxelModelRef>()) explain(renderedModel(c.world), "voxel model");
    if (type == componentIndex<SunLight>()) explain(renderedSun(c.world), "sun");
    const bool needsPose = type == componentIndex<VoxelModelRef>() || type == componentIndex<Camera>() ||
                           type == componentIndex<SunLight>() || type == componentIndex<PointLight>();
    if (needsPose && !c.world.registry().all_of<Transform>(entity)) warningText("Has no effect without a Transform.");
}

void drawComponent(const PanelContext& c, Entity entity, Uuid id, std::size_t type) {
    std::optional<AnyComponent> component = getComponent(c.world.registry(), entity, type);
    if (!component) return;
    const std::string title = displayName(componentName(type));
    const bool removable = type != componentIndex<Name>() && type != componentIndex<ActiveCamera>();
    ImGui::PushID(static_cast<int>(type));
    bool keep = true;
    const bool open = ImGui::CollapsingHeader(title.c_str(), removable ? &keep : nullptr, ImGuiTreeNodeFlags_DefaultOpen);
    if (open) {
        FieldEditor visitor(c.world, id, c.state.euler);
        std::visit([&](auto& value) { visit(value, visitor); }, *component);
        if (visitor.changed) c.emit(SetComponent{id, *component});
        drawNotes(c, entity, type);
        if (type == componentIndex<ActiveCamera>()) ImGui::TextDisabled("The scene is seen through this camera.");
        if (type == componentIndex<Disabled>()) ImGui::TextDisabled("This entity is not rendered.");
        ImGui::Spacing();
    }
    if (!keep) c.emit(RemoveComponent{id, type});
    ImGui::PopID();
}

void drawAddComponentMenu(const PanelContext& c, Entity entity, Uuid id) {
    if (ImGui::Button("Add component", ImVec2(-FLT_MIN, 0.0f))) ImGui::OpenPopup("add component");
    if (!ImGui::BeginPopup("add component")) return;
    for (std::size_t type = 0; type < kComponentTypeCount; ++type) {
        if (hasComponent(c.world.registry(), entity, type)) continue;
        const std::string name = displayName(componentName(type));
        if (ImGui::MenuItem(name.c_str())) c.emit(SetComponent{id, defaultComponent(type)});
    }
    ImGui::EndPopup();
}

} // namespace

void drawInspectorPanel(const PanelContext& c) {
    if (ImGui::Begin(kInspectorWindow)) {
        const Uuid id = c.state.selection;
        const Entity entity = c.world.find(id);
        if (entity == entt::null) {
            ImGui::TextDisabled("Select an entity in the Scene panel.");
        } else {
            ImGui::PushID(static_cast<int>(entt::to_integral(entity)));
            for (std::size_t type = 0; type < kComponentTypeCount; ++type) drawComponent(c, entity, id, type);
            drawAddComponentMenu(c, entity, id);
            ImGui::TextDisabled("%s", toString(id).c_str());
            ImGui::PopID();
        }
    }
    ImGui::End();
}

} // namespace vx::editor
