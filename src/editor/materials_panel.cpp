// The project's materials and the editor for the active one (design v2 4.2, E11).
#include "core/reflect.h"
#include "core/voxel_ops.h"
#include "editor/asset_list.h"

#include <format>

namespace vx::editor {
namespace {

const std::map<std::string, std::string, std::less<>> kHelp{
    {"albedo", "The colour of the surface."},
    {"roughness", "0 = polished, 1 = matt."},
    {"metallic", "0 = plastic, wood, stone and so on; 1 = metal. Metals look dark while reflections are off."},
    {"transmission", "0 = opaque, 1 = clear as glass. Light passes straight through and takes the colour of the material."},
    {"tintDistance", "After how many voxels the light has taken the full colour. Small = deeply coloured, large = almost clear."},
    {"emission", "How strongly the voxels glow. They look bright but light nothing else: add a point light for that."},
};

struct VisibleFields { // the tint only means something for transparent materials
    FieldEditor& editor;
    bool transparent;
    template <class... Args> void operator()(const char* name, Args&&... args) {
        if (transparent || std::string_view(name) != "tintDistance") editor(name, std::forward<Args>(args)...);
    }
};

void createMaterial(const PanelContext& c) {
    const Uuid id = generateUuid();
    const std::string name = unusedMaterialName(c.world, "Material");
    c.act("Create " + quoted(name), {CreateMaterial{id, name, {}}});
    c.state.tools.material = id;
}

void drawList(const PanelContext& c) {
    AssetList list(c, "materials");
    const AssetTable<MaterialAsset>& materials = c.world.assets().materials;
    std::map<Uuid, std::size_t> voxels; // by material
    c.world.assets().models.forEach([&](AssetHandle<VoxelModel>, const AssetInfo&, const VoxelModel& model) {
        for (std::size_t slot = 1; slot < gpu::kPaletteSize; ++slot) voxels[model.palette[slot]] += model.usage[slot];
    });
    materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo& info, const MaterialAsset& material) {
        const std::size_t count = voxels[info.id];
        const std::string details = count == 0 ? "" : std::format("{} {}", count, count == 1 ? "voxel" : "voxels");
        if (list.row({.id = info.id, .name = info.name, .details = details, .current = c.state.tools.material == info.id, .swatch = &material.albedo}))
            c.state.tools.material = info.id;
        if (list.beginMenu()) {
            c.state.tools.material = info.id;
            if (ImGui::MenuItem("Duplicate")) {
                const Plan copy = duplicateMaterial(c.world, info.id);
                c.act("Duplicate " + quoted(info.name), copy);
                c.state.tools.material = copy.created;
            }
            if (ImGui::MenuItem("Rename")) list.startRename(info.id, info.name);
            ImGui::Separator();
            if (ImGui::MenuItem("Delete", nullptr, false, info.id != kDefaultMaterial)) {
                if (count == 0) c.act("Delete " + quoted(info.name), deleteMaterial(c.world, info.id));
                else {
                    c.state.materialToDelete = info.id;
                    c.state.openDeleteMaterial = true;
                }
            }
            ImGui::EndPopup();
        }
        list.endRow();
    });
}

// Only offered where it makes a difference: for the selected voxels, or for all of the selected group.
void drawMakeUnique(const PanelContext& c, Uuid material) {
    const VoxelSelection& selected = c.state.tools.selected;
    const bool some = hasSelectedVoxels(c.state);
    const std::optional<PlacedVoxels> placed = placedVoxels(c.world, some ? selected.entity : c.state.selection);
    if (!placed) return;
    const uint32_t slot = slotOf(*placed->voxels, material);
    if (slot == 0 || placed->voxels->usage[slot] == 0) return;
    if (ImGui::Button(some ? "Make unique for the selected voxels" : "Make unique for the selected group", {-FLT_MIN, 0})) {
        const Plan plan = some ? makeMaterialUnique(c.world, selected, material) : makeMaterialUnique(c.world, c.state.selection, material);
        if (c.act("Make material unique", plan)) c.state.tools.material = plan.created;
    }
    helpTooltip("Gives them a copy of this material. All other voxels keep the original.");
}

} // namespace

void drawMaterialsPanel(const PanelContext& c) {
    if (!ImGui::Begin(kMaterialsWindow)) return ImGui::End();
    if (ImGui::Button("New material")) createMaterial(c);
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    helpTooltip("Click a material to use it with Place, Paint and Box fill. A change is seen on every voxel that has the "
                "material. Right-click for more.");
    const float editorHeight = ImGui::GetFrameHeightWithSpacing() * 10.5f;
    const float listHeight = std::max(ImGui::GetFrameHeightWithSpacing() * 4.0f, ImGui::GetContentRegionAvail().y - editorHeight);
    if (ImGui::BeginChild("list", {0.0f, listHeight}, ImGuiChildFlags_Borders)) drawList(c);
    ImGui::EndChild();

    const Uuid id = c.world.assets().materials.get(c.state.tools.material) ? c.state.tools.material : kDefaultMaterial;
    MaterialAsset material = *c.world.assets().materials.get(id);
    const std::string& name = c.world.assets().materials.info(id)->name;
    ImGui::SeparatorText(name.c_str());
    ImGui::PushID(toString(id).c_str());
    FieldEditor fields;
    fields.help = &kHelp;
    VisibleFields visible{fields, material.transmission > 0.0f};
    visit(material, visible);
    if (fields.changed) c.change("Change material " + quoted(name), {SetMaterial{id, material}});
    if (material.metallic > 0.5f && !c.frame.settings.render.reflections)
        warningText("Metals look dark while reflections are off (Settings tab).");
    drawMakeUnique(c, id);
    ImGui::PopID();
    ImGui::End();
}

void drawDeleteMaterialDialog(const PanelContext& c) {
    if (!beginDialog("Delete material", c.state.openDeleteMaterial)) return;
    const Uuid id = c.state.materialToDelete;
    const AssetInfo* info = c.world.assets().materials.info(id);
    if (!info) {
        ImGui::CloseCurrentPopup();
        return ImGui::EndPopup();
    }
    ImGui::Text("Some voxels have the material %s.", quoted(info->name).c_str());
    ImGui::TextUnformatted("They will get the Default material instead.");
    ImGui::Spacing();
    if (ImGui::Button("Delete")) {
        c.act("Delete " + quoted(info->name), deleteMaterial(c.world, id));
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || escapePressed()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

} // namespace vx::editor
