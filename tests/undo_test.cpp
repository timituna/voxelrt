// The undo history (design v2 5.2).
#include "world_state.h"

using namespace vx;
using namespace vxtest;

namespace {

struct Fixture {
    World world;
    UndoStack history;
    Uuid group = addDefinition(world);
    Uuid entity = addEntity(world, "thing", {Transform{}});

    void perform(Edit edit) {
        const std::string error = history.perform(world, edit);
        CHECK_MSG(error.empty(), "{}", error);
    }
    void move(float x, uint64_t gesture) {
        perform({"Move", {SetComponent{entity, Transform{{x, 0, 0}, {1, 0, 0, 0}}}}, gesture, true});
    }
};

} // namespace

VX_TEST("undo.random_sessions_go_back_and_forth") {
    for (const uint32_t seed : {11u, 12u, 13u}) {
        Fixture f;
        RandomCommands commands(f.world, seed);
        std::vector<WorldState> states{capture(f.world)};
        std::mt19937 rng(seed);
        while (states.size() < 120) {
            Edit edit{"step", {}, 0, true};
            for (uint32_t i = 0; i <= rng() % 3; ++i) edit.commands.push_back(commands.next());
            const bool ok = f.history.perform(f.world, edit).empty();
            const WorldState now = capture(f.world);
            if (ok) states.push_back(now);
            else CHECK(now == states.back()); // all or nothing
        }
        for (std::size_t i = states.size() - 1; i-- > 0;) {
            f.history.undo(f.world);
            CHECK_MSG(capture(f.world) == states[i], "undo to step {} of seed {}", i, seed);
        }
        CHECK(!f.history.canUndo());
        for (std::size_t i = 1; i < states.size(); ++i) {
            f.history.redo(f.world);
            CHECK_MSG(capture(f.world) == states[i], "redo to step {} of seed {}", i, seed);
        }
        CHECK(!f.history.canRedo());
    }
}

VX_TEST("undo.a_gesture_is_one_step") {
    Fixture f;
    const WorldState start = capture(f.world);
    for (int i = 1; i <= 100; ++i) f.move(float(i), 7);
    CHECK(f.history.stepCount() == 1);
    const std::size_t bytes = f.history.memoryUsed();
    for (int i = 1; i <= 100; ++i) f.move(float(i), 7);
    CHECK(f.history.memoryUsed() == bytes); // only the first old value is kept
    f.move(5, 8); // another drag
    f.move(6, 0); // no drag
    f.move(7, 0);
    CHECK(f.history.stepCount() == 4);
    for (int i = 0; i < 4; ++i) f.history.undo(f.world);
    CHECK(capture(f.world) == start);

    // A stroke: many voxel edits, some over the same cells. The old contents of a chunk are kept once.
    std::size_t before = 0;
    for (int i = 0; i < 300; ++i) {
        const Uuid owner = i % 2 ? f.group : Uuid{};
        f.perform({"Paint", {voxelEdit(f.world, owner, std::vector{runAt({i / 2, (i / 7) % 40, 0}, i % 3 ? 1u : 0u, 5)}), SetVoxelSize{0.1f + float(i)}}, 9, true});
        if (i == 150) before = f.history.memoryUsed();
    }
    CHECK(f.history.stepCount() == 1 && f.history.undoName() == "Paint" && f.history.memoryUsed() < before + 2000);
    const WorldState painted = capture(f.world);
    f.history.undo(f.world);
    CHECK(capture(f.world) == start);
    f.history.redo(f.world);
    CHECK(capture(f.world) == painted);
    f.history.undo(f.world);

    // After an undo the same gesture must not continue the old step.
    f.move(1, 10);
    f.history.undo(f.world);
    f.move(2, 10);
    CHECK(f.history.stepCount() == 1);
    f.history.undo(f.world);
    CHECK(capture(f.world) == start);
}

VX_TEST("undo.new_edits_drop_the_redo_steps") {
    Fixture f;
    f.move(1, 0);
    f.move(2, 0);
    f.history.undo(f.world);
    CHECK(f.history.canRedo());
    f.perform({"Rename", {RenameAsset{f.group, "x"}}, 0, true});
    CHECK(!f.history.canRedo() && f.history.stepCount() == 2 && f.history.undoName() == "Rename");
}

