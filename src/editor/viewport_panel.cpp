// The rendered image with the toolbar above it; tools, overlay and messages on top of it.
#include "editor/panels.h"
#include "editor/widgets.h"


#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <vector>

namespace vx::editor {
namespace {

// Which level is edited, and the way back (design v2.5 3.2). Then the camera's speed.
void drawPath(const PanelContext& c) {
    std::vector<Uuid> path; // from the scene to the open group
    for (Uuid group = c.state.openGroup; !group.isNull(); group = groupAround(c.world, group)) path.insert(path.begin(), group);
    path.insert(path.begin(), Uuid{});
    ImGui::AlignTextToFramePadding();
    for (std::size_t i = 0; i < path.size(); ++i) {
        const std::string name = path[i].isNull() ? "Scene" : nameOf(c.world.registry(), c.world.find(path[i]));
        ImGui::PushID(int(i));
        if (i + 1 == path.size()) ImGui::TextUnformatted(name.c_str());
        else {
            if (ImGui::Button(name.c_str())) openGroup(c, path[i]);
            ImGui::SetItemTooltip("Go back to this level");
            ImGui::SameLine();
            ImGui::TextDisabled(">");
            ImGui::SameLine();
        }
        ImGui::PopID();
    }
    if (path.size() > 1) {
        helpTooltip("This group is open: what you draw belongs to it, and only what is in it can be selected. "
                    "Esc, or a double-click outside, closes it.");
        if (const std::size_t copies = linkedCopies(c.world, c.level().owner); copies > 1) {
            ImGui::SameLine();
            ImGui::TextColored(kWarningColor, "Editing %zu linked copies", copies);
            helpTooltip("They share their contents: a change to one of them is a change to all. "
                        "To change only this one, close it and choose Make independent.");
        }
    }

    const std::string info = std::format("{} x {}, {} samples", c.frame.renderSize.x, c.frame.renderSize.y, c.frame.samples);
    const float speedWidth = ImGui::GetFontSize() * 7.0f;
    const float width = speedWidth + ImGui::GetStyle().ItemSpacing.x + ImGui::GetFontSize() * 14.0f;
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + ImGui::GetFontSize(), ImGui::GetWindowWidth() - width));
    ImGui::SetNextItemWidth(speedWidth);
    float& speed = c.state.camera.speed;
    ImGui::DragFloat("##speed", &speed, std::max(0.1f, speed * 0.01f), 1.0f, 1000.0f, "speed %.0f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip("Camera speed in voxels per second. Drag to change it, double-click to type.\nHold Shift to move four times as fast.");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", info.c_str());
    helpTooltip("The image refines while nothing changes: each frame adds one sample per pixel.\n\n"
                "Hold the right mouse button on the image and drag to look around.\n"
                "W A S D: move, Q / E: down / up, Shift: faster.");
}

void panelBehind(ImVec2 lo, ImVec2 hi) {
    ImGui::GetWindowDrawList()->AddRectFilled(lo, hi, IM_COL32(20, 18, 20, 225), ImGui::GetFontSize() * 0.3f);
}

// Messages over the lower left corner of the image.
void drawMessages(const PanelContext& c, ImVec2 imageMin, ImVec2 imageMax) {
    std::string text;
    const auto add = [&](const std::string& line) { text += (text.empty() ? "" : "\n") + line; };
    const auto activeCameras =
        c.world.registry().view<const Camera, const ActiveCamera, const Transform>(entt::exclude<Disabled>);
    if (activeCameras.begin() == activeCameras.end()) add("No active camera: right-click a camera in the Scene panel and make it the active one.");
    if (!c.frame.renderProblem.empty()) add(c.frame.renderProblem);
    constexpr double kNoticeSeconds = 8.0;
    if (ImGui::GetTime() - c.state.notice.time < kNoticeSeconds) add(c.state.notice.text);
    if (text.empty()) return;

    const float padding = ImGui::GetFontSize() * 0.6f;
    const float wrap = std::max(50.0f, imageMax.x - imageMin.x - padding * 4.0f);
    const ImVec2 size = ImGui::CalcTextSize(text.c_str(), nullptr, false, wrap);
    const ImVec2 lo(imageMin.x + padding, imageMax.y - size.y - padding * 2.5f);
    panelBehind(lo, ImVec2(lo.x + size.x + padding * 2.0f, lo.y + size.y + padding * 1.5f));
    ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(lo.x + padding, lo.y + padding * 0.75f),
                                        IM_COL32(255, 214, 170, 255), text.c_str(), nullptr, wrap);
}

// At the top of the image: who has the keyboard and the mouse.
void drawPlayHint(const PanelContext& c, ImVec2 imageMin, ImVec2 imageMax) {
    if (c.frame.gameHasInput && c.state.inputSince < 0.0) c.state.inputSince = ImGui::GetTime();
    if (!c.frame.gameHasInput) c.state.inputSince = -1.0;
    constexpr double kSeconds = 4.0; // then it is only in the way
    if (c.frame.play != PlayState::Playing || (c.frame.gameHasInput && ImGui::GetTime() - c.state.inputSince > kSeconds)) return;
    const char* const text = c.frame.gameHasInput ? "Esc: back to the editor" : "Click here to play with the keyboard and the mouse";
    const ImVec2 size = ImGui::CalcTextSize(text);
    const float padding = ImGui::GetFontSize() * 0.6f;
    const ImVec2 lo(std::round((imageMin.x + imageMax.x - size.x) * 0.5f - padding), imageMin.y + padding);
    panelBehind(lo, {lo.x + size.x + padding * 2.0f, lo.y + size.y + padding});
    ImGui::GetWindowDrawList()->AddText({lo.x + padding, lo.y + padding * 0.5f}, IM_COL32(235, 235, 235, 255), text);
}

