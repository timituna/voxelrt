// What the scripts have to say, and what went wrong in them (design v3 4.6).
#include "editor/panels.h"
#include "editor/widgets.h"

#include <format>
#include <string>

namespace vx::editor {
namespace {

std::string placeIn(const ConsoleLine& line) {
    if (line.file.empty()) return {};
    return line.line > 0 ? std::format("{}:{}", line.file, line.line) : line.file;
}

void drawLine(const PanelContext& c, const ConsoleLine& line) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%.2f", line.time);
    ImGui::TableNextColumn();
    const std::string text = line.count > 1 ? std::format("{}  (x{})", line.text, line.count) : line.text;
    if (line.kind != ConsoleLine::Kind::Info) ImGui::PushStyleColor(ImGuiCol_Text, line.kind == ConsoleLine::Kind::Error ? kErrorColor : kWarningColor);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    if (line.kind != ConsoleLine::Kind::Info) ImGui::PopStyleColor();
    ImGui::TableNextColumn();
    if (const std::string place = placeIn(line); !place.empty()) {
        if (ImGui::TextLink(place.c_str())) c.out.openScript = line.file;
        ImGui::SetItemTooltip("Open the script in your editor");
    }
    ImGui::TableNextColumn();
    if (!line.objectName.empty()) {
        ImGui::BeginDisabled(c.world.find(line.object) == entt::null);
        if (ImGui::TextLink(line.objectName.c_str())) selectEntity(c, line.object);
        ImGui::EndDisabled();
    }
}

} // namespace

void drawConsolePanel(const PanelContext& c) {
    Editor::State& state = c.state;
    const bool isNew = c.frame.consoleLines != state.linesSeen;
    if (isNew && c.frame.console && !c.frame.console->empty() && c.frame.console->back().kind == ConsoleLine::Kind::Error) { // also when the panel is hidden
        const ConsoleLine& last = c.frame.console->back();
        c.notify(std::format("Script error in {}: {}", placeIn(last), last.text));
    }
    state.linesSeen = c.frame.consoleLines;
    state.scrollConsole |= isNew;
    if (!ImGui::Begin(kConsoleWindow)) return ImGui::End();
    if (!c.frame.console || c.frame.console->empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Here appears what scripts write with console.print(), and what goes wrong in them. Each Play starts with an empty console.");
        ImGui::PopTextWrapPos();
        return ImGui::End();
    }
    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV;
    if (ImGui::BeginTable("lines", 4, kFlags)) {
        const float em = ImGui::GetFontSize();
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, em * 3.5f);
        ImGui::TableSetupColumn("Message", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Script", ImGuiTableColumnFlags_WidthFixed, em * 10.0f);
        ImGui::TableSetupColumn("Object", ImGuiTableColumnFlags_WidthFixed, em * 8.0f);
        ImGui::TableHeadersRow();
        const bool wasAtEnd = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0f;
        for (int i = 0; const ConsoleLine& line : *c.frame.console) {
            ImGui::PushID(i++);
            drawLine(c, line);
            ImGui::PopID();
        }
        if (std::exchange(state.scrollConsole, false) && wasAtEnd) ImGui::SetScrollHereY(1.0f); // unless the user reads something further up
        ImGui::EndTable();
    }
    ImGui::End();
}

} // namespace vx::editor
