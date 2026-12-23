// What new voxels belong to, its materials, and editing by coordinates. Also the parts of the inspector that
// are about voxels (ADR-0033).
#include "core/voxel_ops.h"
#include "editor/panels.h"
#include "editor/widgets.h"

#include <algorithm>
#include <array>
#include <format>
#include <string>

namespace vx::editor {
namespace {

using VoxelCounts = std::array<std::size_t, gpu::kPaletteSize>; // per palette slot

float halfWidth() {
    return (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
}

// One swatch per material. A click makes it the active one.
void drawSwatches(const PanelContext& c, const VoxelModel& model, const VoxelCounts& counts) {
    const AssetTable<MaterialAsset>& materials = c.world.assets().materials;
    const float size = ImGui::GetFrameHeight();
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    bool first = true;
    for (std::size_t slot = 1; slot < counts.size(); ++slot) {
        if (counts[slot] == 0) continue;
        const Uuid id = materials.get(model.palette[slot]) ? model.palette[slot] : kDefaultMaterial;
        if (!std::exchange(first, false) && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + size < right) ImGui::SameLine();
        ImGui::PushID(int(slot));
        if (ImGui::ColorButton("##slot", toImGui(materials.get(id)->albedo), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, {size, size}))
            c.state.tools.material = id;
        ImGui::SetItemTooltip("%s, %zu %s\nClick to make it the active material.", materials.info(id)->name.c_str(), counts[slot], counts[slot] == 1 ? "voxel" : "voxels");
        ImGui::PopID();
    }
}

void sizeText(const PanelContext& c, glm::ivec3 size) {
    const glm::vec3 metres = glm::vec3(size) * c.world.voxelSize();
    ImGui::TextDisabled("%d x %d x %d, %s x %s x %s", size.x, size.y, size.z, metresText(metres.x).c_str(), metresText(metres.y).c_str(),
                        metresText(metres.z).c_str());
}

void drawCoordinates(const PanelContext& c) {
    if (!ImGui::CollapsingHeader("Edit by coordinates")) return;
    glm::ivec3& cell = c.state.typedCell;
    rowLabel("x, y, z");
    ImGui::InputInt3("##position", &cell.x);
    helpTooltip("In the world. y is up, and the floor is at y = 0.");
    cell = glm::clamp(cell, glm::ivec3(-kReach), glm::ivec3(kReach - 1));
    const std::vector<PlacedVoxels> all = visibleVoxels(c.world, c.state.openGroup);
    const PlacedVoxels* seen = seenAt(all, cell);
    rowLabel("Contains");
    if (seen) {
        const AssetTable<MaterialAsset>& materials = c.world.assets().materials;
        const AssetInfo* material = materials.info(seen->voxels->palette[cellAt(*seen->voxels, cell - seen->origin)]);
        ImGui::Text("%s, in %s", (material ? material : materials.info(kDefaultMaterial))->name.c_str(),
                    quoted(nameOf(c.world.registry(), c.world.find(seen->entity))).c_str());
    } else ImGui::TextDisabled("nothing");

    const auto edit = [&](const char* name, Uuid entity, bool places) {
        VoxelChanges changes(c.world);
        const bool ok = places ? changes.set(entity, cell, c.state.tools.material) : changes.erase(entity, cell);
        c.act(name, Plan{.commands = ok ? changes.take() : std::vector<Command>{}, .created = {}, .problem = changes.problem()});
    };
    const float half = halfWidth();
    if (ImGui::Button("Place", ImVec2(half, 0))) edit("Place voxel", home(c.state), true);
    ImGui::SetItemTooltip("With the active material");
    ImGui::SameLine();
    ImGui::BeginDisabled(!seen || (!c.state.openGroup.isNull() && seen->entity != c.state.openGroup));
    if (ImGui::Button("Erase", ImVec2(half, 0))) edit("Erase voxel", seen->entity, false);
    ImGui::EndDisabled();
}

} // namespace

void drawVoxelInfo(const PanelContext& c, Uuid entity) {
    const std::optional<PlacedVoxels> own = placedVoxels(c.world, entity);
    const std::size_t count = own ? countSolidCells(*own->voxels) : 0;
    ImGui::Text("%zu %s", count, count == 1 ? "voxel" : "voxels");
    if (count > 0) sizeText(c, own->box.size());
}

void drawVoxelSelection(const PanelContext& c) {
    const VoxelSelection& selected = c.state.tools.selected;
    const std::optional<PlacedVoxels> from = placedVoxels(c.world, selected.entity);
    const std::optional<CellBox> box = selected.cells.bounds();
    if (!from || !box) return;
    VoxelCounts counts{};
    std::size_t total = 0;
    for (const VoxelRun& run : runsIn(*from->voxels, selected.cells)) {
        counts[run.material] += run.length;
        total += run.length;
    }
    ImGui::SeparatorText("Selected voxels");
    ImGui::Text("%zu %s", total, total == 1 ? "voxel" : "voxels");
    sizeText(c, box->size());
    drawSwatches(c, *from->voxels, counts);

    const float half = halfWidth();
    const bool toGroup = isTargetGroup(c);
    if (ImGui::Button(toGroup ? "Add to group" : "Group", {half, 0})) groupSelection(c);
    ImGui::SetItemTooltip("%s", toGroup ? "Ctrl+G: moves the voxels into the selected group" : "Ctrl+G: makes one object of them, which can be moved, copied and hidden");
    ImGui::SameLine();
    if (ImGui::Button("Paint", {half, 0})) c.act("Paint selection", paintVoxels(c.world, selected, c.state.tools.material));
    ImGui::SetItemTooltip("Gives all of them the active material");
    if (ImGui::Button("Copy as group", {half, 0})) duplicateSelection(c, false);
    ImGui::SetItemTooltip("Ctrl+D: a copy next to them, as a new group");
    ImGui::SameLine();
    if (ImGui::Button("Delete", {half, 0})) deleteSelection(c);
    if (selected.entity != kLooseVoxels) {
        if (ImGui::Button("Take out of the group", {-FLT_MIN, 0})) ungroupSelection(c);
        ImGui::SetItemTooltip("Ctrl+Shift+G");
    }
    if (!toGroup) ImGui::TextDisabled("Ctrl+click a group to add them to it.");
    ImGui::Spacing();
}

void drawVoxelPanel(const PanelContext& c) {
    if (!ImGui::Begin(kVoxelWindow)) return ImGui::End();
    const Uuid open = c.state.openGroup;
    ImGui::TextDisabled("New voxels belong to");
    if (open.isNull()) {
        ImGui::TextUnformatted("no group: they are loose");
        helpTooltip("Draw anywhere in the world. Select voxels with Box select or Select same and press Ctrl+G to make a group "
                    "of them, or double-click a group to open it and draw in there.");
    } else {
        ImGui::Text("the group %s", quoted(nameOf(c.world.registry(), c.world.find(open))).c_str());
        if (ImGui::Button("Done", {-FLT_MIN, 0})) return leaveGroup(c, false), ImGui::End();
        ImGui::SetItemTooltip("Esc: leaves the group");
    }
    ImGui::SeparatorText(open.isNull() ? "Loose voxels" : "In this group");
    drawVoxelInfo(c, home(c.state));
    if (const std::optional<PlacedVoxels> own = placedVoxels(c.world, home(c.state))) {
        VoxelCounts counts{};
        std::copy(own->voxels->usage.begin(), own->voxels->usage.end(), counts.begin());
        drawSwatches(c, *own->voxels, counts);
    }
    ImGui::Spacing();
    drawCoordinates(c);
    ImGui::End();
}

} // namespace vx::editor
