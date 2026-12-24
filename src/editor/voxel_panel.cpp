// Where new voxels go, what is there already, and editing by coordinates. Also the parts of the inspector that
// are about voxels.
#include "core/voxel_ops.h"
#include "editor/panels.h"
#include "editor/widgets.h"

#include <format>
#include <string>

namespace vx::editor {
namespace {

float halfWidth() {
    return (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
}

// One swatch per material. A click makes it the active one.
void drawSwatches(const PanelContext& c, const VoxelVolume& volume) {
    const float size = ImGui::GetFrameHeight();
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    bool first = true;
    for (const auto& [number, count] : volume.usage) {
        const MaterialAsset* material = c.world.material(number);
        if (!material) continue;
        if (!std::exchange(first, false) && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + size < right) ImGui::SameLine();
        ImGui::PushID(int(number));
        if (ImGui::ColorButton("##material", toImGui(material->albedo), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, {size, size}))
            c.state.tools.material = number;
        ImGui::SetItemTooltip("%s", std::format("{}, {} {}\nClick to make it the active material.", c.world.assets().materials.info(c.world.materialId(number))->name,
                                                count, count == 1 ? "voxel" : "voxels").c_str());
        ImGui::PopID();
    }
}

void drawCoordinates(const PanelContext& c) {
    if (!ImGui::CollapsingHeader("Edit by coordinates")) return;
    glm::ivec3& cell = c.state.typedCell;
    rowLabel("x, y, z");
    ImGui::InputInt3("##position", &cell.x);
    helpTooltip("In the world. y is up, and the ground plane is at y = 0.");
    cell = glm::clamp(cell, kWorldLo, kWorldHi - 1);
    const Level level = c.level();
    const std::vector<VisibleVolume> volumes = visibleVolumes(c.world, level.group);
    const VisibleVolume* seen = seenAt(volumes, cell);
    const bool isOwn = seen && seen->entity == level.voxelEntity();
    rowLabel("Contains");
    if (seen) {
        const Uuid material = c.world.materialId(cellAt(*seen->volume, cell - seen->origin));
        const std::string where = seen->entity == kLooseVoxels ? "a loose voxel" : "in " + c.name(seen->entity);
        ImGui::Text("%s, %s", c.world.assets().materials.info(material)->name.c_str(), where.c_str());
    } else ImGui::TextDisabled("nothing");

    const auto set = [&](const char* name, MaterialNumber material) {
        whenSettled(c, [=](const PanelContext& now) {
            const Level target = now.level();
            CellSet one;
            one.add(cell - target.origin);
            now.act(name, {setCells(now.world, target.owner, one, material)});
        });
    };
    const float half = halfWidth();
    ImGui::BeginDisabled(seen && !isOwn);
    if (ImGui::Button(isOwn ? "Paint###set" : "Place###set", ImVec2(half, 0))) set(isOwn ? "Paint voxel" : "Place voxel", c.state.tools.material);
    ImGui::SetItemTooltip("With the active material");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!isOwn);
    if (ImGui::Button("Erase", ImVec2(half, 0))) set("Erase voxel", kAir);
    ImGui::EndDisabled();
}

} // namespace

void drawVoxelInfo(const PanelContext& c, const VoxelVolume& volume) {
    const uint64_t count = countVoxels(volume);
    ImGui::TextUnformatted(std::format("{} {}", count, count == 1 ? "voxel" : "voxels").c_str());
    const std::optional<CellBox> box = solidBounds(volume);
    if (!box) return;
    const glm::ivec3 size = box->size();
    const glm::vec3 metres = glm::vec3(size) * c.world.voxelSize();
    ImGui::TextDisabled("%d x %d x %d, %s x %s x %s", size.x, size.y, size.z, metresText(metres.x).c_str(), metresText(metres.y).c_str(), metresText(metres.z).c_str());
    drawSwatches(c, volume);
}

void drawVoxelSelection(const PanelContext& c) {
    ImGui::SeparatorText("Selected voxels");
    drawVoxelInfo(c, c.state.shown);
    if (c.state.floating) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("They float above the scene until you deselect them. Then they replace what is in their place.");
        ImGui::PopTextWrapPos();
    }
    if (ImGui::Button("Change to the active material", {-FLT_MIN, 0})) paintSelected(c);
    ImGui::Spacing();
}

void drawVoxelPanel(const PanelContext& c) {
    if (!ImGui::Begin(kVoxelWindow)) return ImGui::End();
    if (c.isPlaying()) {
        ImGui::TextDisabled("Stop the game to draw voxels.");
        return ImGui::End();
    }
    const Level level = c.level();
    ImGui::TextDisabled("New voxels");
    if (level.group.isNull()) {
        ImGui::TextUnformatted("are loose: they belong to no group");
        helpTooltip("Draw anywhere in the world. Then select voxels, for example with Box select, and press Ctrl+G to make a group "
                    "of them, or double-click a group to open it and draw in there.");
    } else {
        ImGui::Text("belong to the open group %s", c.name(level.group).c_str());
    }
    ImGui::SeparatorText(level.group.isNull() ? "Loose voxels" : "In this group");
    drawVoxelInfo(c, *level.voxels);
    ImGui::Spacing();
    drawCoordinates(c);
    ImGui::End();
}

} // namespace vx::editor
