// Small ImGui helpers shared by the panels.
#pragma once

#include "core/world.h"

#include <imgui.h>

#include <string>

namespace vx::editor {

inline const ImVec4 kWarningColor{1.0f, 0.72f, 0.30f, 1.0f};
inline const ImVec4 kErrorColor{1.0f, 0.42f, 0.38f, 1.0f};

// Puts `label` in a left column and makes the next widget fill the rest of the row.
void rowLabel(const char* label);

void warningText(const char* text); // wrapped
void helpTooltip(const char* text); // for the previous item

// The project's voxel size in metres. Returns true when it changed; the value stays above zero.
bool voxelSizeInput(const char* id, float& metres);
std::string metresText(float metres); // "6.4 m", "12 cm"

// Opens the modal popup when `open` was set, and starts drawing it. Call ImGui::EndPopup() if it returns true.
bool beginDialog(const char* title, bool& open);
bool escapePressed(); // and it is not needed to cancel typing

ImVec4 toImGui(const glm::vec3& linearColor); // sRGB-encoded for display

// Combo boxes for references. Return true when `id` was changed.
bool entityCombo(const char* id, const World& world, Uuid& value, Uuid exclude);
bool assetCombo(const char* id, const World& world, Uuid& value);

} // namespace vx::editor
