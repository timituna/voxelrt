// src/editor/editor.cpp
#include "editor/editor.h"
#include "core/reflect.h"
#include <imgui.h>
#include <glm/gtc/type_ptr.hpp>

namespace vx::editor {

namespace {

struct InspectorVisitor {
    bool modified = false;

    void operator()(const char* label, std::string& val) {
        char buf[256]{};
        std::snprintf(buf, sizeof(buf), "%s", val.c_str());
        if (ImGui::InputText(label, buf, sizeof(buf))) {
            val = buf;
            modified = true;
        }
    }
    void operator()(const char* label, Uuid& val) {
        ImGui::Text("%s: %s", label, val.toHex().c_str());
    }
    void operator()(const char* label, uint32_t& val) {
        int tmp = static_cast<int>(val);
        if (ImGui::DragInt(label, &tmp, 1.0f, 0, 4096)) {
            val = static_cast<uint32_t>(tmp);
            modified = true;
        }
    }
    void operator()(const char* label, float& val, Range r = {0.0f, 100.0f}) {
        if (ImGui::DragFloat(label, &val, 0.02f, r.min, r.max)) modified = true;
    }
    void operator()(const char* label, glm::vec3& val) {
        if (ImGui::DragFloat3(label, glm::value_ptr(val), 0.1f)) modified = true;
    }
    void operator()(const char* label, glm::vec3& val, Color) {
        if (ImGui::ColorEdit3(label, glm::value_ptr(val))) modified = true;
    }
    void operator()(const char* label, glm::quat& val) {
        glm::vec3 euler = glm::degrees(glm::eulerAngles(val));
        if (ImGui::DragFloat3(label, glm::value_ptr(euler), 0.5f)) {
            val = glm::quat(glm::radians(euler));
            modified = true;
        }
    }
};

template <std::size_t I = 0>
void inspectEntityComponents(const entt::registry& reg, Entity e, Uuid id, std::vector<Command>& outCmds) {
    if constexpr (I < std::variant_size_v<AnyComponent>) {
        using CompT = std::variant_alternative_t<I, AnyComponent>;
        if (reg.all_of<CompT>(e)) {
            if (ImGui::CollapsingHeader(componentName<CompT>().data(), ImGuiTreeNodeFlags_DefaultOpen)) {
                if constexpr (!std::is_empty_v<CompT>) {
                    CompT copy = reg.get<CompT>(e);
                    InspectorVisitor visitor;
                    visit(copy, visitor);
                    if (visitor.modified) {
                        outCmds.push_back(SetComponent{id, AnyComponent{std::in_place_index<I>, std::move(copy)}});
                    }
                } else {
                    ImGui::TextDisabled("(Tag component)");
                }
            }
        }
        inspectEntityComponents<I + 1>(reg, e, id, outCmds);
    }
}

} // namespace

void Editor::onEntityDestroyed(const EntityDestroyedEvent& e) {
    if (selectedEntity_ == e.id) {
        selectedEntity_ = {};
    }
}

EditorOutput Editor::draw(const World& world, void* sceneTextureId, float fps) {
    EditorOutput out;
    ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport());

    drawViewport(world, sceneTextureId, out.commands);
    drawScenePanel(world, out.commands);
    drawInspectorPanel(world, out.commands);
    drawVoxelEditorPanel(world, out.commands);

    ImGui::Begin("Stats");
    ImGui::Text("FPS: %.1f (%.2f ms)", fps, fps > 0.0f ? 1000.0f / fps : 0.0f);
    const char* presets[] = {"1280x720 (720p)", "1920x1080 (1080p)"};
    if (ImGui::Combo("Render Res", &resPreset_, presets, 2)) {
        out.renderResChanged    = true;
        out.desiredRenderWidth  = (resPreset_ == 0) ? 1280 : 1920;
        out.desiredRenderHeight = (resPreset_ == 0) ? 720  : 1080;
    }
    ImGui::End();

    return out;
}

