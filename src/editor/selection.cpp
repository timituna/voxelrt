// What is selected, which group is open, and the actions on that (design v2.5 3.2, 4 and 5).
#include "editor/panels.h"

#include "core/volume_draft.h"
#include "core/voxel_ops.h"

#include <algorithm>
#include <format>

namespace vx::editor {
namespace {

void showSelectedVoxels(const PanelContext& c) {
    Editor::State& state = c.state;
    if (state.isShownCurrent || state.floating) return;
    state.shown = copyOf(*c.level().voxels, state.selection.cells);
    // Far away from the numbers of the World, which counts from one.
    state.shown.revision = ++state.shownNumber;
    state.shown.identity = state.shownNumber | uint64_t(1) << 63;
    state.isShownCurrent = true;
}

std::string nameOfMove(const PanelContext& c) {
    const Selection& selection = c.state.selection;
    if (selection.entities.empty()) return "Move voxels";
    return selection.cells.empty() && selection.entities.size() == 1 ? "Move " + c.name(selection.entities[0]) : "Move selection";
}

std::string onlyName(const PanelContext& c, const Selection& selection) { // for the names of undo steps
    if (selection.entities.empty()) return "voxels";
    return selection.cells.empty() && selection.entities.size() == 1 ? c.name(selection.entities[0]) : "selection";
}

} // namespace

// ---- floating voxels ------------------------------------------------------------------------------

std::optional<Edit> landing(const World& world, const Editor::State& state) {
    const std::optional<Level> level = levelOf(world, state.openGroup);
    if (!state.floating || state.floating->isLanding || !level) return std::nullopt;
    VolumeDraft draft(level->voxels); // they replace what is there
    for (const VoxelRun& run : allRuns(state.shown)) draft.set(runAt(run.cell() + state.floating->offset, run.material, run.length));
    return Edit{state.floating->name, {EditVolume{level->owner, draft.changes()}}, state.floating->gesture, true};
}

bool putDown(const PanelContext& c) {
    if (!c.state.floating) return false;
    if (std::optional<Edit> edit = landing(c.world, c.state)) {
        c.out.edits.push_back(std::move(*edit));
        c.state.floating->isLanding = true;
    }
    return true;
}

void whenSettled(const PanelContext& c, std::function<void(const PanelContext&)> action) {
    if (putDown(c)) c.state.deferred = std::move(action);
    else action(c);
}

void refresh(const PanelContext& c) {
    Editor::State& state = c.state;
    ToolState& tools = state.tools;
    if (state.made) {
        Made made = *std::exchange(state.made, std::nullopt);
        state.openGroup = made.openGroup;
        select(c, std::move(made.selection));
    }
    if (c.isPlaying()) { // no levels: every object is one of its own, and scripts may remove any of them
        std::erase_if(state.selection.entities, [&](Uuid id) { return c.world.find(id) == entt::null; });
        return;
    }
    if (state.floating) {
        state.floating->isLifted = true;
        if (state.floating->isLanding) { // nobody objected: they are in the world again
            state.selection.cells = state.selection.cells.movedBy(state.floating->offset);
            state.floating.reset();
            state.isShownCurrent = false;
        }
    }
    if (!levelOf(c.world, state.openGroup)) { // it was undone or deleted
        state.openGroup = {};
        state.selection = {};
        state.floating.reset();
        state.isShownCurrent = false;
    }
    if (const MaterialNumber made = std::exchange(state.newMaterial, kAir); c.world.material(made)) tools.material = made;
    if (!c.world.material(tools.material)) tools.material = kDefaultNumber;

    const Level level = c.level();
    std::erase_if(state.selection.entities, [&](Uuid id) { return c.world.find(id) == entt::null || groupAround(c.world, id) != level.group || id == kLooseVoxels; });
    const std::pair now(level.voxels->identity, level.voxels->revision);
    if (now != state.seenVoxels && !state.floating && !state.selection.cells.empty()) {
        CellSet still; // the voxels that are still there
        for (const VoxelRun& run : runsIn(*level.voxels, state.selection.cells)) still.add(run.cell(), run.length);
        state.selection.cells = std::move(still);
        state.isShownCurrent = false;
    }
    state.seenVoxels = now;
    if (state.selection.empty()) tools.choosesGroup = false;
    if (state.deferred && !state.floating) std::exchange(state.deferred, nullptr)(c);
    showSelectedVoxels(c);
}

// ---- selecting ------------------------------------------------------------------------------------

void select(const PanelContext& c, Selection selection) {
    if (selection.cells != c.state.selection.cells) c.state.isShownCurrent = false;
    c.state.selection = std::move(selection);
    c.state.made.reset();
    c.state.tools.choosesGroup = false;
}

void selectMade(const PanelContext& c, Selection selection) {
    c.state.made = Made{c.state.openGroup, std::move(selection)};
}

Selection combined(const Selection& before, const Selection& now, Combine how) {
    if (how == Combine::Replace) return now;
    Selection all = before;
    if (how == Combine::Add) all.cells.add(now.cells);
    else all.cells.remove(now.cells);
    for (const Uuid entity : now.entities) {
        std::erase(all.entities, entity);
        if (how == Combine::Add) all.entities.push_back(entity);
    }
    return all;
}

Combine combineByKeys() {
    const ImGuiIO& io = ImGui::GetIO();
    return io.KeyAlt || io.KeyCtrl ? Combine::Remove : io.KeyShift ? Combine::Add : Combine::Replace;
}

void selectEntity(const PanelContext& outer, Uuid entity, Combine how) {
    whenSettled(outer, [entity, how](const PanelContext& c) {
        if (c.world.find(entity) == entt::null) return;
        if (c.isPlaying()) return select(c, {{}, {entity}});
        const Uuid around = groupAround(c.world, entity);
        if (around != c.state.openGroup) { // only what is on the level can be selected
            if (!levelOf(c.world, around)) return c.notify("Not possible: " + whyClosed(c.world, around) + ".");
            select(c, {});
            c.state.openGroup = around;
        }
        select(c, combined(c.state.selection, {{}, {entity}}, how));
    });
}

void deselect(const PanelContext& outer) {
    whenSettled(outer, [](const PanelContext& c) { select(c, {}); });
}

void selectAll(const PanelContext& outer) {
    whenSettled(outer, [](const PanelContext& c) {
        const Level level = c.level();
        Selection all;
        if (const std::optional<CellBox> box = solidBounds(*level.voxels)) all.cells = solidCells(*level.voxels, *box);
        if (!isSelecting(c.state.tools.active)) c.state.tools.active = Tool::Select;
        select(c, std::move(all));
    });
}

bool hasSelectedGroup(const PanelContext& c) {
    return std::any_of(c.state.selection.entities.begin(), c.state.selection.entities.end(), [&](Uuid id) { return isGroup(c.world, id); });
}

Uuid selectedGroup(const PanelContext& c) {
    const Selection& selection = c.state.selection;
    return selection.cells.empty() && selection.entities.size() == 1 && isGroup(c.world, selection.entities[0]) ? selection.entities[0] : Uuid{};
}

std::string describe(const PanelContext& c, std::size_t voxels, const std::vector<Uuid>& entities) {
    const entt::registry& registry = c.world.registry();
    std::size_t groups = 0, lights = 0, cameras = 0;
    for (const Uuid id : entities) {
        const Entity entity = c.world.find(id);
        if (entity == entt::null) continue;
        if (registry.all_of<GroupRef>(entity)) ++groups;
        else if (registry.any_of<PointLight, SpotLight, SunLight>(entity)) ++lights;
        else if (registry.all_of<Camera>(entity)) ++cameras;
    }
    std::string text;
    const auto add = [&](std::size_t count, const char* one, const char* many) {
        if (count > 0) text += std::format("{}{} {}", text.empty() ? "" : ", ", count, count == 1 ? one : many);
    };
    add(voxels, "voxel", "voxels");
    add(groups, "group", "groups");
    add(lights, "light", "lights");
    add(cameras, "camera", "cameras");
    add(entities.size() - groups - lights - cameras, "other", "others");
    return text.empty() ? "nothing" : text;
}
std::string describeSelection(const PanelContext& c) { // counting bits would take long for a whole landscape
    return describe(c, countVoxels(c.state.shown), c.state.selection.entities);
}

// ---- open groups ----------------------------------------------------------------------------------

void openGroup(const PanelContext& outer, Uuid group) {
    whenSettled(outer, [group](const PanelContext& c) {
        if (!levelOf(c.world, group)) return c.notify("Not possible: " + whyClosed(c.world, group) + ".");
        select(c, {});
        c.state.openGroup = group;
        c.state.showInTree = group;
    });
}

void leaveGroup(const PanelContext& outer) {
    whenSettled(outer, [](const PanelContext& c) {
        const Uuid left = c.state.openGroup;
        if (left.isNull()) return;
        select(c, {});
        c.state.openGroup = groupAround(c.world, left);
        select(c, {{}, {left}});
    });
}

// ---- actions --------------------------------------------------------------------------------------

void deleteSelected(const PanelContext& outer) {
    Editor::State& state = outer.state;
    if (state.selection.empty()) return;
    if (state.floating && !state.floating->isLanding) { // they never touch what they float over
        const Floating floating = *state.floating;
        const Plan plan = deleteSelection(outer.world, outer.level(), {{}, state.selection.entities});
        if (!plan.problem.empty()) return outer.notify("Not possible: " + plan.problem + ".");
        state.floating.reset();
        if (!plan.commands.empty()) outer.out.edits.push_back({floating.name, plan.commands, floating.gesture, true});
        return select(outer, {});
    }
    whenSettled(outer, [](const PanelContext& c) {
        const Selection& selection = c.state.selection;
        if (c.act("Delete " + onlyName(c, selection), deleteSelection(c.world, c.level(), selection))) select(c, {});
    });
}

void duplicateSelected(const PanelContext& outer, bool linked) {
    if (outer.state.selection.empty()) return;
    whenSettled(outer, [linked](const PanelContext& c) {
        Editor::State& state = c.state;
        const Selection& selection = state.selection;
        const Level level = c.level();
        Plan plan = duplicateEntities(c.world, level, selection, linked);
        if (!plan.problem.empty()) return c.notify("Not possible: " + plan.problem + ".");
        state.tools.active = Tool::Select; // the next thing anyone wants to do is to move it
        const std::string name = (linked && selection.cells.empty() ? "Duplicate linked " : "Duplicate ") + onlyName(c, selection);
        if (selection.cells.empty()) {
            c.act(name, std::move(plan.commands));
            return selectMade(c, std::move(plan.result));
        }
        showSelectedVoxels(c);
        state.floating = Floating{.offset = besideIt(c.world, level, selection), .gesture = ++state.gesture, .name = name, .isCopy = true, .hasStep = !plan.commands.empty()};
        if (!plan.commands.empty()) c.out.edits.push_back({name, std::move(plan.commands), state.floating->gesture, true});
        selectMade(c, {selection.cells, std::move(plan.result.entities)});
    });
}

void groupSelected(const PanelContext& outer) {
    if (outer.state.selection.empty()) return outer.notify("Select something first, for example with Box select.");
    whenSettled(outer, [](const PanelContext& c) {
        Plan plan = groupSelection(c.world, c.level(), c.state.selection);
        Selection result = std::move(plan.result);
        if (!c.act("Group " + onlyName(c, c.state.selection), std::move(plan))) return;
        selectMade(c, std::move(result));
        c.state.tools.active = Tool::Select;
    });
}

void addSelectedTo(const PanelContext& outer, Uuid group) {
    whenSettled(outer, [group](const PanelContext& c) {
        if (c.world.find(group) == entt::null) return;
        c.state.tools.choosesGroup = false;
        Plan plan = addToGroup(c.world, c.level(), c.state.selection, group);
        Selection result = std::move(plan.result);
        if (c.act("Add " + onlyName(c, c.state.selection) + " to " + c.name(group), std::move(plan))) selectMade(c, std::move(result));
    });
}

void takeOutSelected(const PanelContext& outer) {
    whenSettled(outer, [](const PanelContext& c) {
        Plan plan = takeOut(c.world, c.level(), c.state.selection);
        Selection result = std::move(plan.result);
        const Uuid around = groupAround(c.world, c.state.openGroup);
        if (!c.act("Take " + onlyName(c, c.state.selection) + " out of the group", std::move(plan))) return;
        c.state.made = Made{around, std::move(result)};
    });
}

void ungroupSelected(const PanelContext& outer) {
    if (!hasSelectedGroup(outer)) return;
    whenSettled(outer, [](const PanelContext& c) {
        const Selection& selection = c.state.selection;
        Plan plan = ungroup(c.world, c.level(), selection.entities);
        Selection result = std::move(plan.result);
        const Uuid only = selectedGroup(c);
        if (c.act("Ungroup " + (only.isNull() ? "groups" : c.name(only)), std::move(plan))) selectMade(c, std::move(result));
    });
}

void paintSelected(const PanelContext& outer) {
    whenSettled(outer, [](const PanelContext& c) {
        if (c.state.selection.cells.empty()) return;
        const Level level = c.level();
        c.act("Change material of voxels", {setCells(c.world, level.owner, c.state.selection.cells, c.state.tools.material)});
    });
}

void makeSelectedIndependent(const PanelContext& c) {
    c.act("Make independent", makeIndependent(c.world, c.state.selection.entities));
}

void undo(const PanelContext& c) {
    Editor::State& state = c.state;
    if (state.floating) { // copies that were never put down just disappear
        std::optional<Edit> edit = landing(c.world, state);
        const Floating floating = *std::exchange(state.floating, std::nullopt);
        state.isShownCurrent = false;
        if (floating.isCopy) state.selection.cells = {};
        if (!floating.hasStep) return;
        if (edit) c.out.edits.push_back(std::move(*edit)); // the step is completed first, so that redo repeats all of it
    }
    c.request(Request::Undo);
}

void moveSelected(const PanelContext& c, Move& move, glm::vec3 delta) {
    Editor::State& state = c.state;
    if (move.isWhole) {
        const glm::ivec3 whole = movementWithinWorld(move.box, glm::ivec3(glm::round(delta)));
        delta = glm::vec3(whole);
    }
    if (delta == move.delta || move.isRefused || (state.floating && state.floating->isLanding)) return;
    move.delta = delta;
    Edit edit{nameOfMove(c), {}, move.gesture, true};
    if (!state.selection.cells.empty()) {
        if (!state.floating) { // lift them
            showSelectedVoxels(c);
            const Level level = c.level();
            edit.commands.push_back(setCells(c.world, level.owner, state.selection.cells, kAir));
            state.floating = Floating{.offset = {}, .gesture = move.gesture, .name = edit.name, .hasStep = true};
        }
        state.floating->offset = move.offset + glm::ivec3(delta);
    }
    for (const auto& [id, start] : move.entities) {
        const Entity entity = c.world.find(id);
        if (entity == entt::null) continue;
        Transform moved = start;
        moved.position += delta;
        if (isGroup(c.world, id)) moved.position = glm::round(moved.position);
        const EntityKey key = keyOf(c.world.registry(), entity);
        edit.commands.push_back(SetComponent{key.id, moved, key.owner});
    }
    if (edit.commands.empty()) return; // only floating voxels
    if (state.floating) state.floating->hasStep = true;
    c.out.edits.push_back(std::move(edit));
}

} // namespace vx::editor
