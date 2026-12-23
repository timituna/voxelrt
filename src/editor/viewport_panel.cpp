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

void panelBehind(ImVec2 lo, ImVec2 hi) {
    ImGui::GetWindowDrawList()->AddRectFilled(lo, hi, IM_COL32(20, 18, 20, 225), ImGui::GetFontSize() * 0.3f);
}

// Messages over the lower left corner of the image.
void drawMessages(const PanelContext& c, ImVec2 imageMin, ImVec2 imageMax) {
    std::string text;
    const auto add = [&](const std::string& line) { text += (text.empty() ? "" : "\n") + line; };
    const auto activeCameras =
        c.world.registry().view<const Camera, const ActiveCamera, const Transform>(entt::exclude<Disabled>);
    if (activeCameras.begin() == activeCameras.end()) add("No active camera: select an entity with Camera and Transform and add ActiveCamera.");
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

// Over the upper left corner: which group is open, what the active tool can be told, and what can be done
// with the selected voxels.
void drawSelectionBar(const PanelContext& c, ImVec2 imageMin) {
    ToolState& tools = c.state.tools;
    const bool isOpen = c.world.find(c.state.openGroup) != entt::null, voxels = hasSelectedVoxels(c.state), same = tools.active == Tool::SelectSame;
    if (!isOpen && !voxels && !same) return;
    const float padding = ImGui::GetFontSize() * 0.6f;
    ImDrawList& list = *ImGui::GetWindowDrawList();
    list.ChannelsSplit(2); // the size is known afterwards
    list.ChannelsSetCurrent(1);
    ImGui::SetCursorScreenPos({imageMin.x + padding * 2.0f, imageMin.y + padding * 1.75f});
    ImGui::BeginGroup();
    if (isOpen) {
        std::string path = nameOf(c.world.registry(), c.world.find(c.state.openGroup));
        for (Uuid up = parentOf(c.world, c.state.openGroup); !up.isNull(); up = parentOf(c.world, up))
            path = nameOf(c.world.registry(), c.world.find(up)) + " > " + path;
        const std::size_t copies = linkedCopies(c.world, c.state.openGroup);
        if (copies > 0) path += std::format("  (changes {} linked {} too)", copies, copies == 1 ? "copy" : "copies");
        ImGui::AlignTextToFramePadding();
        ImGui::Text("In the group %s", path.c_str());
        ImGui::SameLine();
        if (ImGui::Button("Done")) leaveGroup(c, false);
        ImGui::SetItemTooltip("Leaves the group: new voxels are loose again, or belong to the group around it.\nKey: Esc, when nothing is selected");
    }
    if (same) {
        ImGui::Checkbox("Only the same material", &tools.sameMaterial);
        ImGui::SameLine();
        ImGui::Checkbox("Only connected voxels", &tools.connected);
    }
    if (voxels) {
        const std::size_t count = tools.selected.cells.count();
        const bool toGroup = isTargetGroup(c);
        const std::string group = toGroup ? "Add to " + quoted(nameOf(c.world.registry(), c.world.find(c.state.selection))) : "Group";
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%zu %s", count, count == 1 ? "voxel" : "voxels");
        ImGui::SameLine();
        if (ImGui::Button((group + "###group").c_str())) groupSelection(c);
        ImGui::SetItemTooltip("%s", toGroup ? "Ctrl+G: moves the voxels into the selected group"
                                            : "Ctrl+G: makes one object of them, which can be moved, copied and hidden.\nCtrl+click a group first to add them to that one.");
        ImGui::SameLine();
        if (ImGui::Button("Paint##selected")) c.act("Paint selection", paintVoxels(c.world, tools.selected, tools.material));
        ImGui::SetItemTooltip("Gives all of them the active material");
        ImGui::SameLine();
        if (ImGui::Button("Delete##selected")) deleteSelection(c);
    }
    ImGui::EndGroup();
    const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
    list.ChannelsSetCurrent(0);
    panelBehind({lo.x - padding, lo.y - padding * 0.75f}, {hi.x + padding, hi.y + padding * 0.75f});
    list.ChannelsMerge();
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
        drawSelectionBar(c, image.min);
        image.hovered = hovered && ImGui::GetHoveredID() == 0 && !c.state.camera.looking;
        updateGizmo(c, image);
        updateTools(c, image);

        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::SetWindowFocus();
        updateFlyCamera(c, hovered, ImGui::IsWindowFocused());
    }
    ImGui::End();
}

} // namespace vx::editor
