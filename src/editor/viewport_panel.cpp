// The rendered image with the toolbar above it; tools, overlay and messages on top of it.
#include "editor/panels.h"
#include "editor/widgets.h"

#include <imgui_internal.h> // GetHoveredID

#include <algorithm>
#include <format>
#include <string>

namespace vx::editor {
namespace {

void drawToolbar(const PanelContext& c) {
    drawToolButtons(c);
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

// Messages over the lower left corner of the image; one of them may come with a button.
void drawMessages(const PanelContext& c, ImVec2 imageMin, ImVec2 imageMax) {
    std::string text;
    const auto add = [&](const std::string& line) { text += (text.empty() ? "" : "\n") + line; };
    const auto activeCameras =
        c.world.registry().view<const Camera, const ActiveCamera, const Transform>(entt::exclude<Disabled>);
    if (activeCameras.begin() == activeCameras.end()) add("No active camera: select an entity with Camera and Transform and add ActiveCamera.");
    if (!c.frame.renderProblem.empty()) add(c.frame.renderProblem);
    Notice& notice = c.state.notice;
    constexpr double kNoticeSeconds = 8.0;
    const bool noticed = ImGui::GetTime() - notice.time < kNoticeSeconds;
    if (noticed) add(notice.text);
    if (text.empty()) return;

    const bool hasButton = noticed && notice.fix != Notice::Fix::None;
    const char* button = notice.fix == Notice::Fix::ResizeModel ? "Resize model..." : "Remove unused slots";
    const float padding = ImGui::GetFontSize() * 0.6f;
    const float wrap = std::max(50.0f, imageMax.x - imageMin.x - padding * 4.0f);
    ImVec2 size = ImGui::CalcTextSize(text.c_str(), nullptr, false, wrap);
    const float textHeight = size.y;
    if (hasButton) {
        size.x = std::max(size.x, ImGui::CalcTextSize(button).x + ImGui::GetStyle().FramePadding.x * 2.0f);
        size.y += ImGui::GetFrameHeight() + padding;
    }
    const ImVec2 lo(imageMin.x + padding, imageMax.y - size.y - padding * 2.5f);
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->AddRectFilled(lo, ImVec2(lo.x + size.x + padding * 2.0f, lo.y + size.y + padding * 1.5f), IM_COL32(20, 16, 16, 225), padding * 0.5f);
    list->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(lo.x + padding, lo.y + padding * 0.75f), IM_COL32(255, 214, 170, 255), text.c_str(),
                  nullptr, wrap);
    if (!hasButton) return;
    ImGui::SetCursorScreenPos({lo.x + padding, lo.y + padding * 1.5f + textHeight});
    if (!ImGui::Button(button)) return;
    if (notice.fix == Notice::Fix::ResizeModel) openResizeDialog(c, notice.model, notice.side);
    else c.act("Remove unused slots", removeUnusedSlots(c.world, notice.model));
    notice = {};
}

} // namespace

void drawViewportPanel(const PanelContext& c) {
    if (!ImGui::Begin(kViewportWindow, nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) return ImGui::End();
    drawToolbar(c);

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
        drawOverlay(c, image); // under the gizmo and the messages
        drawMessages(c, image.min, image.max);
        image.hovered = hovered && ImGui::GetHoveredID() == 0 && !c.state.camera.looking;
        updateGizmo(c, image);
        updateTools(c, image);

        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::SetWindowFocus();
        updateFlyCamera(c, hovered, ImGui::IsWindowFocused());
    }
    ImGui::End();
}

} // namespace vx::editor
