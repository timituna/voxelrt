#include "editor/editor.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/quaternion.hpp>
#include <imgui_internal.h>  // DockBuilder for the default layout

#include "core/components.h"

namespace vx::editor {
namespace {

constexpr float kMoveSpeed = 8.0f;          // units per second
constexpr float kLookSensitivity = 0.003f;  // radians per pixel

}  // namespace

std::vector<Command> Editor::drawUi(const World& world, ImTextureID sceneTexture, ImVec2 sceneSize,
                                    const Stats& stats, float dt) {
    std::vector<Command> commands;
    const ImGuiID dockspace = ImGui::DockSpaceOverViewport();
    if (!layoutDone_) {
        // Default layout: Viewport in the middle, Scene left, Stats right.
        ImGui::DockBuilderRemoveNode(dockspace);
        ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockspace, ImGui::GetMainViewport()->WorkSize);
        ImGuiID center = dockspace;
        const ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.17f, nullptr, &center);
        const ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.22f, nullptr, &center);
        ImGui::DockBuilderDockWindow("Viewport", center);
        ImGui::DockBuilderDockWindow("Scene", left);
        ImGui::DockBuilderDockWindow("Stats", right);
        ImGui::DockBuilderFinish(dockspace);
        layoutDone_ = true;
    }
    drawViewport(sceneTexture, sceneSize);
    drawScene(world);
    drawStats(stats);
    if (auto cmd = flyCamera(world, dt)) commands.push_back(std::move(*cmd));
    return commands;
}

void Editor::drawViewport(ImTextureID texture, ImVec2 sceneSize) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("Viewport");
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
    viewport_.sizePixels = ImVec2(avail.x * scale.x, avail.y * scale.y);
    viewport_.hovered = ImGui::IsWindowHovered();
    if (texture != 0 && sceneSize.x > 0 && sceneSize.y > 0 && avail.x > 1 && avail.y > 1) {
        // Fit the render (fixed resolution, design F8) into the panel, keep aspect.
        const float s = std::min(avail.x / sceneSize.x, avail.y / sceneSize.y);
        const ImVec2 size(sceneSize.x * s, sceneSize.y * s);
        const ImVec2 cursor = ImGui::GetCursorPos();
        ImGui::SetCursorPos(ImVec2(cursor.x + (avail.x - size.x) * 0.5f,
                                   cursor.y + (avail.y - size.y) * 0.5f));
        ImGui::Image(texture, size);
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void Editor::drawStats(const Stats& s) {
    ImGui::Begin("Stats");
    ImGui::Text("%.1f fps  (CPU %.2f ms)", s.fps, s.cpuFrameMs);
    if (s.gpuTraceMs >= 0.0) {
        ImGui::Text("GPU trace: %.2f ms", s.gpuTraceMs);
    } else {
        ImGui::TextDisabled("GPU trace: idle (converged)");
    }
    ImGui::Text("Samples: %u", s.samples);
    ImGui::Separator();
    ImGui::TextWrapped("Device: %s (%s)", s.device.c_str(), s.deviceType.c_str());
    if (s.deviceType != "discrete") ImGui::TextColored(ImVec4(1, 0.7f, 0.2f, 1), "Not a discrete GPU");
    ImGui::Text("Present: %s", s.presentMode.c_str());
    ImGui::Text("Reflections: %s", s.reflections ? "on" : "off (--reflections)");
    if (s.validation) {
        ImGui::Text("Validation: %u message(s)", s.validationMessages);
    } else {
        ImGui::TextDisabled("Validation: off");
    }
    ImGui::Separator();
    ImGui::Text("Render: %u x %u", s.renderWidth, s.renderHeight);
    int choice = static_cast<int>(resolution_);
    ImGui::RadioButton("720p", &choice, 0);
    ImGui::SameLine();
    ImGui::RadioButton("1080p", &choice, 1);
    ImGui::SameLine();
    ImGui::RadioButton("Match viewport", &choice, 2);
    resolution_ = static_cast<RenderResolution>(choice);
    ImGui::Separator();
    ImGui::TextDisabled("Viewport: right-drag to look,");
    ImGui::TextDisabled("WASD move, Q/E down/up, Shift fast");
    ImGui::End();
}

void Editor::drawScene(const World& world) {
    ImGui::Begin("Scene");
    const entt::registry& reg = world.registry();
    for (const Entity e : reg.view<PersistentId, Name>()) {
        const Uuid id = reg.get<PersistentId>(e).value;
        const std::string& name = reg.get<Name>(e).value;
        const bool disabled = reg.all_of<Disabled>(e);
        if (disabled) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::PushID(static_cast<int>(id.lo));
        if (ImGui::Selectable(name.empty() ? "(unnamed)" : name.c_str(), selected_ == id)) selected_ = id;
        ImGui::PopID();
        if (disabled) ImGui::PopStyleColor();
    }
    ImGui::Separator();
    world.assets().forEach([](auto, const AssetInfo& info, const VoxelModel& m) {
        ImGui::TextDisabled("Model '%s': %u x %u x %u, %zu cubes, %zu materials", info.name.c_str(),
                            m.dims.x, m.dims.y, m.dims.z, m.cubes.size(), m.materials.size());
    });
    ImGui::End();
}

std::optional<Command> Editor::flyCamera(const World& world, float dt) {
    const ImGuiIO& io = ImGui::GetIO();
    // Input gating (design §6.4): only while the viewport is hovered, or while a
    // look-drag that started there continues; never while typing.
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && viewport_.hovered) looking_ = true;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) looking_ = false;
    if ((!viewport_.hovered && !looking_) || io.WantTextInput) return std::nullopt;

    const entt::registry& reg = world.registry();
    for (const Entity e : reg.view<ActiveCamera, Transform, PersistentId>()) {
        Transform t = reg.get<Transform>(e);
        glm::vec3 forward = t.rotation * glm::vec3(0, 0, -1);
        float yaw = std::atan2(forward.x, -forward.z);
        float pitch = std::asin(std::clamp(forward.y, -1.0f, 1.0f));
        bool changed = false;
        if (looking_ && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
            yaw += io.MouseDelta.x * kLookSensitivity;
            pitch = std::clamp(pitch - io.MouseDelta.y * kLookSensitivity, -1.5f, 1.5f);
            changed = true;
        }
        forward = glm::vec3(std::sin(yaw) * std::cos(pitch), std::sin(pitch),
                            -std::cos(yaw) * std::cos(pitch));
        const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0, 1, 0)));
        glm::vec3 move(0.0f);
        if (ImGui::IsKeyDown(ImGuiKey_W)) move += forward;
        if (ImGui::IsKeyDown(ImGuiKey_S)) move -= forward;
        if (ImGui::IsKeyDown(ImGuiKey_D)) move += right;
        if (ImGui::IsKeyDown(ImGuiKey_A)) move -= right;
        if (ImGui::IsKeyDown(ImGuiKey_E)) move.y += 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_Q)) move.y -= 1.0f;
        if (glm::dot(move, move) > 0.0f) {
            const float speed = kMoveSpeed * (io.KeyShift ? 4.0f : 1.0f);
            t.position += glm::normalize(move) * speed * dt;
            changed = true;
        }
        if (!changed) return std::nullopt;
        t.rotation = glm::quatLookAtRH(forward, glm::vec3(0, 1, 0));
        return SetComponent{reg.get<PersistentId>(e).value, t};
    }
    return std::nullopt;
}

}  // namespace vx::editor
