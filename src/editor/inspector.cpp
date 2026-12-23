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
        if (info && info->missing) warningText("The file with these voxels is missing or damaged, so they are not shown.");
    }
    const bool needsPose = (type == componentIndex<VoxelModelRef>() && idOf(registry, entity) != kLooseVoxels) || type == componentIndex<Camera>() ||
                           type == componentIndex<SunLight>() || type == componentIndex<PointLight>();
    if (needsPose && !registry.all_of<Transform>(entity)) warningText("Has no effect without a Transform.");
}

void groupButtons(const PanelContext& c, Uuid id) {
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    const bool isOpen = c.state.openGroup == id;
    if (ImGui::Button(isOpen ? "Done" : "Open", {half, 0})) {
        if (isOpen) leaveGroup(c, false);
        else openGroup(c, id);
    }
    ImGui::SetItemTooltip("%s", isOpen ? "Leaves the group" : "Then new voxels belong to it, and what is inside can be selected and changed.\nThe same as a double-click in the image.");
    ImGui::SameLine();
    if (ImGui::Button("Ungroup", {half, 0})) {
        selectEntity(c, id);
        ungroupSelection(c);
    }
    ImGui::SetItemTooltip("Ctrl+Shift+G: its voxels become loose, or part of the group around it");
}

// The voxels of a group: they are changed in the image, not here.
void groupVoxels(const PanelContext& c, Uuid id) {
    drawVoxelInfo(c, id);
    if (id == kLooseVoxels) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("All voxels that belong to no group. Select some of them in the image and press Ctrl+G to make a group.");
        ImGui::PopTextWrapPos();
        return;
    }
    groupButtons(c, id);
    const std::size_t copies = linkedCopies(c.world, id);
    if (copies == 0) return;
    warningText(std::format("{} linked {} these voxels: an edit changes all of them.", copies, copies == 1 ? "copy shares" : "copies share").c_str());
    if (ImGui::Button("Make independent", {-FLT_MIN, 0})) c.act("Make independent", makeIndependent(c.world, id));
    ImGui::SetItemTooltip("Gives this one voxels of its own");
}

// A group that has no voxels itself, only others below it.
void outerGroup(const PanelContext& c, Entity entity, Uuid id) {
    const entt::registry& registry = c.world.registry();
    if (!registry.all_of<Transform>(entity) || registry.any_of<VoxelModelRef, Camera, SunLight, PointLight>(entity)) return;
    if (!ImGui::CollapsingHeader("Group", ImGuiTreeNodeFlags_DefaultOpen)) return;
    int inside = 0;
    for (const auto [child, h] : registry.view<const Hierarchy>().each()) inside += h.parent == id;
    if (inside == 0) ImGui::TextDisabled("Empty. Open it and draw something.");
    else ImGui::Text("%d %s inside", inside, inside == 1 ? "entity" : "entities");
    groupButtons(c, id);
    ImGui::Spacing();
}

// Voxels do not rotate and stand on the grid of the world, so the Transform of a group is three whole
// numbers (ADR-0032).
void groupPosition(const World& world, Uuid id, Transform& transform, FieldEditor& fields) {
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
    const bool isVoxels = type == componentIndex<VoxelModelRef>(), isHidden = type == componentIndex<Disabled>();
    const std::string title = isVoxels ? "Voxels" : isHidden ? "Hidden" : displayName(componentName(type));
    const bool removable = type != componentIndex<Name>() && type != componentIndex<ActiveCamera>() && !isVoxels;
    ImGui::PushID(static_cast<int>(type));
    bool keep = true;
    const bool open = ImGui::CollapsingHeader(title.c_str(), removable ? &keep : nullptr, ImGuiTreeNodeFlags_DefaultOpen);
    if (open) {
        FieldEditor visitor(c.world, id, c.state.euler);
        Transform* transform = std::get_if<Transform>(&*component);
        if (transform && c.world.registry().all_of<SunLight>(entity)) sunDirection(c, entity, id, *transform, visitor);
        else if (transform && c.world.registry().all_of<VoxelModelRef>(entity)) groupPosition(c.world, id, *transform, visitor);
        else if (isVoxels) groupVoxels(c, id);
        else std::visit([&](auto& value) { visit(value, visitor); }, *component);
        if (visitor.changed) c.change("Change " + lowerFirst(title), {SetComponent{id, *component}});
        drawNotes(c, entity, type);
        if (type == componentIndex<ActiveCamera>()) ImGui::TextDisabled("The scene is seen through this camera.");
        if (isHidden) ImGui::TextDisabled("Not shown, and neither is anything below it.");
        ImGui::Spacing();
    }
    if (!keep) c.act("Remove " + lowerFirst(title), {RemoveComponent{id, type}});
    ImGui::PopID();
}

void drawAddComponentMenu(const PanelContext& c, Entity entity, Uuid id) {
    if (ImGui::Button("Add component", ImVec2(-FLT_MIN, 0.0f))) ImGui::OpenPopup("add component");
    if (!ImGui::BeginPopup("add component")) return;
    for (std::size_t type = 0; type < kComponentTypeCount; ++type) {
        if (hasComponent(c.world.registry(), entity, type) || type == componentIndex<VoxelModelRef>()) continue; // voxels are drawn
        const std::string name = displayName(componentName(type));
        if (ImGui::MenuItem(name.c_str())) c.act("Add " + lowerFirst(name), {SetComponent{id, defaultComponent(type)}});
    }
    ImGui::EndPopup();
}

} // namespace

void drawInspectorPanel(const PanelContext& c) {
    if (ImGui::Begin(kInspectorWindow)) {
        const bool voxels = hasSelectedVoxels(c.state);
        if (voxels) drawVoxelSelection(c);
        const Uuid id = c.state.selection;
        const Entity entity = c.world.find(id);
        if (entity == entt::null) {
            ImGui::PushTextWrapPos(0.0f);
            if (!voxels) ImGui::TextDisabled("Nothing is selected. Click something in the image or in the Scene panel.");
            ImGui::PopTextWrapPos();
        } else {
            ImGui::PushID(static_cast<int>(entt::to_integral(entity)));
            for (std::size_t type = 0; type < kComponentTypeCount; ++type) drawComponent(c, entity, id, type);
            outerGroup(c, entity, id);
            if (id != kLooseVoxels) drawAddComponentMenu(c, entity, id);
            ImGui::TextDisabled("%s", toString(id).c_str());
            ImGui::PopID();
        }
    }
    ImGui::End();
}

} // namespace vx::editor
