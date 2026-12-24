// The list of the Materials and Blueprints panels: one line per asset, renamed in place.
#pragma once

#include "editor/panels.h"
#include "editor/widgets.h"

#include <imgui_stdlib.h>

#include <algorithm>
#include <set>
#include <string>

namespace vx::editor {

class AssetList {
public:
    struct Row {
        Uuid id;
        const std::string& name;
        const std::string& details;
        bool current = false;
        const glm::vec3* swatch = nullptr;
    };

    AssetList(const PanelContext& c, const char* id) : c_(c) { ImGui::PushID(id); }
    ~AssetList() { ImGui::PopID(); }

    // Returns true if it was clicked. Afterwards the row is ImGui's last item; close with endRow().
    bool row(const Row& row) {
        ImGui::PushID(toString(row.id).c_str());
        if (row.swatch) {
            const float size = ImGui::GetTextLineHeight();
            ImGui::ColorButton("##swatch", toImGui(*row.swatch), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, {size, size});
            ImGui::SameLine();
        }
        AssetRename& rename = c_.state.assetRename;
        if (rename.id == row.id) {
            drawRename(rename);
            return false;
        }
        const float room = ImGui::GetContentRegionAvail().x;
        const float nameWidth = ImGui::CalcTextSize(row.name.c_str()).x;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const bool clicked = ImGui::Selectable("##row", row.current, ImGuiSelectableFlags_AllowDoubleClick);
        const bool renames = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        ImDrawList* list = ImGui::GetWindowDrawList();
        list->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), row.name.c_str());
        const float width = ImGui::CalcTextSize(row.details.c_str()).x;
        const float x = at.x + std::max(nameWidth + ImGui::GetFontSize(), room - width);
        list->AddText(ImVec2(x, at.y), ImGui::GetColorU32(ImGuiCol_TextDisabled), row.details.c_str());
        if (renames && !c_.isPlaying()) startRename(row.id, row.name);
        return clicked;
    }
    bool beginMenu() { return ImGui::BeginPopupContextItem("context"); } // close with ImGui::EndPopup()
    void endRow() { ImGui::PopID(); }

    void startRename(Uuid id, const std::string& name) { c_.state.assetRename = {id, name, true}; }

private:
    void drawRename(AssetRename& rename) {
        const bool first = std::exchange(rename.focus, false);
        if (first) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-FLT_MIN);
        const bool entered = ImGui::InputText("##rename", &rename.text, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        const bool cancelled = ImGui::IsKeyPressed(ImGuiKey_Escape);
        if (!first && !cancelled && !entered && !ImGui::IsItemDeactivated()) return;
        if (!cancelled && !first && !rename.text.empty()) c_.act("Rename to " + quoted(rename.text), {RenameAsset{rename.id, rename.text}});
        if (!first) rename = {};
    }

    const PanelContext& c_;
};

} // namespace vx::editor
