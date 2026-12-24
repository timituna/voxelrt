// Every group with linked copies, and those that were saved here (design v2.5 5.2).
#include "editor/asset_list.h"

#include <format>

namespace vx::editor {
namespace {

std::string usesText(std::size_t uses) {
    return uses == 0 ? "not used" : std::format("{} {}", uses, uses == 1 ? "copy" : "copies");
}

void selectCopies(const PanelContext& c, Uuid definition) { // those on this level
    whenSettled(c, [definition](const PanelContext& now) {
        Selection copies;
        for (const Uuid member : membersOf(now.world, now.level()))
            if (const GroupRef* ref = now.world.registry().try_get<GroupRef>(now.world.find(member)); ref && ref->definition == definition) copies.entities.push_back(member);
        if (copies.empty()) now.notify("There is no copy on this level.");
        now.state.tools.active = Tool::Select;
        select(now, std::move(copies));
    });
}

void drawList(const PanelContext& c, const std::vector<Blueprint>& all) {
    AssetList list(c, "blueprints");
    const Uuid selected = selectedGroup(c);
    const GroupRef* current = selected.isNull() ? nullptr : c.world.registry().try_get<GroupRef>(c.world.find(selected));
    for (const Blueprint& blueprint : all) {
        const VoxelVolume* voxels = c.world.volume(blueprint.id);
        const MaterialAsset* material = nullptr; // the one that most of its voxels have
        uint64_t most = 0;
        if (voxels)
            for (const auto& [number, count] : voxels->usage)
                if (count > most) {
                    most = count;
                    material = c.world.material(number);
                }
        const glm::vec3 swatch = material ? material->albedo : glm::vec3(0.1f);
        const std::string details = blueprint.isMissing ? "file missing" : usesText(blueprint.uses) + (blueprint.isSaved ? ", saved" : "");
        if (list.row({.id = blueprint.id, .name = blueprint.name, .details = details, .current = current && current->definition == blueprint.id, .swatch = &swatch}))
            selectCopies(c, blueprint.id);
        if (c.state.assetRename.id != blueprint.id && ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload(kBlueprintDrag, &blueprint.id, sizeof(blueprint.id));
            ImGui::TextUnformatted(blueprint.name.c_str());
            ImGui::EndDragDropSource();
        }
        if (list.beginMenu()) {
            if (ImGui::MenuItem("Select copies")) selectCopies(c, blueprint.id);
            if (ImGui::MenuItem("Rename")) list.startRename(blueprint.id, blueprint.name);
            if (ImGui::MenuItem("Keep when no copy is left", nullptr, blueprint.isSaved))
                c.act(blueprint.isSaved ? "Remove blueprint" : "Save blueprint", {SaveBlueprint{blueprint.id, !blueprint.isSaved}});
            ImGui::Separator();
            if (ImGui::MenuItem(blueprint.uses > 0 ? "Delete..." : "Delete")) {
                if (blueprint.uses == 0) c.act("Delete blueprint " + quoted(blueprint.name), deleteBlueprint(c.world, blueprint.id, true));
                else {
                    c.state.blueprintToDelete = blueprint.id;
                    c.state.openDeleteBlueprint = true;
                }
            }
            ImGui::EndPopup();
        }
        list.endRow();
    }
}

} // namespace

void drawBlueprintsPanel(const PanelContext& c) {
    if (!ImGui::Begin(kBlueprintsWindow)) return ImGui::End();
    if (c.isPlaying()) {
        ImGui::TextDisabled("Stop the game to use blueprints.");
        return ImGui::End();
    }
    const Uuid group = selectedGroup(c);
    const GroupRef* ref = group.isNull() ? nullptr : c.world.registry().try_get<GroupRef>(c.world.find(group));
    const GroupDefinition* definition = ref ? c.world.assets().groups.get(ref->definition) : nullptr;
    ImGui::BeginDisabled(!definition || definition->savedAsBlueprint);
    if (ImGui::Button("Save selected group")) c.act("Save blueprint", {SaveBlueprint{ref->definition, true}});
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    helpTooltip("Drag an entry into the image to place a linked copy: all copies share their contents, so a change to one of them is a "
                "change to all.\n\nThe list has every group with linked copies, and those that you save here. Saved ones stay in "
                "the project even when no copy is left. A click selects the copies, right-click for more.");
    const std::vector<Blueprint> all = blueprints(c.world);
    if (all.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Nothing here yet. Select a group and press Ctrl+Shift+D for a linked copy of it, or save it here to use it later.");
        ImGui::PopTextWrapPos();
    }
    if (ImGui::BeginChild("list")) drawList(c, all);
    ImGui::EndChild();
    ImGui::End();
}

void drawDeleteBlueprintDialog(const PanelContext& c) {
    if (!beginDialog("Delete blueprint", c.state.openDeleteBlueprint)) return;
    const Uuid id = c.state.blueprintToDelete;
    const AssetInfo* info = c.world.assets().groups.info(id);
    const std::size_t uses = info ? groupsUsing(c.world, id).size() : 0;
    if (uses == 0) {
        ImGui::CloseCurrentPopup();
        return ImGui::EndPopup();
    }
    ImGui::Text("%s has %s.", quoted(info->name).c_str(), usesText(uses).c_str());
    ImGui::TextUnformatted(uses == 1 ? "Delete that as well, or keep it as a group of its own?" : "Delete them as well, or keep each of them as a group of its own?");
    ImGui::Spacing();
    const auto finish = [&](bool deleteCopies) {
        whenSettled(c, [id, deleteCopies, name = info->name](const PanelContext& now) {
            now.act("Delete blueprint " + quoted(name), deleteBlueprint(now.world, id, deleteCopies));
        });
        ImGui::CloseCurrentPopup();
    };
    if (ImGui::Button(uses == 1 ? "Delete the copy" : "Delete the copies")) finish(true);
    ImGui::SameLine();
    ImGui::BeginDisabled(info->missing); // there is nothing that could be kept
    if (ImGui::Button(uses == 1 ? "Keep it" : "Make them independent")) finish(false);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || escapePressed()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

} // namespace vx::editor
