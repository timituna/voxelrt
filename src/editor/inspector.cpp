// The selected entity's components, drawn generically from their visit() field lists (design 5.5).
// A new component type needs no change here.
#include "core/reflect.h"
#include "core/systems.h"
#include "editor/field_editor.h"
#include "editor/panels.h"

#include <cctype>
#include <format>
#include <string>

namespace vx::editor {
namespace {

std::string lowerFirst(std::string text) {
    if (!text.empty()) text[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(text[0])));
    return text;
}

// Things the component's fields cannot say.
void drawNotes(const PanelContext& c, Entity entity, std::size_t type) {
    const entt::registry& registry = c.world.registry();
    if (type == componentIndex<SunLight>()) {
        const Entity sun = renderedSun(c.world);
        if (sun != entity && sun != entt::null && !registry.all_of<Disabled>(entity))
            warningText(std::format("Not used: a scene has one sun, and \"{}\" comes first. Disable that one to see this.",
                                    nameOf(registry, sun)).c_str());
    }
    if (type == componentIndex<VoxelModelRef>()) {
        const AssetInfo* info = c.world.assets().models.info(registry.get<VoxelModelRef>(entity).model);
        if (info && info->missing) warningText("The file of this model is missing or damaged, so it is not shown.");
    }
    const bool needsPose = type == componentIndex<VoxelModelRef>() || type == componentIndex<Camera>() ||
                           type == componentIndex<SunLight>() || type == componentIndex<PointLight>();
    if (needsPose && !registry.all_of<Transform>(entity)) warningText("Has no effect without a Transform.");
}

// Voxel models do not rotate, so their Transform shows no rotation (design v2 4.1).
void visitVisibleFields(const entt::registry& registry, Entity entity, AnyComponent& component, FieldEditor& fields) {
    Transform* transform = std::get_if<Transform>(&component);
    if (transform && registry.all_of<VoxelModelRef>(entity)) fields("position", transform->position);
    else std::visit([&](auto& value) { visit(value, fields); }, component);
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
        visitVisibleFields(c.world.registry(), entity, *component, visitor);
        if (visitor.changed) c.change("Change " + lowerFirst(title), {SetComponent{id, *component}});
        drawNotes(c, entity, type);
        if (type == componentIndex<ActiveCamera>()) ImGui::TextDisabled("The scene is seen through this camera.");
        if (type == componentIndex<Disabled>()) ImGui::TextDisabled("This entity is not rendered.");
        ImGui::Spacing();
    }
    if (!keep) c.act("Remove " + lowerFirst(title), {RemoveComponent{id, type}});
    ImGui::PopID();
}

void drawAddComponentMenu(const PanelContext& c, Entity entity, Uuid id) {
    if (ImGui::Button("Add component", ImVec2(-FLT_MIN, 0.0f))) ImGui::OpenPopup("add component");
    if (!ImGui::BeginPopup("add component")) return;
    for (std::size_t type = 0; type < kComponentTypeCount; ++type) {
        if (hasComponent(c.world.registry(), entity, type)) continue;
        const std::string name = displayName(componentName(type));
        if (ImGui::MenuItem(name.c_str())) c.act("Add " + lowerFirst(name), {SetComponent{id, defaultComponent(type)}});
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
