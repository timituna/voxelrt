// The model of the selected entity: who shares it, its size, its palette, and editing by coordinates.
#include "core/voxel_ops.h"
#include "editor/panels.h"
#include "editor/widgets.h"

#include <algorithm>
#include <format>
#include <string>

namespace vx::editor {
namespace {

const MaterialAsset& materialIn(const PanelContext& c, const VoxelModel& model, int slot) {
    const AssetTable<MaterialAsset>& materials = c.world.assets().materials;
    const MaterialAsset* material = materials.get(model.palette[std::size_t(slot)]);
    return material ? *material : *materials.get(kDefaultMaterial);
}

std::string materialName(const PanelContext& c, const VoxelModel& model, int slot) {
    const AssetInfo* info = c.world.assets().materials.info(model.palette[std::size_t(slot)]);
    return info ? info->name : c.world.assets().materials.info(kDefaultMaterial)->name;
}

void drawSharing(const PanelContext& c, Uuid model) {
    const std::size_t users = entitiesUsing(c.world, model).size();
    if (users < 2) return;
    warningText(std::format("{} entities share this model: an edit changes all of them.", users).c_str());
    if (ImGui::Button("Make model unique", {-FLT_MIN, 0})) c.act("Make model unique", makeModelUnique(c.world, c.state.selection).commands);
    ImGui::SetItemTooltip("Gives the selected entity a copy of the model.");
}

void drawPalette(const PanelContext& c, Uuid id, const VoxelModel& model) {
    int assigned = 0, unused = 0;
    for (std::size_t slot = 1; slot < gpu::kPaletteSize; ++slot) {
        if (model.palette[slot].isNull() && model.usage[slot] == 0) continue;
        ++assigned;
        unused += model.usage[slot] == 0;
    }
    ImGui::SeparatorText("Palette");
    ImGui::TextDisabled("%d of 255 slots, %d without voxels", assigned, unused);
    const float size = ImGui::GetFrameHeight();
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    bool first = true;
    for (int slot = 1; slot < int(gpu::kPaletteSize); ++slot) {
        if (model.palette[std::size_t(slot)].isNull() && model.usage[std::size_t(slot)] == 0) continue;
        if (!std::exchange(first, false) && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + size < right) ImGui::SameLine();
        ImGui::PushID(slot);
        if (ImGui::ColorButton("##slot", toImGui(materialIn(c, model, slot).albedo), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, {size, size}))
            c.state.tools.material = model.palette[std::size_t(slot)].isNull() ? kDefaultMaterial : model.palette[std::size_t(slot)];
        ImGui::SetItemTooltip("%s, %u voxels", materialName(c, model, slot).c_str(), model.usage[std::size_t(slot)]);
        ImGui::PopID();
    }
    ImGui::BeginDisabled(unused == 0);
    if (ImGui::Button("Remove unused slots", {-FLT_MIN, 0})) c.act("Remove unused slots", removeUnusedSlots(c.world, id));
    ImGui::EndDisabled();
}

void drawCoordinates(const PanelContext& c, Uuid id, const VoxelModel& model) {
    if (!ImGui::CollapsingHeader("Edit by coordinates")) return;
    glm::ivec3& cell = c.state.typedCell;
    rowLabel("x, y, z");
    ImGui::InputInt3("##position", &cell.x);
    cell = glm::clamp(cell, glm::ivec3(0), glm::ivec3(model.dims) - 1);
    const glm::uvec3 p(cell);
    const uint8_t current = cellAt(model, p.x, p.y, p.z);
    rowLabel("Contains");
    if (current == 0) ImGui::TextDisabled("nothing");
    else ImGui::TextUnformatted(materialName(c, model, current).c_str());

    const auto edit = [&](uint8_t slot, std::vector<Command> commands) {
        commands.push_back(SetVoxels{id, {{uint16_t(p.x), uint16_t(p.y), uint16_t(p.z), slot}}});
        c.act(slot ? "Place voxel" : "Erase voxel", std::move(commands));
    };
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (ImGui::Button("Place", ImVec2(half, 0))) {
        std::vector<Command> commands;
        if (const auto slot = slotFor(c.world, id, c.state.tools.material, commands)) edit(*slot, std::move(commands));
        else c.notify("The palette of this model is full: it already uses 255 materials.", Notice::Fix::RemoveUnusedSlots, id);
    }
    ImGui::SetItemTooltip("With the active material");
    ImGui::SameLine();
    ImGui::BeginDisabled(current == 0);
    if (ImGui::Button("Erase", ImVec2(half, 0))) edit(0, {});
    ImGui::EndDisabled();
}

} // namespace

void drawVoxelPanel(const PanelContext& c) {
    if (!ImGui::Begin(kVoxelWindow)) return ImGui::End();
    const std::optional<PlacedModel> selected = placedModel(c.world, c.state.selection);
    if (!selected) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Select an entity with a voxel model. Then place, erase and paint voxels with the tools above the image.");
        ImGui::PopTextWrapPos();
        return ImGui::End();
    }
    const VoxelModel& model = *selected->model;
    ImGui::TextUnformatted(c.world.assets().models.info(selected->id)->name.c_str());
    drawSharing(c, selected->id);
    ImGui::SeparatorText("Size");
    const glm::vec3 metres = glm::vec3(model.dims) * c.world.voxelSize();
    ImGui::Text("%u x %u x %u voxels", model.dims.x, model.dims.y, model.dims.z);
    ImGui::TextDisabled("%s x %s x %s", metresText(metres.x).c_str(), metresText(metres.y).c_str(), metresText(metres.z).c_str());
    if (ImGui::Button("Resize...", {-FLT_MIN, 0})) openResizeDialog(c, selected->id);
    drawPalette(c, selected->id, model);
    drawCoordinates(c, selected->id, model);
    ImGui::End();
}

} // namespace vx::editor