VX_TEST("undo.camera_moves_are_not_steps") {
    Fixture f;
    f.move(1, 0);
    f.history.undo(f.world);
    f.perform({"Move camera", {SetComponent{f.entity, Transform{{9, 9, 9}, {1, 0, 0, 0}}}}, 0, false});
    CHECK(f.history.canRedo() && !f.history.canUndo()); // looking around does not cost the redo steps
    CHECK(!f.history.hasUnsavedChanges());
}

VX_TEST("undo.rejected_edits_leave_no_trace") {
    Fixture f;
    const WorldState start = capture(f.world);
    const std::string error = f.history.perform(
        f.world, {"Bad", {RenameAsset{f.group, "changed"}, voxelEdit(f.world, f.group, std::vector{runAt({0, 0, 0}, 1)}), DestroyEntity{generateUuid()}}, 0, true});
    CHECK(!error.empty() && capture(f.world) == start && f.history.stepCount() == 0 && !f.history.hasUnsavedChanges());
}

VX_TEST("undo.knows_whether_there_are_unsaved_changes") {
    Fixture f;
    CHECK(!f.history.hasUnsavedChanges());
    f.move(1, 1);
    CHECK(f.history.hasUnsavedChanges());
    f.history.undo(f.world);
    CHECK(!f.history.hasUnsavedChanges()); // back at the saved state
    f.history.redo(f.world);
    f.history.markSaved();
    CHECK(!f.history.hasUnsavedChanges());
    f.move(2, 5);
    f.history.undo(f.world);
    CHECK(!f.history.hasUnsavedChanges());
    f.move(3, 6);
    f.history.markSaved();
    f.move(4, 6); // the same drag goes on after saving
    CHECK(f.history.stepCount() == 2 && f.history.hasUnsavedChanges());
    f.history.undo(f.world); // to before the drag, which is not what was saved
    CHECK(f.history.hasUnsavedChanges());
    f.history.markSaved();
    f.history.markUnsaved();
    CHECK(f.history.hasUnsavedChanges());
}

VX_TEST("undo.memory_is_limited") {
    World world;
    for (int i = 0; i < 9; ++i) addMaterial(world, "m");
    UndoStack history(2'000'000);
    for (int step = 0; step < 100; ++step) {
        std::vector<VoxelRun> noise;
        for (int i = 0; i < 2000; ++i) noise.push_back(runAt({i % 64, i / 64, step % 64}, uint32_t(1 + (i + step) % 9)));
        CHECK(history.perform(world, {"Noise", {voxelEdit(world, {}, noise)}, 0, true}).empty());
        CHECK(history.memoryUsed() <= 2'000'000 || history.stepCount() == 1);
    }
    CHECK(history.stepCount() > 1 && history.stepCount() < 100);
    while (history.canUndo()) history.undo(world); // the steps that are left still work
    while (history.canRedo()) history.redo(world);
    CHECK(countVoxels(world.looseVoxels()) == 64u * 2000u);
}

