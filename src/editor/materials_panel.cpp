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
    std::map<Uuid, std::set<Uuid>> users; // material -> models
    c.world.assets().models.forEach([&](AssetHandle<VoxelModel>, const AssetInfo& info, const VoxelModel& model) {
        for (uint32_t slot = 1; slot < gpu::kPaletteSize; ++slot)
            if (!model.palette[slot].isNull()) users[model.palette[slot]].insert(info.id);
    });
    materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo& info, const MaterialAsset& material) {
        const std::size_t count = users[info.id].size();
        const std::string details = count == 0 ? "" : std::format("{} {}", count, count == 1 ? "model" : "models");
        if (list.row({.id = info.id, .name = info.name, .details = details, .current = c.state.tools.material == info.id, .swatch = &material.albedo}))
            c.state.tools.material = info.id;
        if (list.beginMenu()) {
            c.state.tools.material = info.id;
            if (ImGui::MenuItem("Duplicate")) {
                const Creation copy = duplicateMaterial(c.world, info.id);
                c.act("Duplicate " + quoted(info.name), copy.commands);
                c.state.tools.material = copy.id;
            }
            if (ImGui::MenuItem("Rename")) list.startRename(info.id, info.name);
            ImGui::Separator();
            if (ImGui::MenuItem("Delete", nullptr, false, info.id != kDefaultMaterial)) {
                if (count == 0) c.act("Delete " + quoted(info.name), deleteMaterial(c.world, info.id));
                else c.state.deleteAsset = {true, info.id};
            }
            ImGui::EndPopup();
        }
        list.endRow();
    });
}

// Only offered where it makes a difference.
void drawMakeUnique(const PanelContext& c, Uuid material) {
    const std::optional<PlacedModel> selected = placedModel(c.world, c.state.selection);
    if (!selected || slotOf(*selected->model, material) == 0) return;
    const std::string modelName = quoted(c.world.assets().models.info(selected->id)->name);

    const float width = ImGui::GetContentRegionAvail().x;
    if (ImGui::Button("Make unique for this model", {width, 0})) {
        const Creation copy = makeMaterialUnique(c.world, selected->id, material);
        c.act("Make material unique", copy.commands);
        c.state.tools.material = copy.id;
    }
    helpTooltip(("Gives " + modelName + " a copy of this material. Other models keep the original.").c_str());

    const std::optional<VoxelRef>& clicked = c.state.tools.clicked;
    if (!clicked || clicked->entity != c.state.selection || !isInside(*selected->model, clicked->cell)) return;
    const uint8_t slot = cellAt(*selected->model, uint32_t(clicked->cell.x), uint32_t(clicked->cell.y), uint32_t(clicked->cell.z));
    if (slot == 0 || selected->model->palette[slot] != material) return;
    if (ImGui::Button("Make unique for the clicked voxel", {width, 0})) {
        if (const std::optional<Creation> copy = makeMaterialUnique(c.world, selected->id, clicked->cell)) {
            c.act("Make material unique", copy->commands);
            c.state.tools.material = copy->id;
        } else c.notify("The palette of this model is full: it already uses 255 materials.", Notice::Fix::RemoveUnusedSlots, selected->id);
    }
    helpTooltip("Gives the outlined voxel a copy of this material. Use Paint to give it to more voxels.");
}

} // namespace

void drawMaterialsPanel(const PanelContext& c) {
    if (!ImGui::Begin(kMaterialsWindow)) return ImGui::End();
    if (ImGui::Button("New material")) createMaterial(c);
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    helpTooltip("Click a material to use it with Place and Paint. A change is seen on every voxel that uses the material, "
                "in all models. Right-click for more.");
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

} // namespace vx::editor
