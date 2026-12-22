// The selected entity's components, drawn generically from their visit() field lists (design 5.5).
// A new component type needs no change here.
#include "core/reflect.h"
#include "core/systems.h"
#include "editor/panels.h"
#include "editor/widgets.h"

#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <string>

namespace vx::editor {
namespace {

glm::vec3 toDegrees(const glm::quat& q) {
    return glm::degrees(glm::eulerAngles(q));
}

// One widget per field. `changed` tells whether the visited copy differs from the world.
class InspectorVisitor {
public:
    InspectorVisitor(const World& world, Uuid entity, EulerCache& euler) : world_(world), entity_(entity), euler_(euler) {}

    bool changed = false;

    void operator()(const char* name, std::string& value) {
        rowLabel(name);
        changed |= ImGui::InputText(id(name), &value);
    }
    void operator()(const char* name, glm::vec3& value) {
        rowLabel(name);
        const float largest = std::max({std::abs(value.x), std::abs(value.y), std::abs(value.z)});
        changed |= ImGui::DragFloat3(id(name), &value.x, std::max(0.05f, largest * 0.002f), 0.0f, 0.0f, "%.2f");
    }
    void operator()(const char* name, glm::vec3& value, Color) {
        rowLabel(name);
        changed |= ImGui::ColorEdit3(id(name), &value.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
        value = glm::max(value, glm::vec3(0.0f));
    }
    void operator()(const char* name, glm::quat& value) {
        rowLabel(name);
        const bool cached = euler_.entity == entity_ && std::abs(glm::dot(euler_.rotation, value)) > 0.999999f;
        if (!cached) euler_ = {entity_, value, toDegrees(value)};
        if (ImGui::DragFloat3(id(name), &euler_.degrees.x, 0.25f, 0.0f, 0.0f, "%.1f°")) {
            value = glm::normalize(glm::quat(glm::radians(euler_.degrees)));
            euler_.rotation = value;
            changed = true;
        }
        helpTooltip("Rotation around X, Y and Z in degrees");
    }
    void operator()(const char* name, float& value, Range range) {
        rowLabel(name);
        changed |= ImGui::DragFloat(id(name), &value, std::max(0.005f, std::abs(value) * 0.005f), range.min, range.max,
                                    "%.3f", ImGuiSliderFlags_AlwaysClamp);
    }
    void operator()(const char* name, float& value, Angle range) {
        rowLabel(name);
        float degrees = glm::degrees(value);
        if (ImGui::DragFloat(id(name), &degrees, 0.2f, glm::degrees(range.min), glm::degrees(range.max), "%.1f°",
                             ImGuiSliderFlags_AlwaysClamp)) {
            value = std::clamp(glm::radians(degrees), range.min, range.max);
            changed = true;
        }
    }
    void operator()(const char* name, uint32_t& value) {
        rowLabel(name);
        changed |= ImGui::DragScalar(id(name), ImGuiDataType_U32, &value, 0.1f);
    }
    void operator()(const char* name, uint32_t& value, Range range) {
        rowLabel(name);
        const auto lo = static_cast<uint32_t>(range.min), hi = static_cast<uint32_t>(range.max);
        changed |= ImGui::DragScalar(id(name), ImGuiDataType_U32, &value, 2.0f, &lo, &hi, "%u", ImGuiSliderFlags_AlwaysClamp);
    }
    void operator()(const char* name, Uuid& value, EntityRef) {
        rowLabel(name);
        changed |= entityCombo(id(name), world_, value, entity_);
    }
    void operator()(const char* name, Uuid& value, AssetRef) {
        rowLabel(name);
        changed |= assetCombo(id(name), world_, value);
    }

private:
    const char* id(const char* name) {
        id_ = std::format("##{}", name);
        return id_.c_str();
    }

    const World& world_;
    Uuid entity_;
    EulerCache& euler_;
    std::string id_;
};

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
    const std::string title(componentName(type));
    const bool removable = type != componentIndex<Name>() && type != componentIndex<ActiveCamera>();
    ImGui::PushID(static_cast<int>(type));
    bool keep = true;
    const bool open = ImGui::CollapsingHeader(title.c_str(), removable ? &keep : nullptr, ImGuiTreeNodeFlags_DefaultOpen);
    if (open) {
        InspectorVisitor visitor(c.world, id, c.state.euler);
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
        const std::string name(componentName(type));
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
