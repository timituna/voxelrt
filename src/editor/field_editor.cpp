#include "editor/field_editor.h"

#include <imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>

namespace vx::editor {

std::string displayName(std::string_view field) {
    std::string text;
    for (std::size_t i = 0; i < field.size(); ++i) {
        const auto c = static_cast<unsigned char>(field[i]);
        if (i == 0) text += static_cast<char>(std::toupper(c));
        else if (std::isupper(c)) {
            text += ' ';
            const bool acronym = i + 1 == field.size() || std::isupper(static_cast<unsigned char>(field[i + 1]));
            text += static_cast<char>(acronym ? c : std::tolower(c)); // "fovY" -> "Fov Y"
        } else text += field[i];
    }
    return text;
}

const char* FieldEditor::begin(const char* name) {
    name_ = name;
    reason_ = nullptr;
    if (unavailable) {
        if (const auto it = unavailable->find(name); it != unavailable->end()) reason_ = &it->second;
    }
    rowLabel(displayName(name).c_str());
    ImGui::BeginDisabled(reason_ != nullptr);
    id_ = std::format("##{}", name);
    return id_.c_str();
}

void FieldEditor::end(bool edited) {
    ImGui::EndDisabled();
    changed |= edited;
    if (reason_ && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", reason_->c_str());
    else if (help) {
        if (const auto it = help->find(name_); it != help->end()) helpTooltip(it->second.c_str());
    }
}

void FieldEditor::operator()(const char* name, bool& value) {
    const char* id = begin(name);
    end(ImGui::Checkbox(id, &value));
}

void FieldEditor::operator()(const char* name, std::string& value) {
    const char* id = begin(name);
    end(ImGui::InputText(id, &value));
}

void FieldEditor::operator()(const char* name, glm::vec3& value) {
    const char* id = begin(name);
    const float largest = std::max({std::abs(value.x), std::abs(value.y), std::abs(value.z)});
    end(ImGui::DragFloat3(id, &value.x, std::max(0.05f, largest * 0.002f), 0.0f, 0.0f, largest < 100.0f ? "%.2f" : "%.1f")); // has to fit into a narrow panel
}

void FieldEditor::operator()(const char* name, glm::vec3& value, Color) {
    const char* id = begin(name);
    // Shown the way a screen shows it, like the colours in the lists; stored linear.
    glm::vec3 shown = glm::pow(glm::max(value, 0.0f), glm::vec3(1.0f / 2.2f));
    const bool edited = ImGui::ColorEdit3(id, &shown.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
    if (edited) value = glm::pow(glm::max(shown, 0.0f), glm::vec3(2.2f));
    end(edited);
    value = glm::max(value, glm::vec3(0.0f));
}

void FieldEditor::operator()(const char* name, glm::quat& value) {
    const char* id = begin(name);
    EulerCache local;
    EulerCache& euler = euler_ ? *euler_ : local;
    const bool cached = euler.entity == entity_ && std::abs(glm::dot(euler.rotation, value)) > 0.999999f;
    if (!cached) euler = {entity_, value, glm::degrees(glm::eulerAngles(value))};
    const bool edited = ImGui::DragFloat3(id, &euler.degrees.x, 0.25f, 0.0f, 0.0f, "%.1f°");
    if (edited) {
        value = glm::normalize(glm::quat(glm::radians(euler.degrees)));
        euler.rotation = value;
    }
    end(edited);
    helpTooltip("Rotation around X, Y and Z in degrees");
}

void FieldEditor::operator()(const char* name, float& value, Range range) {
    const char* id = begin(name);
    end(ImGui::DragFloat(id, &value, std::max(0.005f, std::abs(value) * 0.005f), range.min, range.max, "%.3f",
                         ImGuiSliderFlags_AlwaysClamp));
}

void FieldEditor::operator()(const char* name, float& value, Angle range) {
    const char* id = begin(name);
    float degrees = glm::degrees(value);
    const bool edited = ImGui::DragFloat(id, &degrees, 0.2f, glm::degrees(range.min), glm::degrees(range.max), "%.1f°",
                                         ImGuiSliderFlags_AlwaysClamp);
    if (edited) value = std::clamp(glm::radians(degrees), range.min, range.max);
    end(edited);
}

void FieldEditor::operator()(const char* name, uint32_t& value) {
    const char* id = begin(name);
    end(ImGui::DragScalar(id, ImGuiDataType_U32, &value, 0.1f));
}

void FieldEditor::operator()(const char* name, uint32_t& value, Range range) {
    const char* id = begin(name);
    const auto lo = static_cast<uint32_t>(range.min), hi = static_cast<uint32_t>(range.max);
    end(ImGui::DragScalar(id, ImGuiDataType_U32, &value, 2.0f, &lo, &hi, "%u", ImGuiSliderFlags_AlwaysClamp));
}

void FieldEditor::operator()(const char* name, Uuid& value, EntityRef) {
    const char* id = begin(name);
    end(world_ && entityCombo(id, *world_, value, entity_));
}

void FieldEditor::operator()(const char* name, Uuid& value, AssetRef) {
    const char* id = begin(name);
    end(world_ && assetCombo(id, *world_, value));
}

void FieldEditor::choice(const char* name, int& index, Choices choices) {
    const char* id = begin(name);
    const auto current = static_cast<std::size_t>(index);
    const char* preview = !choicePreview.empty() ? choicePreview.c_str() : choices.names[current];
    bool edited = false;
    if (ImGui::BeginCombo(id, preview)) {
        for (std::size_t i = 0; i < choices.names.size(); ++i) {
            if (!ImGui::Selectable(choices.names[i], i == current && choicePreview.empty())) continue;
            choicePicked = true;
            edited = i != current;
            index = static_cast<int>(i);
        }
        ImGui::EndCombo();
    }
    end(edited);
}

} // namespace vx::editor
