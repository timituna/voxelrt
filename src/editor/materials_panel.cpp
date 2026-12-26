// The project's materials and the editor for the active one (design v2 4.2, E11).
#include "core/reflect.h"
#include "core/voxel_ops.h"
#include "editor/asset_list.h"

#include <algorithm>
#include <format>
#include <utility>

namespace vx::editor {
namespace {

const std::map<std::string, std::string, std::less<>> kHelp{
    {"albedo", "The colour of the surface."},
    {"roughness", "0 = polished, 1 = matt."},
    {"metallic", "0 = plastic, wood, stone and so on; 1 = metal. Metals look dark while reflections are off."},
    {"transmission", "0 = opaque, 1 = clear as glass. The light that passes through takes the colour of the material."},
    {"tintDistance", "After how many voxels the light has taken the full colour. Small = deeply coloured, large = almost clear."},
    {"layout", "Which sides of a voxel have an image of their own."},
    {"imageSize", "How many voxels one repetition covers: 1 puts the whole image on every voxel, 16 spreads it over 16 voxels."},
    {"filter", "How the image looks from near: with sharp pixels, or smooth."},
    {"emission", "How strongly the voxels glow. In the Path traced mode they light what is around them. In the Fast mode they only look bright: add a point light for that."},
    {"lightsSurroundings", "In the Path traced mode the voxels light what is around them. Off: they only look bright."},
    {"bending", "How much light bends where it enters: water 1.33, glass 1.5, diamond 2.4. At 1 it goes straight on. Only in the Path traced mode."},
    {"frosting", "0 = clear, 1 = like milk glass: what is behind it is blurred. Only in the Path traced mode."},
    {"flipBumps", "Normal maps exist in two kinds. Turn this on if relief looks pressed in where it should stand out (made for DirectX)."},
    {"castsCaustics", "Its surface may gather light into bright patterns, as on the ground of a pool, if the graphics settings show them."},
};

const char* sideLabel(TextureLayout layout, Side side) {
    if (layout == TextureLayout::AllSides) return "Image";
    if (layout == TextureLayout::TopSidesBottom && side != Side::Top && side != Side::Bottom) return "Sides";
    constexpr const char* kNames[kSides] = {"East", "West", "Top", "Bottom", "South", "North"};
    return kNames[std::size_t(side)];
}
const char* sideHelp(TextureLayout layout, Side side) {
    if (layout == TextureLayout::AllSides) return "The colour above tints it; white leaves it as it is. Its transparency is ignored.";
    if (layout == TextureLayout::TopSidesBottom && side != Side::Top && side != Side::Bottom) return "Upright on all four walls.";
    constexpr const char* kHelps[kSides] = {"The side towards +X, right of north on the compass.", "The side towards -X, left of north on the compass.",
                                            "Its upper edge is in the north.", "Its upper edge is in the north.",
                                            "The side towards +Z, away from north on the compass.", "The side towards -Z: N on the compass in the viewport."};
    return kHelps[std::size_t(side)];
}

std::string detailLabel(ImageKind kind, TextureLayout layout, Side side) {
    const char* const name = kind == ImageKind::Bumps ? "Bumps" : kind == ImageKind::Roughness ? "Roughness" : "Glow";
    return layout == TextureLayout::AllSides ? name : std::format("{}: {}", name, sideLabel(layout, side));
}
const char* kindHelp(ImageKind kind) {
    if (kind == ImageKind::Bumps) return "A normal map, mostly blue: light falls on it as if the surface had this relief.";
    if (kind == ImageKind::Roughness) return "White is as rough as the setting above, black is polished.";
    return "The parts that glow, in their colours. The strength is \"Emission\" above.";
}

// Those that mean something: the tint for transparent materials, and one image for every side that has its own.
struct VisibleFields {
    const PanelContext& c;
    FieldEditor& editor;
    Uuid id;
    MaterialAsset before;

