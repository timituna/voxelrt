// Small ImGui helpers shared by the panels.
#pragma once

#include "core/world.h"

#include <imgui.h>

namespace vx::editor {

inline const ImVec4 kWarningColor{1.0f, 0.72f, 0.30f, 1.0f};
inline const ImVec4 kErrorColor{1.0f, 0.42f, 0.38f, 1.0f};

// Puts `label` in a left column and makes the next widget fill the rest of the row.
void rowLabel(const char* label);

void warningText(const char* text); // wrapped
void helpTooltip(const char* text); // for the previous item

ImVec4 toImGui(const glm::vec3& linearColor); // sRGB-encoded for display

// Combo boxes for references. Return true when `id` was changed.
bool entityCombo(const char* id, const World& world, Uuid& value, Uuid exclude);
bool assetCombo(const char* id, const World& world, Uuid& value);

} // namespace vx::editor
