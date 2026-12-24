// The running scene without scripts, window or GPU (design v3 3 to 9).
#include "play_stage.h"

using namespace vx;
using namespace vxtest;

VX_TEST("play.objects_are_moved_with_the_group_they_are_in") {
    World world;
    const Uuid inner = addDefinition(world, solidBox({2, 2, 2})), outer = addDefinition(world, solidBox({4, 4, 4}));
    addGroup(world, inner, {0, 10, 0}, outer);
    const Uuid lamp = addEntity(world, "lamp", {Transform{{5, 0, 0}, {1, 0, 0, 0}}, PointLight{}}, outer);
    const Uuid group = addGroup(world, outer, {100, 0, 0});
    updateDerived(world);
    play::PlayWorld play(world);
    const Entity outside = play.find(group), light = play.find(combine(group, lamp));
    CHECK(play.parentOf(light) == outside && play.childrenOf(outside).size() == 2 && play.childrenOf(entt::null) == std::vector{outside});
    CHECK(play.findByName("lamp") == light && play.findByName("lamp", light) == entt::null);
    play.setLocalPose(outside, {{100, 0, 0}, glm::angleAxis(glm::radians(90.0f), glm::vec3(0, 1, 0))});
    CHECK(glm::distance(glm::vec3(play.pose(light)[3]), glm::vec3(100, 0, -5)) < 1e-4f); // at once
    play.setPose(light, glm::mat4(1.0f));
    CHECK(glm::length(glm::vec3(play.pose(light)[3])) < 1e-4f);
    play.updateDerived();
    CHECK(glm::length(glm::vec3(play.registry().get<WorldTransform>(light).worldFromLocal[3])) < 1e-4f);
    CHECK(world.registry().get<Transform>(world.find(combine(group, lamp))).position == glm::vec3(5, 0, 0));
}

VX_TEST("play.created_objects_are_removed_with_everything_in_them") {
    World world;
    const Uuid inner = addDefinition(world, solidBox({2, 2, 2}), "inner"), outer = addDefinition(world, solidBox({40, 4, 4}), "outer");
    addGroup(world, inner, {0, 10, 0}, outer);
    addEntity(world, "lamp", {Transform{}, PointLight{}}, inner);
    mustApply(world, SaveBlueprint{outer, true});
    updateDerived(world);
    const WorldState before = capture(world);
    play::PlayWorld play(world);
    CHECK(play.blueprintNamed("outer") == outer && play.blueprintNamed("inner").isNull());
    std::vector<Entity> made;
    for (int i = 0; i < 10; ++i) made.push_back(play.create(outer, {glm::vec3(float(i) * 50.0f, 0, 0), {1, 0, 0, 0}}));
    play.updateDerived();
    CHECK(play.objectCount() == 30 && placedVolumes(play.world()).size() == 21 && play.world().tree().nodes.size() == 30);
    const std::size_t chunks = play.world().mixedChunks();
    const Uuid own = play.world().ownDefinition(made[3]); // it gets voxels of its own
    play.world().setChunk(own, {0, 0, 0}, {});
    CHECK(play.world().mixedChunks() > chunks);
    const Entity child = play.childrenOf(made[3])[0];
    play.remove(child); // and also the group it is in: it must be removed only once
    play.remove(made[3]);
    play.remove(made[3]);
    CHECK(play.removedOnes().size() == 3 && play.find(play.idOf(child)) == child);
    play.removeNow();
    play.updateDerived();
    CHECK(play.objectCount() == 27 && placedVolumes(play.world()).size() == 19 && play.world().mixedChunks() == chunks);
    CHECK(play.world().assets().groups.count() == 2);
    CHECK(capture(world) == before);
}

// In 0.5.1 both ended the program.
VX_TEST("play.too_many_objects_are_refused") {
    // A thousand times a thousand lamps, in a few definitions.
    World world;
    const Uuid some = addDefinition(world, {}, "some"), many = addDefinition(world, {}, "many"), most = addDefinition(world, {}, "most");
    for (int i = 0; i < 400; ++i) addEntity(world, "lamp", {Transform{}, PointLight{}}, some);
    for (int i = 0; i < 100; ++i) addGroup(world, some, {i, 0, 0}, many);
    for (int i = 0; i < 100; ++i) addGroup(world, many, {0, i, 0}, most);
    mustApply(world, SaveBlueprint{most, true});
    mustApply(world, SaveBlueprint{some, true});
    PlayStage stage;
    updateDerived(world);
    const play::PlayWorld play(world);
    CHECK(play.objectsIn(some) == 401 && play.objectsIn(many) == 1 + 100 * 401 && play.objectsIn(most) > SceneTree::kMaxNodes);

    // Scripts cannot make so many.
    const Uuid lamps = addDefinition(stage.world, {}, "some"), groups = addDefinition(stage.world, {}, "most");
    for (int i = 0; i < 400; ++i) addEntity(stage.world, "lamp", {Transform{}, PointLight{}}, lamps);
    for (int i = 0; i < 300; ++i) addGroup(stage.world, lamps, {i, 0, 0}, groups);
    for (const Uuid id : {lamps, groups}) mustApply(stage.world, SaveBlueprint{id, true});
    stage.limits.seconds = 60.0;
    stage.run("test", R"(
        function start(self)
            local ok, why = pcall(scene.create, "most", vec3(0, 0, 0))
            assert(not ok and why:find("more than 100000 objects", 1, true), tostring(why))
            assert(scene.create("some", vec3(0, 0, 0)))
            print("done")
        end)");
    stage.start();
    stage.step(2);
    stage.checkNoErrors();
    CHECK(stage.printed() == "done" && stage.play->objectCount() == 402);

    // A scene that has them already cannot be played, but it can still be edited.
    for (int i = 0; i < 5; ++i) addGroup(world, many, {0, 0, i});
    updateDerived(world);
    CHECK(world.tree().isCut);
    CHECK(throws<std::runtime_error>([&] { play::PlayWorld tooMany(world); }));
}