// Over the upper left corner: what is selected, and what can be done with that. Returns whether the mouse is on it.
bool drawSelectionBar(const PanelContext& c, ImVec2 imageMin) {
    ToolState& tools = c.state.tools;
    const Selection& selection = c.state.selection;
    const bool connected = tools.active == Tool::Connected;
    if (selection.empty() && !connected) return false;
    const float padding = ImGui::GetFontSize() * 0.6f;
    ImDrawList& list = *ImGui::GetWindowDrawList();
    list.ChannelsSplit(2); // the size is known afterwards
    list.ChannelsSetCurrent(1);
    ImGui::SetCursorScreenPos({imageMin.x + padding * 2.0f, imageMin.y + padding * 1.75f});
    ImGui::BeginGroup();
    if (connected) ImGui::Checkbox("Only the same material", &tools.sameMaterial);
    if (tools.choosesGroup) {
        ImGui::AlignTextToFramePadding();
        ImGui::Text("Click the group that gets %s.", describeSelection(c).c_str());
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) tools.choosesGroup = false;
    } else if (!selection.empty()) {
        const auto button = [](const char* name, const char* help) {
            ImGui::SameLine();
            const bool pressed = ImGui::Button(name);
            ImGui::SetItemTooltip("%s", help);
            return pressed;
        };
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(describeSelection(c).c_str());
        if (button("Group", "Ctrl+G: makes one object of the selection, which can be moved, copied and hidden")) groupSelected(c);
        if (button("Add to group...", "Then click the group in the image or in the Scene panel")) {
            tools.choosesGroup = true;
            tools.active = Tool::Select;
        }
        if (!c.state.openGroup.isNull() && button("Take out", "Ctrl+Shift+G: moves the selection out of the open group, to the level above")) takeOutSelected(c);
        const Uuid group = selectedGroup(c);
        if (!group.isNull() && button("Open", "A double-click in the image does the same: then you can change what is inside")) openGroup(c, group);
        if (hasSelectedGroup(c) && button("Ungroup", "Ctrl+Shift+G: moves the contents one level up")) ungroupSelected(c);
        if (!selection.cells.empty() && button("Paint##selected", "Gives the selected voxels the active material")) paintSelected(c);
        if (button("Delete##selected", "Del")) deleteSelected(c);
    }
    ImGui::EndGroup();
    ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
    lo = {lo.x - padding, lo.y - padding * 0.75f};
    hi = {hi.x + padding, hi.y + padding * 0.75f};
    list.ChannelsSetCurrent(0);
    panelBehind(lo, hi);
    list.ChannelsMerge();
    return ImGui::IsMouseHoveringRect(lo, hi, false);
}

} // namespace

void drawViewportPanel(const PanelContext& c) {
    if (!ImGui::Begin(kViewportWindow, nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) return ImGui::End();
    ImGui::BeginDisabled(c.isPlaying());
    drawToolButtons(c);
    ImGui::EndDisabled();
    drawPath(c);

    const ImVec2 area = ImGui::GetContentRegionAvail();
    const ImVec2 density = ImGui::GetIO().DisplayFramebufferScale;
    c.state.viewportPixels = {static_cast<uint32_t>(std::max(0.0f, area.x * density.x)),
                              static_cast<uint32_t>(std::max(0.0f, area.y * density.y))};

    if (c.frame.sceneTexture != ImTextureID_Invalid && c.frame.renderSize.x > 0 && area.x > 1.0f && area.y > 1.0f) {
        // Largest rectangle with the image's aspect ratio, centred in the panel.
        const ImVec2 render(static_cast<float>(c.frame.renderSize.x), static_cast<float>(c.frame.renderSize.y));
        const float zoom = std::min(area.x / render.x, area.y / render.y);
        const ImVec2 size(render.x * zoom, render.y * zoom);
        const ImVec2 cursor = ImGui::GetCursorPos();
        ImGui::SetCursorPos(ImVec2(cursor.x + (area.x - size.x) * 0.5f, cursor.y + (area.y - size.y) * 0.5f));
        ImGui::Image(ImTextureRef(c.frame.sceneTexture), size);
        const bool hovered = ImGui::IsItemHovered();
        ViewportImage image = ViewportImage::of(c.world, ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), c.frame.renderSize);
        if (c.frame.capture.isRunning) {
            // Only the picture.
        } else if (c.isPlaying()) {
            drawInPlay(c, image);
            drawMessages(c, image.min, image.max);
            image.hovered = hovered && !c.state.camera.looking && !c.frame.gameHasInput;
            if (c.frame.play == PlayState::Paused) selectInPlay(c, image);
            else if (image.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) c.out.giveInputToGame = true;
            drawPlayHint(c, image.min, image.max);
            drawPlayFrame();
        } else {
            acceptBlueprint(c, image);
            drawOverlay(c, image); // under the gizmo and the messages
            drawMessages(c, image.min, image.max);
            const bool isOnBar = drawSelectionBar(c, image.min);
            image.hovered = hovered && !isOnBar && !c.state.camera.looking;
            updateGizmo(c, image);
            updateTools(c, image);
        }

        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::SetWindowFocus();
        updateFlyCamera(c, hovered, ImGui::IsWindowFocused());
    }
    ImGui::End();
}

} // namespace vx::editor
