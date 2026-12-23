// What is selected, which group is open, and the actions on that (ADR-0033).
#include "editor/panels.h"

#include <format>

namespace vx::editor {

Uuid home(const Editor::State& state) {
    return state.openGroup.isNull() ? kLooseVoxels : state.openGroup;
}

bool hasSelectedVoxels(const Editor::State& state) {
    return !state.tools.selected.cells.empty();
}

void selectVoxels(const PanelContext& c, Uuid entity, CellSet cells, bool keepEntity) {
    ToolState& tools = c.state.tools;
    if (!keepEntity) c.state.selection = {};
    if (cells.empty() && tools.selected.cells.empty()) return;
    tools.selected = {entity, std::move(cells), tools.selected.revision + 1};
    tools.modelRevision = 0;
}

void selectEntity(const PanelContext& c, Uuid entity, bool keepVoxels) {
    if (!keepVoxels) selectVoxels(c, {}, {});
    c.state.selection = entity;
    if (!keepVoxels && !entity.isNull() && !c.state.openGroup.isNull() && !isBelow(c.world, entity, c.state.openGroup)) c.state.openGroup = {};
}

void selectAll(const PanelContext& c) {
    const std::optional<PlacedVoxels> own = placedVoxels(c.world, home(c.state));
    if (!own || own->voxels->chunks.empty()) return;
    selectVoxels(c, own->entity, solidCells(*own->voxels, *solidBounds(*own->voxels)));
    if (!isSelecting(c.state.tools.active)) c.state.tools.active = Tool::Select;
}

void openGroup(const PanelContext& c, Uuid group) {
    selectEntity(c, {});
    c.state.openGroup = group == kLooseVoxels ? Uuid{} : group;
}

void leaveGroup(const PanelContext& c, bool completely) {
    const Uuid left = c.state.openGroup;
    openGroup(c, completely ? Uuid{} : parentOf(c.world, left));
    c.state.selection = left;
}

void refreshSelection(const PanelContext& c) {
    Editor::State& state = c.state;
    ToolState& tools = state.tools;
    if (c.world.find(state.selection) == entt::null) state.selection = {};
    if (c.world.find(state.openGroup) == entt::null) state.openGroup = {};
    if (tools.selected.cells.empty()) return;
    const std::optional<PlacedVoxels> placed = placedVoxels(c.world, tools.selected.entity);
    if (!placed) return selectVoxels(c, {}, {}, true);
    const uint64_t revision = c.world.assets().models.info(placed->model)->revision;
    if (revision == tools.modelRevision) return;
    CellSet still; // the voxels that are still there
    for (const VoxelRun& run : runsIn(*placed->voxels, tools.selected.cells)) still.add({run.x, run.y, run.z}, run.length);
    if (still != tools.selected.cells) selectVoxels(c, tools.selected.entity, std::move(still), true);
    tools.modelRevision = revision;
}

// ---- actions ------------------------------------------------------------------------------------

void deleteSelection(const PanelContext& c) {
    if (hasSelectedVoxels(c.state)) {
        c.act("Delete voxels", eraseVoxels(c.world, c.state.tools.selected));
        return;
    }
    const Uuid selection = c.state.selection;
    const Entity entity = c.world.find(selection);
    if (entity == entt::null) return;
    if (selection == kLooseVoxels) return c.notify("The loose voxels cannot be deleted as a whole. Select some of them with the box, or hide them.");
    if (holdsActiveCamera(c.world, selection)) return c.notify("The active camera cannot be deleted. Make another camera active first.");
    c.act("Delete " + quoted(nameOf(c.world.registry(), entity)), deleteEntity(c.world, selection));
}

void duplicateSelection(const PanelContext& c, bool linked) {
    Plan plan;
    if (hasSelectedVoxels(c.state)) {
        plan = groupVoxels(c.world, c.state.tools.selected, true);
        if (c.act("Copy voxels", plan)) c.notify("The copy is a group of its own. Ungroup it (Ctrl+Shift+G) to merge it with what is around it.");
    } else {
        const Entity entity = c.world.find(c.state.selection);
        if (entity == entt::null) return;
        plan = duplicateEntity(c.world, c.state.selection, linked);
        c.act((linked ? "Duplicate linked " : "Duplicate ") + quoted(nameOf(c.world.registry(), entity)), plan);
    }
    if (!plan.problem.empty()) return;
    selectVoxels(c, {}, {});
    c.state.selection = plan.created;
    c.state.tools.active = Tool::Select; // the next thing anyone wants to do is to move it
}

bool isTargetGroup(const PanelContext& c) {
    const Uuid group = c.state.selection;
    const Entity entity = c.world.find(group);
    if (entity == entt::null || group == kLooseVoxels || group == c.state.tools.selected.entity) return false;
    return c.world.registry().all_of<Transform>(entity) && !c.world.registry().any_of<Camera, SunLight, PointLight>(entity);
}

void groupSelection(const PanelContext& c) {
    if (!hasSelectedVoxels(c.state)) return c.notify("Select some voxels first, for example with Box select. To put groups together, drag them onto each other in the Scene panel.");
    const VoxelSelection& voxels = c.state.tools.selected;
    if (isTargetGroup(c)) {
        const Uuid group = c.state.selection;
        if (!c.act("Add voxels to " + quoted(nameOf(c.world.registry(), c.world.find(group))), moveVoxels(c.world, voxels, group))) return;
        selectVoxels(c, {}, {}, true);
        return;
    }
    const Plan plan = groupVoxels(c.world, voxels);
    if (!c.act("Group voxels", plan)) return;
    selectVoxels(c, {}, {});
    c.state.selection = plan.created;
    c.state.tools.active = Tool::Select;
}

bool canUngroup(const PanelContext& c) {
    if (hasSelectedVoxels(c.state)) return c.state.tools.selected.entity != kLooseVoxels;
    const Uuid id = c.state.selection;
    const Entity entity = c.world.find(id);
    // Also an empty one: then only the entity goes.
    return entity != entt::null && id != kLooseVoxels && c.world.registry().all_of<Transform>(entity) &&
           (snapsToVoxels(c.world, id) || !c.world.registry().any_of<Camera, SunLight, PointLight>(entity));
}

void ungroupSelection(const PanelContext& c) {
    if (!canUngroup(c)) return;
    if (hasSelectedVoxels(c.state)) {
        const VoxelSelection& voxels = c.state.tools.selected;
        const Uuid above = parentOf(c.world, voxels.entity);
        if (c.act("Take voxels out of the group", moveVoxels(c.world, voxels, above.isNull() ? kLooseVoxels : above))) selectVoxels(c, {}, {});
        return;
    }
    const Uuid group = c.state.selection;
    if (!c.act("Ungroup " + quoted(nameOf(c.world.registry(), c.world.find(group))), ungroup(c.world, group))) return;
    if (c.state.openGroup == group) c.state.openGroup = parentOf(c.world, group);
    c.state.selection = {};
}

} // namespace vx::editor
