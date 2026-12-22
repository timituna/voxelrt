#include "editor/widgets.h"

#include "core/systems.h"

#include <cmath>
#include <format>
#include <string>
#include <utility>

namespace vx::editor {

void rowLabel(const char* label) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(ImGui::GetFontSize() * 7.0f);
    ImGui::SetNextItemWidth(-FLT_MIN);
}

void warningText(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, kWarningColor);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

void helpTooltip(const char* text) {
    if (ImGui::BeginItemTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

bool voxelSizeInput(const char* id, float& metres) {
    float wanted = metres;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
    if (!ImGui::InputFloat(id, &wanted, 0.0f, 0.0f, "%g m") || !std::isfinite(wanted) || wanted <= 0.0f) return false;
    const bool changed = wanted != metres;
    metres = wanted;
    return changed;
}

std::string metresText(float metres) {
    if (std::abs(metres) < 0.995f) return std::format("{:.3g} cm", metres * 100.0f);
    return std::format("{:.3g} m", metres);
}

bool beginDialog(const char* title, bool& open) {
    if (std::exchange(open, false)) ImGui::OpenPopup(title);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    return ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
}

bool escapePressed() {
    return ImGui::IsKeyPressed(ImGuiKey_Escape) && !ImGui::IsAnyItemActive();
}

ImVec4 toImGui(const glm::vec3& c) {
    const auto encode = [](float v) { return std::pow(glm::clamp(v, 0.0f, 1.0f), 1.0f / 2.2f); };
    return {encode(c.r), encode(c.g), encode(c.b), 1.0f};
}

bool entityCombo(const char* id, const World& world, Uuid& value, Uuid exclude) {
    const Entity current = world.find(value);
    const std::string preview = current == entt::null ? "(none)" : nameOf(world.registry(), current);
    bool changed = false;
    if (!ImGui::BeginCombo(id, preview.c_str())) return false;
    if (ImGui::Selectable("(none)", value.isNull())) {
        value = {};
        changed = true;
    }
    for (const Entity entity : sceneOrder(world.registry())) {
        const Uuid candidate = idOf(world.registry(), entity);
        if (candidate == exclude) continue;
        ImGui::PushID(static_cast<int>(entt::to_integral(entity)));
        if (ImGui::Selectable(nameOf(world.registry(), entity).c_str(), candidate == value)) {
            value = candidate;
            changed = true;
        }
        ImGui::PopID();
    }
    ImGui::EndCombo();
    return changed;
}

bool assetCombo(const char* id, const World& world, Uuid& value) {
    const AssetInfo* current = world.assets().models.info(value);
    bool changed = false;
    if (!ImGui::BeginCombo(id, current ? current->name.c_str() : "(none)")) return false;
    if (ImGui::Selectable("(none)", value.isNull())) {
        value = {};
        changed = true;
    }
    world.assets().models.forEach([&](AssetHandle<VoxelModel> handle, const AssetInfo& info, const VoxelModel&) {
        ImGui::PushID(static_cast<int>(handle.index));
        if (ImGui::Selectable(info.name.c_str(), info.id == value)) {
            value = info.id;
            changed = true;
        }
        ImGui::PopID();
    });
    ImGui::EndCombo();
    return changed;
}

} // namespace vx::editor