void Editor::drawViewport(const World& world, void* sceneTextureId, std::vector<Command>& outCmds) {
    ImGui::Begin("Viewport");
    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (sceneTextureId && avail.x > 0 && avail.y > 0) {
        ImGui::Image(reinterpret_cast<ImTextureID>(sceneTextureId), avail);
    }

    // Input gating (§6.4): active only when Viewport hovered/focused and not typing
    ImGuiIO& io = ImGui::GetIO();
    if ((ImGui::IsWindowHovered() || ImGui::IsWindowFocused()) && !io.WantTextInput) {
        const auto& reg = world.registry();
        for (auto [e, pid, tf, cam] : reg.view<PersistentId, Transform, Camera, ActiveCamera>().each()) {
            Transform updated = tf;
            bool moved = false;
            float speed = 25.0f * io.DeltaTime;

            if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
                camYaw_   -= io.MouseDelta.x * 0.003f;
                camPitch_  = glm::clamp(camPitch_ - io.MouseDelta.y * 0.003f, -1.5f, 1.5f);
                updated.rotation = glm::quat(glm::vec3(camPitch_, camYaw_, 0.0f));
                moved = true;
            }
            glm::vec3 fwd   = updated.rotation * glm::vec3(0.0f, 0.0f, -1.0f);
            glm::vec3 right = updated.rotation * glm::vec3(1.0f, 0.0f, 0.0f);

            if (ImGui::IsKeyDown(ImGuiKey_W)) { updated.position += fwd * speed; moved = true; }
            if (ImGui::IsKeyDown(ImGuiKey_S)) { updated.position -= fwd * speed; moved = true; }
            if (ImGui::IsKeyDown(ImGuiKey_D)) { updated.position += right * speed; moved = true; }
            if (ImGui::IsKeyDown(ImGuiKey_A)) { updated.position -= right * speed; moved = true; }
            if (ImGui::IsKeyDown(ImGuiKey_E)) { updated.position.y += speed; moved = true; }
            if (ImGui::IsKeyDown(ImGuiKey_Q)) { updated.position.y -= speed; moved = true; }

            if (moved) outCmds.push_back(SetComponent{pid.value, updated});
            break;
        }
    }
    ImGui::End();
}

void Editor::drawScenePanel(const World& world, std::vector<Command>& outCmds) {
    ImGui::Begin("Scene");
    if (ImGui::Button("+ Empty Entity")) {
        Uuid id = Uuid::generate();
        outCmds.push_back(CreateEntity{id, {Name{"New Entity"}, Transform{}}});
        selectedEntity_ = id;
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete") && !selectedEntity_.isZero()) {
        outCmds.push_back(DestroyEntity{selectedEntity_});
    }
    ImGui::Separator();

    const auto& reg = world.registry();
    for (auto [e, pid, name] : reg.view<PersistentId, Name>().each()) {
        bool selected = (pid.value == selectedEntity_);
        if (ImGui::Selectable((name.value + "##" + pid.value.toHex()).c_str(), selected)) {
            selectedEntity_ = pid.value;
        }
    }
    ImGui::End();
}

void Editor::drawInspectorPanel(const World& world, std::vector<Command>& outCmds) {
    ImGui::Begin("Inspector");
    Entity e = world.find(selectedEntity_);
    if (e != entt::null) {
        inspectEntityComponents(world.registry(), e, selectedEntity_, outCmds);
    } else {
        ImGui::TextDisabled("Select an entity in the Scene panel.");
    }
    ImGui::End();
}

void Editor::drawVoxelEditorPanel(const World& world, std::vector<Command>& outCmds) {
    ImGui::Begin("Voxel Editor");
    if (activeModelUuid_.isZero()) {
        world.assets().forEach([&](AssetHandle<VoxelModel>, const AssetInfo& info, const VoxelModel&) {
            if (activeModelUuid_.isZero()) activeModelUuid_ = info.id;
        });
    }

    ImGui::InputInt3("Coord (X,Y,Z)", editCoord_);
    ImGui::SliderInt("Material (0=Air)", &editMaterial_, 0, int(gpu::kMaterialCount - 1));
    if (ImGui::Button("Set Voxel") && !activeModelUuid_.isZero()) {
        VoxelEdit ed{
            static_cast<uint16_t>(std::max(0, editCoord_[0])),
            static_cast<uint16_t>(std::max(0, editCoord_[1])),
            static_cast<uint16_t>(std::max(0, editCoord_[2])),
            static_cast<uint8_t>(editMaterial_)
        };
        outCmds.push_back(SetVoxels{activeModelUuid_, {ed}});
    }
    ImGui::End();
}

} // namespace vx::editor