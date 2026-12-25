// Play, Pause, Step and Stop, and what shows that the scene runs (design v3 3.2 and 3.4).
#include "editor/panels.h"
#include "editor/widgets.h"

#include <algorithm>

namespace vx::editor {
namespace {

ImU32 faded(float alpha) {
    return ImGui::GetColorU32(ImVec4(kPlayColor.x, kPlayColor.y, kPlayColor.z, alpha));
}

void playOrStop(const PanelContext& c) {
    c.request(c.isPlaying() ? Request::Stop : Request::Play);
}
void pauseOrResume(const PanelContext& c) {
    if (c.isPlaying()) c.request(c.frame.play == PlayState::Paused ? Request::Play : Request::Pause);
}

} // namespace

void playShortcuts(const PanelContext& c) {
    if (ImGui::Shortcut(ImGuiKey_F5, ImGuiInputFlags_RouteGlobal)) playOrStop(c);
    if (ImGui::Shortcut(ImGuiKey_F6, ImGuiInputFlags_RouteGlobal)) pauseOrResume(c);
    if (ImGui::Shortcut(ImGuiKey_F7, ImGuiInputFlags_RouteGlobal | ImGuiInputFlags_Repeat) && c.frame.play == PlayState::Paused) c.request(Request::Step);
}

void drawPlayControls(const PanelContext& c) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float width = ImGui::CalcTextSize("Resume").x + style.FramePadding.x * 2.0f; // the longest: nothing jumps around
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth() * 0.5f - width * 1.5f - style.ItemSpacing.x));
    const auto button = [&](const char* name, bool isEnabled, const char* help) {
        ImGui::BeginDisabled(!isEnabled);
        const bool pressed = ImGui::Button(name, {width, 0.0f});
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", help);
        return pressed;
    };
    const bool isPaused = c.frame.play == PlayState::Paused;
    if (c.isPlaying()) ImGui::PushStyleColor(ImGuiCol_Button, faded(0.45f));
    if (!c.isPlaying()) {
        if (button("Play###play", true, "F5: runs the scripts in a copy of the scene. Stop brings the scene back exactly as it is now.")) playOrStop(c);
    } else if (button(isPaused ? "Resume###play" : "Pause###play", true, "F6: while time stands still you can fly around and look at everything")) {
        pauseOrResume(c);
    }
    if (button("Step", isPaused, "F7: goes on by one frame, 1/60 of a second")) c.request(Request::Step);
    if (button("Stop", c.isPlaying(), "F5: ends the game and goes back to editing. What has changed since Play is lost.")) c.request(Request::Stop);
    if (c.isPlaying()) {
        ImGui::PopStyleColor();
        ImGui::TextColored(kPlayColor, "%s %.1f s", isPaused ? "Paused at" : "Playing,", c.frame.playTime);
    }
}

void drawPlayNotice(const PanelContext& c) {
    if (!c.isPlaying()) return;
    const float height = ImGui::GetFrameHeight();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    ImGui::GetWindowDrawList()->AddRectFilled(at, {at.x + width, at.y + height}, faded(0.30f), ImGui::GetStyle().FrameRounding);
    ImGui::SetCursorScreenPos({at.x + ImGui::GetStyle().FramePadding.x, at.y});
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Changes are lost on Stop");
    ImGui::SetItemTooltip("You are changing the running copy of the scene. To keep a value, note it, press Stop and enter it again.");
    ImGui::SetCursorScreenPos({at.x, at.y + height + ImGui::GetStyle().ItemSpacing.y});
    drawPlayFrame();
}

void drawPlayFrame() {
    const ImVec2 lo = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->PushClipRect(lo, {lo.x + size.x, lo.y + size.y}); // also over the scroll bar
    list->AddRect({lo.x + 1.0f, lo.y + 1.0f}, {lo.x + size.x - 1.0f, lo.y + size.y - 1.0f}, ImGui::GetColorU32(kPlayColor), 0.0f, 2.0f);
    list->PopClipRect();
}

} // namespace vx::editor
