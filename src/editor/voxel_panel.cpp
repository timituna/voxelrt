// Voxel editing by typing coordinates (design F4). Picking and brushes arrive in v2.
#include "core/systems.h"
#include "core/voxel_ops.h"
#include "editor/panels.h"
#include "editor/widgets.h"

#include <format>
#include <string>

namespace vx::editor {
namespace {

// The model of the selected entity.
Uuid modelToEdit(const PanelContext& c) {
    const Entity entity = c.world.find(c.state.selection);
    const VoxelModelRef* ref = entity == entt::null ? nullptr : c.world.registry().try_get<VoxelModelRef>(entity);
    return ref ? ref->model : Uuid{};
}

const MaterialAsset& materialIn(const PanelContext& c, const VoxelModel& model, int slot) {
    const AssetTable<MaterialAsset>& materials = c.world.assets().materials;
    const MaterialAsset* material = materials.get(model.palette[std::size_t(slot)]);
    return material ? *material : *materials.get(kDefaultMaterial);
}

void swatchTooltip(int index, const MaterialAsset& m) {
    if (!ImGui::BeginItemTooltip()) return;
    ImGui::Text("Material %d", index);
    ImGui::TextDisabled("roughness %.2f, metallic %.0f%%, emission %.1f", m.roughness, m.metallic * 100.0f, m.emission);
    ImGui::EndTooltip();
}

void drawPalette(const PanelContext& c, const VoxelModel& model, int& material) {
    const float size = ImGui::GetFrameHeight() * 1.15f;
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    for (int i = 1; i < int(gpu::kPaletteSize); ++i) {
        if (model.palette[std::size_t(i)].isNull()) continue;
        ImGui::PushID(i);
        const bool selected = i == material;
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, selected ? 2.0f : 0.0f);
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1, 1, 1, 1));
        if (ImGui::ColorButton("##swatch", toImGui(materialIn(c, model, i).albedo),
                               ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(size, size)))
            material = i;
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        swatchTooltip(i, materialIn(c, model, i));
        ImGui::PopID();
        const float next = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + size;
        if (next < right && i + 1 < int(gpu::kPaletteSize)) ImGui::SameLine();
    }
}

void drawEditing(const PanelContext& c, Uuid id, const VoxelModel& model) {
    VoxelTool& tool = c.state.voxel;
    ImGui::SeparatorText("Voxel");
    rowLabel("x, y, z");
    ImGui::InputInt3("##position", &tool.position.x);
    tool.position = glm::clamp(tool.position, glm::ivec3(0), glm::ivec3(model.dims) - 1);
    const glm::uvec3 p(tool.position);
    const uint8_t current = cellAt(model, p.x, p.y, p.z);

    rowLabel("contains");
    if (current == 0) ImGui::TextDisabled("nothing");
    else {
        const float size = ImGui::GetTextLineHeight();
        ImGui::ColorButton("##current", toImGui(materialIn(c, model, current).albedo), ImGuiColorEditFlags_NoTooltip, ImVec2(size, size));
        ImGui::SameLine();
        ImGui::Text("material %d", int(current));
    }

    rowLabel("material");
    ImGui::Text("%d", tool.material);
    drawPalette(c, model, tool.material);

    const auto edit = [&](uint8_t material) {
        c.act(material ? "Place voxel" : "Erase voxel", {SetVoxels{id, {{uint16_t(p.x), uint16_t(p.y), uint16_t(p.z), material}}}});
    };
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    ImGui::BeginDisabled(current == tool.material);
    if (ImGui::Button("Place", ImVec2(half, 0))) edit(uint8_t(tool.material));
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(current == 0);
    if (ImGui::Button("Delete", ImVec2(half, 0))) edit(0);
    ImGui::EndDisabled();
}

void drawResize(const PanelContext& c, Uuid id, const VoxelModel& model) {
    VoxelTool& tool = c.state.voxel;
    if (tool.dimsOf != id || tool.dimsSeen != model.dims) {
        tool.dimsOf = id;
        tool.dimsSeen = model.dims;
        tool.newDims = glm::ivec3(model.dims);
    }
    ImGui::SeparatorText("Model size");
    rowLabel("size");
    ImGui::InputInt3("##dims", &tool.newDims.x);
    tool.newDims = glm::clamp(tool.newDims, glm::ivec3(1), glm::ivec3(int(kMaxModelDim)));
    const glm::uvec3 wanted(tool.newDims);
    const glm::uvec3 capacity = capacityFor(wanted);
    const auto mebibytes = [](glm::uvec3 v) { return static_cast<double>(std::size_t(v.x) * v.y * v.z) / (1024.0 * 1024.0); };
    ImGui::TextDisabled("allocated %u x %u x %u, %.2f MiB", model.capacity.x, model.capacity.y, model.capacity.z,
                        mebibytes(model.capacity));

    const bool shrinks = glm::any(glm::lessThan(wanted, model.dims));
    const bool grows = capacity != model.capacity;
    ImGui::BeginDisabled(wanted == model.dims);
    if (ImGui::Button("Resize", ImVec2(-FLT_MIN, 0))) {
        // Losing voxels or reallocating is always an explicit decision (design 5.7).
        if (shrinks || grows) ImGui::OpenPopup("Resize model");
        else c.act("Resize model", {ResizeModel{.model = id, .dims = wanted}});
    }
    ImGui::EndDisabled();

    if (ImGui::BeginPopupModal("Resize model", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Resize to %u x %u x %u?", wanted.x, wanted.y, wanted.z);
        if (shrinks) ImGui::BulletText("Voxels outside the new size are deleted.");
        if (grows) ImGui::BulletText("The model is reallocated: %.0f MiB of CPU and GPU memory.", mebibytes(capacity));
        ImGui::Spacing();
        if (ImGui::Button("Resize")) {
            c.act("Resize model", {ResizeModel{.model = id, .dims = wanted}});
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

} // namespace

void drawVoxelPanel(const PanelContext& c) {
    if (ImGui::Begin(kVoxelWindow)) {
        const Uuid id = modelToEdit(c);
        const VoxelModel* model = c.world.assets().models.get(id);
        if (!model) {
            ImGui::TextDisabled("Select an entity with a voxel model.");
        } else {
            ImGui::TextUnformatted(c.world.assets().models.info(id)->name.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("%u x %u x %u", model->dims.x, model->dims.y, model->dims.z);
            drawEditing(c, id, *model);
            drawResize(c, id, *model);
        }
    }
    ImGui::End();
}

} // namespace vx::editor