    template <class... Args> void operator()(const char* name, Args&&... args) {
        const std::string_view field = name;
        const auto has = [&](ImageKind kind) { return std::ranges::any_of(imagesOf(before, kind), [](Uuid image) { return !image.isNull(); }); };
        const bool hasImage = has(ImageKind::Colour) || has(ImageKind::Bumps) || has(ImageKind::Roughness) || has(ImageKind::Glow);
        const bool isForGlass = field == "tintDistance" || field == "bending" || field == "frosting" || field == "castsCaustics";
        if (isForGlass && before.transmission == 0.0f) return;
        if (field == "lightsSurroundings" && before.emission == 0.0f) return;
        if ((field == "imageSize" || field == "filter") && !hasImage) return;
        if (field == "flipBumps" && (!c.state.showsDetail || !has(ImageKind::Bumps))) return;
        editor(name, std::forward<Args>(args)...);
    }
    void operator()(const char* name, Uuid& image, ImageRef) {
        const std::string_view field = name;
        if (field == "bumpsTop") { // the first of those that few materials have
            ImGui::SetNextItemOpen(c.state.showsDetail);
            c.state.showsDetail = ImGui::CollapsingHeader("Bumps, roughness and glow images");
        }
        constexpr std::pair<std::string_view, ImageKind> kKinds[]{{"image", ImageKind::Colour}, {"bumps", ImageKind::Bumps}, {"roughness", ImageKind::Roughness}, {"glow", ImageKind::Glow}};
        const auto& [prefix, kind] = *std::ranges::find_if(kKinds, [&](const auto& k) { return field.starts_with(k.first); });
        const Side side = sideOf(field.substr(prefix.size()));
        if (imageSide(before.layout, side) != side || (kind != ImageKind::Colour && !c.state.showsDetail)) return;
        rowLabel(kind == ImageKind::Colour ? sideLabel(before.layout, side) : detailLabel(kind, before.layout, side).c_str());
        editor.changed |= chooseImage(c, name, image, "None", {c.state.image.path, id, side, kind});
        helpTooltip(kind == ImageKind::Colour ? sideHelp(before.layout, side) : kindHelp(kind));
    }

private:
    static Side sideOf(std::string_view name) {
        constexpr std::string_view kNames[kSides] = {"East", "West", "Top", "Bottom", "South", "North"};
        return Side(std::ranges::find(kNames, name) - std::begin(kNames));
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

bool chooseImage(const PanelContext& c, const char* name, Uuid& image, const char* nothing, const ImageChoice& target) {
    const auto& images = c.world.assets().images;
    const AssetInfo* const current = images.info(image);
    const std::string shown = !current ? nothing : current->missing ? current->name + " (missing)" : current->name;
    if (!ImGui::BeginCombo(std::format("##{}", name).c_str(), shown.c_str())) return false;
    bool changed = false;
    const auto offer = [&](Uuid id, const char* text) {
        ImGui::PushID(toString(id).c_str());
        if (ImGui::Selectable(text, image == id) && image != id) {
            image = id;
            changed = true;
        }
        ImGui::PopID();
    };
    offer({}, nothing);
    images.forEach([&](AssetHandle<ImageAsset>, const AssetInfo& info, const ImageAsset&) { offer(info.id, info.name.c_str()); });
    ImGui::Separator();
    ImGui::BeginDisabled(c.isPlaying());
    if (ImGui::Selectable("Add an image...")) {
        c.state.image = target;
        c.state.openImage = true;
    }
    ImGui::EndDisabled();
    ImGui::EndCombo();
    return changed;
}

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
    const MaterialAsset& shown = *c.world.material(c.world.material(c.state.tools.material) ? c.state.tools.material : kDefaultNumber);
    const TextureLayout layout = shown.layout;
    const float extra = (shown.transmission > 0.0f ? 3.0f : 0.0f) + (shown.emission > 0.0f ? 1.0f : 0.0f);
    const float sides = layout == TextureLayout::AllSides ? 1.0f : layout == TextureLayout::TopSidesBottom ? 3.0f : 6.0f;
    const float rows = extra + 14.5f + sides + (c.state.showsDetail ? 3.0f * sides + 1.0f : 0.0f);
    const float editorHeight = ImGui::GetFrameHeightWithSpacing() * rows;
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
    const TextureLayout before = material.layout;
    VisibleFields visible{c, fields, id, material};
    visit(material, visible);
    if (material.layout != before) material = withLayout(std::exchange(visible.before, material), material.layout);
    if (fields.changed) c.change("Change material " + quoted(name), {SetMaterial{id, material}});
    if (material.metallic > 0.5f && !c.frame.settings.render().reflections)
        warningText("Metals look dark while reflections are off (Settings tab).");
    if (const std::string text = memoryWarning(c.frame); !text.empty()) warningText(text.c_str()); // here images are added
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
