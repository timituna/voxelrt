#include "editor/panels.h"
#include "editor/widgets.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <string>

namespace vx::editor {
namespace {

void resolutionCombo(const PanelContext& c) {
    struct Choice {
        const char* label;
        RenderResolution value;
    };
    static const Choice kChoices[] = {
        {"720p", {false, {1280, 720}}}, {"1080p", {false, {1920, 1080}}}, {"Match viewport", {true, {}}}};
    const RenderResolution& current = c.frame.resolution;
    const auto matches = [&](const Choice& choice) {
        return choice.value.matchViewport == current.matchViewport && (current.matchViewport || choice.value.size == current.size);
    };
    const auto active = std::find_if(std::begin(kChoices), std::end(kChoices), matches);
    const std::string preview =
        active != std::end(kChoices) ? active->label : std::format("{} x {}", current.size.x, current.size.y);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 11.0f);
    if (ImGui::BeginCombo("##resolution", preview.c_str())) {
        for (const Choice& choice : kChoices)
            if (ImGui::Selectable(choice.label, matches(choice))) c.out.resolution = choice.value;
        ImGui::EndCombo();
    }
    helpTooltip("Render resolution. Independent of the window size: the image is scaled to fit.");
}

void drawToolbar(const PanelContext& c) {
    resolutionCombo(c);
    ImGui::SameLine();
    bool vsync = c.frame.vsync;
    if (ImGui::Checkbox("VSync", &vsync)) c.out.vsync = vsync;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0f);
    float& speed = c.state.camera.speed;
    ImGui::DragFloat("##speed", &speed, std::max(0.1f, speed * 0.01f), 1.0f, 1000.0f, "speed %.0f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip("Camera speed in units per second. Drag to change it, double-click to type.\nHold Shift to move four times as fast.");
    ImGui::SameLine();
    ImGui::TextDisabled("%u x %u, %u samples", c.frame.renderSize.x, c.frame.renderSize.y, c.frame.samples);
    helpTooltip("The image refines while nothing changes: each frame adds one sample per pixel.\n\n"
                "Hold the right mouse button on the image and drag to look around.\n"
                "W A S D: move, Q / E: down / up, Shift: faster.");
}

// Messages over the lower left corner of the image.
void drawMessages(const PanelContext& c, ImVec2 imageMin, ImVec2 imageMax) {
    std::string text;
    const auto add = [&](const std::string& line) { text += (text.empty() ? "" : "\n") + line; };
    const auto activeCameras =
        c.world.registry().view<const Camera, const ActiveCamera, const Transform>(entt::exclude<Disabled>);
    if (activeCameras.begin() == activeCameras.end()) add("No active camera: select an entity with Camera and Transform and add ActiveCamera.");
    if (!c.frame.renderProblem.empty()) add(c.frame.renderProblem);
    constexpr double kErrorSeconds = 8.0;
    if (ImGui::GetTime() - c.state.errorTime < kErrorSeconds) add("Not possible: " + c.state.error);
    if (text.empty()) return;

    const float padding = ImGui::GetFontSize() * 0.6f;
    const float wrap = std::max(50.0f, imageMax.x - imageMin.x - padding * 4.0f);
    const ImVec2 size = ImGui::CalcTextSize(text.c_str(), nullptr, false, wrap);
    const ImVec2 lo(imageMin.x + padding, imageMax.y - size.y - padding * 2.5f);
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->AddRectFilled(lo, ImVec2(lo.x + size.x + padding * 2.0f, lo.y + size.y + padding * 1.5f),
                        IM_COL32(20, 16, 16, 225), padding * 0.5f);
    list->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(lo.x + padding, lo.y + padding * 0.75f),
                  ImGui::GetColorU32(kErrorColor), text.c_str(), nullptr, wrap);
}

} // namespace

void drawViewportPanel(const PanelContext& c) {
    if (!ImGui::Begin(kViewportWindow, nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        return;
    }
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
        drawMessages(c, ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::SetWindowFocus();
        updateFlyCamera(c, hovered, ImGui::IsWindowFocused());
    }
    ImGui::End();
}

} // namespace vx::editor