VX_TEST("undo.deleted_groups_leave_the_memory") {
    World world;
    for (int i = 0; i < 9; ++i) addMaterial(world, "m");
    const auto noise = [](uint32_t seed) {
        VoxelVolume volume;
        std::vector<VoxelRun> runs;
        std::mt19937 rng(seed);
        for (int i = 0; i < 9000; ++i) runs.push_back(runAt({int(rng() % 64), int(rng() % 64), int(rng() % 64)}, uint32_t(1 + rng() % 9)));
        applyRuns(volume, runs);
        return volume;
    };
    const Uuid inner = addDefinition(world, noise(1)), outer = addDefinition(world, noise(2)), kept = addDefinition(world, noise(3));
    addGroup(world, inner, {}, outer);
    const Uuid first = addGroup(world, outer), second = addGroup(world, outer), other = addGroup(world, kept);
    mustApply(world, SaveBlueprint{kept, true});
    UndoStack history(1'000'000);
    const auto perform = [&](Command command) { CHECK(history.perform(world, {"Edit", {std::move(command)}, 0, true}).empty()); };
    const WorldState start = capture(world);

    perform(DestroyEntity{first}); // a linked copy is left
    CHECK(world.assets().groups.count() == 3 && world.mixedChunks() == 24);
    perform(DestroyEntity{second});
    CHECK(world.assets().groups.count() == 1 && world.mixedChunks() == 8); // the group inside went with it
    CHECK(history.memoryUsed() > 2 * 9000 && history.memoryUsed() < 200'000); // the history has them, compressed
    perform(DestroyEntity{other});
    CHECK(world.assets().groups.count() == 1); // a blueprint
    perform(SaveBlueprint{kept, false});
    CHECK(world.assets().groups.count() == 0 && world.mixedChunks() == 0);
    const WorldState empty = capture(world);
    for (int i = 0; i < 2; ++i) {
        while (history.canUndo()) history.undo(world);
        CHECK(capture(world) == start);
        while (history.canRedo()) history.redo(world);
        CHECK(capture(world) == empty);
    }

    // However many groups come and go, the memory limit of the history holds for all of it.
    for (uint32_t i = 0; i < 40; ++i) {
        const Uuid definition = generateUuid(), group = generateUuid();
        CHECK(history.perform(world, {"Add", {CreateDefinition{definition, "g", encodeVolume(noise(i)), {}}, CreateEntity{group, {Name{"g"}, GroupRef{definition}}}}, 0, true}).empty());
        perform(DestroyEntity{group});
        CHECK(world.assets().groups.count() == 0 && world.mixedChunks() == 0 && history.memoryUsed() <= 1'000'000);
    }
    while (history.canUndo()) history.undo(world);
    CHECK(definitionsInUse(world).size() == world.assets().groups.count());
}

VX_TEST("undo.edits_that_do_not_fit_on_the_gpu_are_refused") { // design v2.5 7.1
    Fixture f;
    f.history.setChunkLimit(3);
    const auto speck = [&](Uuid owner, int chunk, uint32_t material = 1) { return voxelEdit(f.world, owner, std::vector{runAt({chunk * 32, 0, 0}, material)}); };
    f.perform({"Draw", {speck({}, 0), speck({}, 1)}, 0, true});
    f.perform({"Draw", {speck(f.group, 0), speck(f.group, 1)}, 0, true}); // nothing shows this group, so it does not count
    f.perform({"Draw", {speck({}, 2)}, 0, true});
    const WorldState full = capture(f.world);
    CHECK(!f.history.perform(f.world, {"Draw", {speck({}, 3)}, 0, true}).empty() && capture(f.world) == full);
    CHECK(!f.history.perform(f.world, {"Place", {CreateEntity{generateUuid(), {Name{"g"}, GroupRef{f.group}}}, speck({}, 9)}, 0, true}).empty());
    CHECK(capture(f.world) == full);
    CellSet solid;
    solid.add(CellBox{{0, 64, 0}, {320, 96, 320}});
    VolumeDraft draft(&f.world.looseVoxels());
    draft.set(solid, 1);
    f.perform({"Fill", {EditVolume{{}, draft.changes()}}, 0, true}); // chunks of one material need no room
    f.perform({"Erase", {speck({}, 0, 0)}, 0, true});
    f.perform({"Draw", {speck({}, 3)}, 0, true});
}

// What copies of a group have is brought up to date later, so for a moment they still had the script.
VX_TEST("undo.adding_a_new_script_to_a_group") {
    World world;
    UndoStack history;
    const Uuid door = addDefinition(world, solidBox({2, 2, 2}), "Door"), script = generateUuid();
    const Uuid lamp = addEntity(world, "lamp", {Transform{}, PointLight{}}, door);
    addGroup(world, door);
    updateDerived(world);
    const Edit toGroup{"Add script", {CreateScript{script, "door.lua"}, SetComponent{door, Scripts{{{script, {}}}}, door}}, 0, true};
    const Edit toLamp{"Add script", {CreateScript{script, "door.lua"}, SetComponent{lamp, Scripts{{{script, {}}}}, door}}, 0, true};
    const WorldState before = capture(world);
    for (const Edit& edit : {toGroup, toLamp}) {
        CHECK(history.perform(world, edit).empty());
        updateDerived(world); // the frames in between
        const WorldState after = capture(world);
        for (int i = 0; i < 2; ++i) {
            history.undo(world);
            CHECK(capture(world) == before && !world.assets().scripts.find(script).isValid());
            updateDerived(world);
            history.redo(world);
            CHECK(capture(world) == after && world.assets().scripts.find(script).isValid());
            updateDerived(world);
        }
        history.undo(world);
        updateDerived(world);
    }
}
