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

// Voxel models do not rotate and stand on whole voxels, so their Transform is three whole numbers
// (design v2 4.1, 6.5).
void modelPosition(const World& world, Uuid id, Transform& transform, FieldEditor& fields) {
    rowLabel("Position");
    if (!ImGui::DragFloat3("##position", &transform.position.x, 0.1f, 0.0f, 0.0f, "%.0f")) return;
    const glm::mat4 parent = parentMatrix(world.registry(), world.find(id));
    transform = movedTo(world, id, glm::vec3(parent * glm::vec4(transform.position, 1.0f)));
    fields.changed = true;
}

// The sun only has a direction (its position would change nothing).
void sunDirection(const PanelContext& c, Entity entity, Uuid id, Transform& transform, FieldEditor& fields) {
    const WorldTransform* pose = c.world.registry().try_get<WorldTransform>(entity);
    if (!pose) return;
    const glm::vec3 towards = glm::normalize(glm::vec3(pose->worldFromLocal[2]));
    SunCache& sun = c.state.sun;
    if (sun.entity != id || glm::dot(towardsSun(sun.angles), towards) < 0.999999f) sun = {id, sunAngles(towards)};
    rowLabel("Direction");
    bool edited = ImGui::DragFloat("##direction", &sun.angles.direction, 0.5f, 0.0f, 360.0f, "%.1f°", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_WrapAround);
    helpTooltip("Where the sun stands, seen from above: 0° is towards -z, 90° towards +x.");
    rowLabel("Height");
    edited |= ImGui::SliderFloat("##height", &sun.angles.height, -90.0f, 90.0f, "%.1f°", ImGuiSliderFlags_AlwaysClamp);
    helpTooltip("Above the horizon: 0° is sunset, 90° is straight overhead.");
    ImGui::TextDisabled("Or turn the rings in the image.");
    if (!edited) return;
    transform = sunTurnedTo(c.world, id, sun.angles);
    fields.changed = true;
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
        Transform* transform = std::get_if<Transform>(&*component);
        if (transform && c.world.registry().all_of<SunLight>(entity)) sunDirection(c, entity, id, *transform, visitor);
        else if (transform && c.world.registry().all_of<VoxelModelRef>(entity)) modelPosition(c.world, id, *transform, visitor);
        else std::visit([&](auto& value) { visit(value, visitor); }, *component);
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
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("Select an entity: click it in the image or in the Scene panel.");
            ImGui::PopTextWrapPos();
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
