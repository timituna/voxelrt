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

void drawList(const PanelContext& c) {
    AssetList list(c, "materials");
    std::map<MaterialNumber, uint64_t> voxels;
    const auto count = [&](const VoxelVolume& volume) {
        for (const auto& [number, cells] : volume.usage) voxels[number] += cells;
    };
    count(c.world.looseVoxels());
    for (const Uuid definition : definitionsInUse(c.world))
        if (const VoxelVolume* volume = c.world.volume(definition)) count(*volume);

    MaterialNumber& active = c.state.tools.material;
    c.world.assets().materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo& info, const MaterialAsset& material) {
        const MaterialNumber number = info.number;
        const uint64_t uses = voxels.contains(number) ? voxels[number] : 0;
        const std::string details = uses == 0 ? "" : std::format("{} {}", uses, uses == 1 ? "voxel" : "voxels");
        if (list.row({.id = info.id, .name = info.name, .details = details, .current = active == number, .swatch = &material.albedo})) active = number;
        if (!c.isPlaying() && list.beginMenu()) {
            active = number;
            if (ImGui::MenuItem("Duplicate")) {
                const Plan copy = duplicateMaterial(c.world, number);
                if (c.act("Duplicate " + quoted(info.name), copy)) c.state.newMaterial = copy.material;
            }
            if (ImGui::MenuItem("Rename")) list.startRename(info.id, info.name);
            ImGui::Separator();
            if (ImGui::MenuItem("Delete", nullptr, false, number != kDefaultNumber)) {
                if (uses == 0) whenSettled(c, [number, name = info.name](const PanelContext& now) { now.act("Delete " + quoted(name), deleteMaterial(now.world, number)); });
                else {
                    c.state.materialToDelete = number;
                    c.state.openDeleteMaterial = true;
                }
            }
            ImGui::EndPopup();
        }
        list.endRow();
    });
}

// Only offered where it makes a difference (design v2.5 6.2).
void drawMakeUnique(const PanelContext& c, MaterialNumber material) {
    const Selection& selected = c.state.selection;
    const Level level = c.level();
    const Uuid group = !selected.cells.empty() ? Uuid{} : selected.empty() ? level.group : selectedGroup(c);
    const GroupRef* ref = group.isNull() ? nullptr : c.world.registry().try_get<GroupRef>(c.world.find(group));
    const VoxelVolume* volume = !selected.cells.empty() ? &c.state.shown : ref ? c.world.volume(ref->definition) : nullptr;
    if (!volume || !volume->usage.contains(material)) return;
    const uint64_t count = selected.cells.empty() ? 0 : countVoxels(c.state.shown);
    const char* text = count == 0 ? "Make unique for this group" : count == 1 ? "Make unique for this voxel" : "Make unique for the selected voxels";
    if (ImGui::Button(text, {-FLT_MIN, 0})) {
        whenSettled(c, [owner = ref ? ref->definition : level.owner, material, isCells = !selected.cells.empty()](const PanelContext& now) {
            const Plan plan = makeMaterialUnique(now.world, owner, material, isCells ? &now.state.selection.cells : nullptr);
            if (now.act("Make material unique", plan)) now.state.newMaterial = plan.material;
        });
    }
    helpTooltip("Gives them a copy of this material. All other voxels keep the original.");
}

} // namespace

void drawMaterialsPanel(const PanelContext& c) {
    if (!ImGui::Begin(kMaterialsWindow)) return ImGui::End();
    drawPlayNotice(c);
    ImGui::BeginDisabled(c.isPlaying());
    if (ImGui::Button("New material")) {
        const Plan plan = newMaterial(c.world);
        if (c.act("Create material", plan)) c.state.newMaterial = plan.material;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    helpTooltip("Click a material to use it with Place, Paint and Box fill. A change is seen on every voxel that has the "
                "material. Right-click for more.");
    const float editorHeight = ImGui::GetFrameHeightWithSpacing() * 10.5f;
    const float listHeight = std::max(ImGui::GetFrameHeightWithSpacing() * 4.0f, ImGui::GetContentRegionAvail().y - editorHeight);
    if (ImGui::BeginChild("list", {0.0f, listHeight}, ImGuiChildFlags_Borders)) drawList(c);
    ImGui::EndChild();

    const MaterialNumber number = c.world.material(c.state.tools.material) ? c.state.tools.material : kDefaultNumber;
    const Uuid id = c.world.materialId(number);
    MaterialAsset material = *c.world.material(number);
    const std::string& name = c.world.assets().materials.info(id)->name;
    ImGui::SeparatorText(name.c_str());
    ImGui::PushID(toString(id).c_str());
    FieldEditor fields;
    fields.help = &kHelp;
    if (c.isPlaying()) fields.held = &c.state.held;
    VisibleFields visible{fields, material.transmission > 0.0f};
    visit(material, visible);
    if (fields.changed) c.change("Change material " + quoted(name), {SetMaterial{id, material}});
    if (material.metallic > 0.5f && !c.frame.settings.render.reflections)
        warningText("Metals look dark while reflections are off (Settings tab).");
    if (!c.isPlaying()) drawMakeUnique(c, number);
    ImGui::PopID();
    ImGui::End();
}

void drawDeleteMaterialDialog(const PanelContext& c) {
    if (!beginDialog("Delete material", c.state.openDeleteMaterial)) return;
    const MaterialNumber number = c.state.materialToDelete;
    const Uuid id = c.world.materialId(number);
    const AssetInfo* info = c.world.assets().materials.info(id);
    if (!info) {
        ImGui::CloseCurrentPopup();
        return ImGui::EndPopup();
    }
    ImGui::Text("Some voxels have the material %s.", quoted(info->name).c_str());
    ImGui::TextUnformatted("They will get the Default material instead.");
    ImGui::Spacing();
    if (ImGui::Button("Delete")) {
        whenSettled(c, [number, title = info->name](const PanelContext& now) { now.act("Delete " + quoted(title), deleteMaterial(now.world, number)); });
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || escapePressed()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

} // namespace vx::editor
