// The world model: commands and their inverses, reflection, assets, copies of groups (design 5, design v2.5 6).
#include "world_state.h"

#include "core/bytes.h"
#include "core/cell_set.h"
#include "core/raycast.h"
#include "core/reflect.h"
#include "core/volume_draft.h"

#include <concepts>
#include <limits>
#include <set>
#include <tuple>

using namespace vx;
using namespace vxtest;

namespace {

// ---- compile-time visit() coverage: every AnyComponent alternative has visit() and a name --------
struct AnyFieldVisitor {
    template <class... Args> void operator()(const char*, Args&&...) {}
};
template <class T>
concept Reflected = requires(T& c, AnyFieldVisitor& v) {
    visit(c, v);
    { componentName<T>() } -> std::same_as<std::string_view>;
};
template <std::size_t... I> consteval bool allReflected(std::index_sequence<I...>) {
    return (Reflected<std::variant_alternative_t<I, AnyComponent>> && ...);
}
static_assert(allReflected(std::make_index_sequence<kComponentTypeCount>{}));
static_assert(componentIndex<Name>() == 0 && componentIndex<Environment>() == 8);

// apply, apply(inverse), apply(inverse of the inverse): the first must be undone exactly and the last
// must reproduce the edited state (that is redo).
void checkRoundTrip(World& world, const Command& command) {
    const WorldState before = capture(world);
    const ApplyResult forward = mustApply(world, command);
    const WorldState after = capture(world);
    CHECK(before != after);
    const ApplyResult back = mustApply(world, forward.inverse);
    CHECK(capture(world) == before);
    mustApply(world, back.inverse);
    CHECK(capture(world) == after);
}

template <class F> bool throwsInvalid(F&& f) {
    try {
        f();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

void checkRejected(World& world, const Command& command) {
    const WorldState before = capture(world);
    const ApplyResult result = world.apply(command);
    CHECK(!result.ok);
    CHECK(!result.error.empty());
    CHECK(capture(world) == before);
}

} // namespace

VX_TEST("core.uuid_text_round_trip") {
    for (int i = 0; i < 100; ++i) {
        const Uuid id = generateUuid();
        CHECK(!id.isNull());
        CHECK(parseUuid(toString(id)) == id);
    }
    CHECK(toString(Uuid{0x0123456789abcdefull, 0xfedcba9876543210ull}) == "01234567-89ab-cdef-fedc-ba9876543210");
    CHECK(!parseUuid("not-a-uuid"));
    CHECK(!parseUuid("01234567-89ab-cdef-fedc-ba987654321g"));

    const Uuid a = generateUuid(), b = generateUuid(); // ids of what is in copies of groups
    CHECK(combine(a, b) == combine(a, b) && combine(a, b) != combine(b, a) && combine(a, b) != a);
    CHECK(parseUuid(toString(combine(a, b))) == combine(a, b));
}

VX_TEST("core.asset_handles_are_generational") {
    AssetTable<GroupDefinition> assets;
    const Uuid id = generateUuid();
    const auto first = assets.create(GroupDefinition{}, {.id = id, .name = "first"});
    CHECK(assets.find(id) == first && assets.count() == 1);
    CHECK(throwsInvalid([&] { assets.create({}, {.id = id, .name = "twice"}); }));
    assets.destroy(first);
    CHECK(assets.get(first) == nullptr);
    CHECK(assets.info(first) == nullptr);
    CHECK(!assets.find(id).isValid());
    const auto second = assets.create(GroupDefinition{}, {.id = generateUuid(), .name = "second"});
    CHECK(second.index == first.index); // slot reused, old handle still stale
    CHECK(assets.get(first) == nullptr);
    CHECK(assets.get(second) != nullptr);
    CHECK(assets.get(AssetHandle<GroupDefinition>{}) == nullptr);
}

VX_TEST("core.create_destroy_round_trip") {
    World world;
    const Uuid definition = addDefinition(world);
    const std::vector<AnyComponent> all{Name{"everything"}, at({1, 2, 3}), Disabled{}, GroupRef{definition}, Camera{}, ActiveCamera{}, SunLight{}, PointLight{}, Environment{}};
    checkRejected(world, CreateEntity{generateUuid(), {Name{"lamp"}, GroupRef{definition}, SpotLight{}}}); // that belongs to the contents
    checkRoundTrip(world, CreateEntity{generateUuid(), {Name{"lamp"}, SpotLight{}, Scripts{}, Collision{}}});
    checkRoundTrip(world, CreateEntity{generateUuid(), {Name{"lamp"}, Transform{}, PointLight{}, GroupRef{definition}}});
    const Uuid everything = generateUuid();
    checkRoundTrip(world, CreateEntity{everything, all, {}, 0});
    CHECK(snapshot(world.registry(), world.find(everything)) == all && world.sceneEntities().front() == everything);
    checkRoundTrip(world, DestroyEntity{everything});

    // The same inside a definition, whatever the order of the components.
    const Uuid outer = addDefinition(world);
    addEntity(world, "first", {}, outer);
    const Uuid inner = generateUuid();
    checkRoundTrip(world, CreateEntity{inner, {PointLight{}, GroupRef{definition}, Name{"lamp"}, Transform{}}, outer, 0});
    CHECK(world.assets().groups.get(outer)->children.front().id == inner);
    CHECK(std::holds_alternative<Name>(world.assets().groups.get(outer)->children.front().components.front()));
    checkRoundTrip(world, DestroyEntity{inner, outer});
}

VX_TEST("core.set_remove_component_round_trip_for_every_type") {
    for (std::size_t type = 0; type < kComponentTypeCount; ++type) {
        World world;
        const Uuid used = addDefinition(world), container = addDefinition(world);
        AnyComponent value = defaultComponent(type);
        CHECK(value.index() == type);
        if (auto* name = std::get_if<Name>(&value)) name->value = "renamed";
        if (auto* ref = std::get_if<GroupRef>(&value)) ref->definition = used;
        for (const Uuid owner : {Uuid{}, container}) {
            const Uuid id = addEntity(world, "subject", {}, owner);
            const bool sceneOnly = type == componentIndex<ActiveCamera>() || type == componentIndex<Environment>() || type == componentIndex<Water>();
            if (sceneOnly && !owner.isNull()) {
                checkRejected(world, SetComponent{id, value, owner});
                continue;
            }
            checkRoundTrip(world, SetComponent{id, value, owner}); // add (or replace, for Name)
            if (type != componentIndex<Name>()) checkRoundTrip(world, RemoveComponent{id, type, owner});
        }
    }
    World world;
    const Uuid id = addEntity(world, "subject", {Transform{}});
    checkRoundTrip(world, SetComponent{id, at({5, 6, 7})}); // replace
}

VX_TEST("core.entities_have_an_order") {
    World world;
    const Uuid container = addDefinition(world);
    for (const Uuid owner : {Uuid{}, container}) {
        std::vector<Uuid> ids;
        for (int i = 0; i < 4; ++i) ids.push_back(addEntity(world, "x", {}, owner));
        const auto order = [&] {
            std::vector<Uuid> now;
            for (const EntityRecord& record : recordsOf(world, owner)) now.push_back(record.id);
            return now;
        };
        CHECK(order() == ids);
        checkRoundTrip(world, MoveEntity{ids[0], 2, owner});
        CHECK((order() == std::vector{ids[1], ids[2], ids[0], ids[3]}));
        checkRoundTrip(world, MoveEntity{ids[3], 0, owner});
        checkRoundTrip(world, MoveEntity{ids[3], kAtTheEnd, owner});
        CHECK((order() == std::vector{ids[1], ids[2], ids[0], ids[3]}));
        checkRoundTrip(world, DestroyEntity{ids[2], owner}); // and back in its place
        checkRejected(world, MoveEntity{generateUuid(), 0, owner});
    }
}

VX_TEST("core.active_camera_is_unique_and_moves") {
    World world;
    const Uuid a = addEntity(world, "a", {Camera{}, ActiveCamera{}});
    const Uuid b = addEntity(world, "b", {Camera{}});
    checkRoundTrip(world, SetComponent{b, ActiveCamera{}});
    CHECK(world.registry().view<const ActiveCamera>().size() == 1);
    CHECK(world.registry().all_of<ActiveCamera>(world.find(b)));
    CHECK(!world.registry().all_of<ActiveCamera>(world.find(a)));
    checkRejected(world, CreateEntity{generateUuid(), {Name{"c"}, ActiveCamera{}}});
}

VX_TEST("core.invalid_entity_commands_change_nothing") {
    World world;
    addEntity(world, "scene settings", {Environment{}});
    const Uuid id = addEntity(world, "thing", {Transform{}});
    const Uuid missing = generateUuid();
    const Uuid definition = addDefinition(world);
    const Uuid inner = addEntity(world, "inner", {Transform{}}, definition);
    const float nan = std::numeric_limits<float>::quiet_NaN();

    checkRejected(world, CreateEntity{{}, {Name{"null id"}}});
    checkRejected(world, CreateEntity{id, {Name{"duplicate id"}}});
    checkRejected(world, CreateEntity{inner, {Name{"duplicate id"}}, definition});
    checkRejected(world, CreateEntity{generateUuid(), {Name{"no such definition"}}, missing});
    checkRejected(world, CreateEntity{generateUuid(), {Transform{}}}); // no name
    checkRejected(world, CreateEntity{generateUuid(), {Name{"x"}, Name{"y"}}});
    checkRejected(world, CreateEntity{generateUuid(), {Name{"x"}, GroupRef{missing}}});
    checkRejected(world, CreateEntity{generateUuid(), {Name{"x"}, Environment{}}}); // second one
    checkRejected(world, DestroyEntity{missing});
    checkRejected(world, DestroyEntity{id, definition}); // of the scene
    checkRejected(world, DestroyEntity{inner});          // not of the scene
    checkRejected(world, SetComponent{missing, Transform{}});
    checkRejected(world, SetComponent{id, GroupRef{missing}});
    checkRejected(world, SetComponent{id, Transform{{nan, 0, 0}, {1, 0, 0, 0}}});
    checkRejected(world, SetComponent{id, Transform{{0, 0, 0}, {0, 0, 0, 0}}});
    checkRejected(world, SetComponent{inner, PointLight{{-1, 0, 0}, 1.0f, 1.0f}, definition});
    for (const Uuid owner : {Uuid{}, definition}) {
        const Uuid target = owner.isNull() ? id : inner;
        checkRejected(world, RemoveComponent{target, componentIndex<Name>(), owner});
        checkRejected(world, RemoveComponent{target, componentIndex<Camera>(), owner});
        checkRejected(world, RemoveComponent{target, kComponentTypeCount, owner});
    }

    // What is in a copy of a group belongs to the definition.
    const Uuid copy = addGroup(world, definition);
    updateDerived(world);
    const Uuid derived = combine(copy, inner);
    CHECK(world.find(derived) != entt::null);
    checkRejected(world, SetComponent{derived, Transform{}});
    checkRejected(world, RemoveComponent{derived, componentIndex<Transform>()});
    checkRejected(world, DestroyEntity{derived});
    checkRejected(world, MoveEntity{derived, 0});
}

// ---- voxels ----------------------------------------------------------------------------------------

namespace {
std::vector<VoxelRun> randomRuns(std::mt19937& rng, int count, uint32_t slots) { // on both sides of zero
    std::vector<VoxelRun> runs;
    for (int i = 0; i < count; ++i) {
        const glm::ivec3 cell(int(rng() % 90) - 50, int(rng() % 70) - 35, int(rng() % 100) - 40);
        runs.push_back(runAt(cell, uint32_t(rng() % slots), 1 + int(rng() % 40)));
    }
    return runs;
}
} // namespace

VX_TEST("core.edit_volume_round_trip") {
    World world;
    for (int i = 0; i < 9; ++i) addMaterial(world, "m");
    std::mt19937 rng(7);
    for (const Uuid owner : {Uuid{}, addDefinition(world)}) {
        checkRoundTrip(world, voxelEdit(world, owner, randomRuns(rng, 1000, 10)));
        checkRoundTrip(world, voxelEdit(world, owner, randomRuns(rng, 1000, 10)));
        checkRoundTrip(world, voxelEdit(world, owner, std::vector{runAt({-1, 2, 3}, 4), runAt({-1, 2, 3}, 0), runAt({-1, 2, 3}, 7)})); // one cell several times
        CHECK(cellAt(*world.volume(owner), {-1, 2, 3}) == 7);
        CHECK(voxelEdit(world, owner, std::vector{runAt({-1, 2, 3}, 7)}).chunks.empty()); // no change, nothing to do
    }

    // Anywhere in reach, and gone again without a trace.
    const Uuid far = addDefinition(world);
    checkRoundTrip(world, voxelEdit(world, far, std::vector{runAt(-kReach, 1), runAt({0, kReach.y - 1, kReach.z - 1}, 2, kReach.x)}));
    CHECK(world.volume(far)->chunks.size() == 1 + std::size_t(kReach.x) / 32);
    setVoxels(world, far, {runAt(-kReach, 0), runAt({0, kReach.y - 1, kReach.z - 1}, 0, kReach.x)});
    CHECK(world.volume(far)->chunks.empty());
}

VX_TEST("core.solid_chunks_take_no_memory") { // design v2.5 6.1
    World world;
    CellSet box;
    box.add(CellBox{{-256, 0, -256}, {256, 128, 256}});
    VolumeDraft draft(&world.looseVoxels());
    draft.set(box, 1);
    const Command fill = EditVolume{{}, draft.changes()};
    checkRoundTrip(world, fill);
    CHECK(world.looseVoxels().chunks.size() == 16 * 4 * 16 && world.mixedChunks() == 0);
    CHECK(countVoxels(world.looseVoxels()) == 512ull * 128 * 512);
    setVoxels(world, {}, {runAt({5, 5, 5}, 0)});
    CHECK(world.mixedChunks() == 1);
    setVoxels(world, {}, {runAt({5, 5, 5}, 1)});
    CHECK(world.mixedChunks() == 0);

    // Drawing with a set of cells is the same as drawing run by run.
    std::mt19937 rng(9);
    VoxelVolume base;
    applyRuns(base, randomRuns(rng, 200, 5));
    CellSet cells;
    for (int i = 0; i < 100; ++i) cells.add({int(rng() % 90) - 40, int(rng() % 40), int(rng() % 40)}, 1 + int(rng() % 40));
    cells.add(CellBox{{32, 32, 32}, {64, 64, 64}});
    VolumeDraft one(&base), other(&base);
    one.set(cells, 9);
    cells.forEachRun([&](glm::ivec3 first, int length) { other.set(runAt(first, 9, length)); });
    const std::vector<ChunkChange> a = one.changes(), b = other.changes();
    CHECK(a.size() == b.size() && a.size() > 1);
    for (std::size_t i = 0; i < a.size(); ++i) CHECK(a[i].coord == b[i].coord && *a[i].contents == *b[i].contents);
}

VX_TEST("core.edits_mark_exactly_the_touched_chunks") {
    World world;
    const MaterialNumber two = addMaterial(world, "two");
    const Uuid id = addDefinition(world);
    const auto dirty = [&] { return world.takeDirtyChunks(id); };
    dirty();
    setVoxels(world, id, {runAt({0, 0, 0}, 1), runAt({31, 31, 31}, 1), runAt({32, 0, 0}, 1), runAt({127, 127, 127}, two), runAt({0, 0, 1}, 1), runAt({-1, 0, 0}, 1)});
    CHECK((dirty() == std::vector<ChunkCoord>{{-1, 0, 0}, {0, 0, 0}, {1, 0, 0}, {3, 3, 3}}));
    CHECK(dirty().empty());
    setVoxels(world, id, {runAt({0, 0, 0}, 1)}); // no change, nothing to upload
    CHECK(dirty().empty());
    setVoxels(world, id, {runAt({-1, 0, 0}, 0)}); // the chunk is gone, which is a change as well
    CHECK((dirty() == std::vector<ChunkCoord>{{-1, 0, 0}}));
}

VX_TEST("core.invalid_voxel_commands_change_nothing") {
    World world;
    const Uuid id = addDefinition(world);
    const Uuid missing = generateUuid();
    mustApply(world, CreateDefinition{missing, "lost file", nullptr, {}});
    Chunk chunk;
    chunk.uniform = kDefaultNumber;
    settle(chunk);
    const EncodedBytes good = encodeChunk(chunk);
    chunk.uniform = 7;
    const EncodedBytes unknownMaterial = encodeChunk(chunk);
    const auto damaged = std::make_shared<const std::vector<std::byte>>(3, std::byte{1});
    const ChunkCoord first{0, 0, 0}, second{0, 0, 1};
    checkRejected(world, EditVolume{id, {{first, good}, {second, unknownMaterial}}});
    checkRejected(world, EditVolume{id, {{first, good}, {second, damaged}}});
    checkRejected(world, EditVolume{id, {{second, good}, {first, good}}}); // not in order
    checkRejected(world, EditVolume{id, {{first, good}, {first, good}}});
    checkRejected(world, EditVolume{id, {{first, good}, {{kReach.x / 32, 0, 0}, good}}});
    checkRejected(world, EditVolume{id, {{{0, -kReach.y / 32 - 1, 0}, good}}});
    checkRejected(world, EditVolume{generateUuid(), {}});
    checkRejected(world, EditVolume{missing, {{first, good}}});
    checkRejected(world, CreateEntity{generateUuid(), {Name{"x"}}, missing});
    CHECK(world.takeDirtyChunks(id).empty());
}

VX_TEST("core.loose_voxels_are_always_there") {
    World world;
    updateDerived(world);
    const Entity loose = world.find(kLooseVoxels);
    CHECK(loose != entt::null && gridOrigin(world.registry(), loose) == glm::ivec3(0));
    checkRoundTrip(world, voxelEdit(world, {}, std::vector{runAt({-5, 0, 7}, 1, 20)}));
    CHECK(countVoxels(world.looseVoxels()) == 20);
    checkRoundTrip(world, SetComponent{kLooseVoxels, Disabled{}}); // hiding them is all that can be done
    updateDerived(world);
    CHECK(world.registry().all_of<Hidden>(loose) && placedVolumes(world).empty());
    checkRejected(world, DestroyEntity{kLooseVoxels});
    checkRejected(world, MoveEntity{kLooseVoxels, 0});
    checkRejected(world, SetComponent{kLooseVoxels, Transform{}});
    checkRejected(world, SetComponent{kLooseVoxels, Name{"mine"}});
}

VX_TEST("core.raycast_finds_the_first_voxel") {
    VoxelVolume volume;
    std::mt19937 rng(5);
    std::vector<VoxelRun> runs;
    for (int i = 0; i < 300; ++i) runs.push_back(runAt({int(rng() % 40) - 20, int(rng() % 33) - 10, int(rng() % 50) - 25}, 1));
    runs.push_back(runAt({1500, 3, 3}, 1)); // far away: empty space in between must not cost correctness
    applyRuns(volume, runs);
    const auto uniform = [&](float lo, float hi) { return lo + (hi - lo) * float(rng() % 10000) / 10000.0f; };
    int hits = 0;
    for (int i = 0; i < 500; ++i) {
        const glm::vec3 origin(uniform(-50, 50), uniform(-40, 50), uniform(-55, 55)), target(uniform(-20, 20), uniform(-10, 23), uniform(-25, 25));
        const Ray ray{origin, glm::normalize(target - origin)};
        std::optional<glm::ivec3> expected; // by brute force: march in tiny steps
        for (float t = 0.0f; t < 170.0f && !expected; t += 0.01f) {
            const glm::ivec3 cell(glm::floor(ray.origin + ray.direction * t));
            if (cellAt(volume, cell) != 0) expected = cell;
        }
        const std::optional<VoxelHit> hit = raycast(volume, ray);
        if (!hit && !expected) continue;
        if (!expected || !hit || hit->cell != *expected) { // tiny steps may jump over a corner
            CHECK(hit);
            const glm::vec3 inside = ray.origin + ray.direction * (hit->distance + 0.004f);
            CHECK(!expected || glm::ivec3(glm::floor(inside)) == hit->cell || glm::distance(inside, glm::vec3(hit->cell) + 0.5f) < 0.9f);
        }
        ++hits;
        const glm::vec3 surface = ray.origin + ray.direction * hit->distance;
        CHECK(glm::all(glm::greaterThan(surface, glm::vec3(hit->cell) - 1e-3f)) && glm::all(glm::lessThan(surface, glm::vec3(hit->cell) + 1.001f)));
        CHECK(glm::dot(glm::vec3(hit->normal), ray.direction) <= 0.0f);
    }
    CHECK(hits > 100);
    fillBox(volume, {64, 0, 0}, {128, 32, 32}, 3); // chunks of a single material
    const auto wall = raycast(volume, {{200.5f, 7.5f, 9.5f}, {-1, 0, 0}});
    CHECK(wall && wall->cell == glm::ivec3(127, 7, 9) && wall->normal == glm::ivec3(1, 0, 0));
    const auto far = raycast(volume, {{140.0f, 3.5f, 3.5f}, {1, 0, 0}});
    CHECK(far && far->cell == glm::ivec3(1500, 3, 3) && far->normal == glm::ivec3(-1, 0, 0) && std::abs(far->distance - 1360.0f) < 0.01f);
    CHECK(!raycast(volume, {{-60, -5, -5}, {-1, 0, 0}}));
    CHECK(!raycast(VoxelVolume{}, {{-5, 2, 2}, {1, 0, 0}}));
    CHECK(!raycast(volume, {{200, 5, 40}, {0, 1, 0}})); // parallel to the box, beside it
}

// ---- sets of cells -----------------------------------------------------------------------------------

VX_TEST("core.cell_sets") {
    std::mt19937 rng(21);
    const auto less = [](glm::ivec3 a, glm::ivec3 b) { return std::tie(a.z, a.y, a.x) < std::tie(b.z, b.y, b.x); };
    using Reference = std::set<glm::ivec3, decltype(less)>;
    CellSet sets[2];
    Reference references[2]{Reference(less), Reference(less)};
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < 400; ++i) {
            const glm::ivec3 cell(int(rng() % 80) - 40, int(rng() % 40) - 20, int(rng() % 80) - 40);
            const int length = 1 + int(rng() % 40);
            sets[k].add(cell, length);
            for (int x = 0; x < length; ++x) references[k].insert(cell + glm::ivec3(x, 0, 0));
        }
    const auto agree = [&](const CellSet& set, const Reference& reference) {
        CHECK(set.count() == reference.size() && set.empty() == reference.empty());
        std::size_t covered = 0;
        set.forEachRun([&](glm::ivec3 first, int length) {
            for (int x = 0; x < length; ++x) CHECK(reference.contains(first + glm::ivec3(x, 0, 0)));
            covered += std::size_t(length);
        });
        CHECK(covered == reference.size());
        if (reference.empty()) {
            CHECK(!set.bounds());
            return;
        }
        glm::ivec3 lo(9999), hi(-9999);
        for (const glm::ivec3 cell : reference) {
            lo = glm::min(lo, cell);
            hi = glm::max(hi, cell + 1);
        }
        CHECK((set.bounds() == CellBox{lo, hi}));
    };
    agree(sets[0], references[0]);

    CellSet both = sets[0], without = sets[0];
    both.add(sets[1]);
    without.remove(sets[1]);
    Reference all = references[0], rest(less), moved(less);
    all.insert(references[1].begin(), references[1].end());
    for (const glm::ivec3 cell : references[0])
        if (!references[1].contains(cell)) rest.insert(cell);
    agree(both, all);
    agree(without, rest);
    const glm::ivec3 offset(-37, 5, 64);
    for (const glm::ivec3 cell : references[0]) moved.insert(cell + offset);
    agree(sets[0].movedBy(offset), moved);
    CHECK(sets[0].movedBy(offset).movedBy(-offset) == sets[0]);
    CellSet none = sets[0];
    none.remove(sets[0]);
    agree(none, Reference(less));
}

VX_TEST("core.finding_cells") {
    VoxelVolume volume;
    fillBox(volume, {-40, 0, -40}, {40, 1, 40}, 1); // a floor over several chunks
    fillBox(volume, {-3, 1, -3}, {3, 9, 3}, 2);     // a tower on it
    fillBox(volume, {20, 3, 20}, {24, 5, 24}, 2);   // something of the same material that touches nothing
    CHECK(solidCells(volume, {{-1000, 1, -1000}, {1000, 1000, 1000}}).count() == 6 * 6 * 8 + 4 * 4 * 2);
    CHECK((solidCells(volume, {{-10, -5, -10}, {10, 3, 10}}).bounds() == CellBox{{-10, 0, -10}, {10, 3, 10}}));
    CHECK(solidCells(volume, {{0, 50, 0}, {10, 60, 10}}).empty());
    CHECK(connectedCells(volume, {0, 5, 0}, true).count() == 6 * 6 * 8);
    CHECK(connectedCells(volume, {0, 5, 0}, false).count() == 6 * 6 * 8 + 80 * 80);
    CHECK(connectedCells(volume, {-40, 0, 39}, true).count() == 80 * 80);
    CHECK(connectedCells(volume, {0, 20, 0}, true).empty());

    std::size_t cells = 0; // the contents of a set, wherever something is
    CellSet asked;
    for (int y = -2; y < 4; ++y) asked.add({-10, y, 0}, 20);
    for (const VoxelRun& run : runsIn(volume, asked)) {
        for (int x = 0; x < run.length; ++x) CHECK(cellAt(volume, {run.x + x, run.y, run.z}) == run.material && run.material != 0);
        cells += run.length;
    }
    CHECK(cells == 20 + 3 * 6);

    fillBox(volume, {64, 0, 0}, {128, 32, 32}, 3); // chunks of a single material
    CHECK(connectedCells(volume, {100, 20, 20}, true).count() == 64 * 32 * 32);
    CHECK((solidCells(volume, {{60, 4, 4}, {70, 8, 8}}).bounds() == CellBox{{64, 4, 4}, {70, 8, 8}}));
    asked = {};
    asked.add(CellBox{{60, 30, 30}, {100, 40, 32}});
    cells = 0;
    for (const VoxelRun& run : runsIn(volume, asked)) cells += run.length;
    CHECK(cells == 36 * 2 * 2);
}

VX_TEST("core.boxes_of_cells") {
    CellSet box, rows;
    const CellBox where{{-40, -3, 30}, {33, 33, 65}};
    box.add(where);
    for (int z = where.lo.z; z < where.hi.z; ++z)
        for (int y = where.lo.y; y < where.hi.y; ++y) rows.add({where.lo.x, y, z}, where.size().x);
    CHECK(box == rows);
    box = {};
    box.add(CellBox{{0, 0, 0}, {0, 5, 5}});
    CHECK(box.empty());
}

// ---- assets ----------------------------------------------------------------------------------------

VX_TEST("core.asset_commands_round_trip") {
    World world;
    const MaterialNumber red = addMaterial(world, "Red", {.albedo = {1, 0, 0}});
    const Uuid redId = world.materialId(red);
    const VoxelVolume bar = solidBox({30, 1, 1}, red);
    checkRoundTrip(world, CreateDefinition{generateUuid(), "Box", encodeVolume(bar), {}});
    checkRoundTrip(world, CreateDefinition{generateUuid(), "With a lamp", encodeVolume(bar), {{generateUuid(), {Name{"Lamp"}, PointLight{}}}}, true});
    checkRoundTrip(world, CreateDefinition{generateUuid(), "Lost", nullptr, {}});
    checkRoundTrip(world, CreateMaterial{generateUuid(), "Blue", world.nextMaterialNumber(), {.albedo = {0, 0, 1}}});
    checkRoundTrip(world, SetMaterial{redId, {.albedo = {0.5f, 0, 0}, .roughness = 0.1f, .metallic = 1.0f}});
    checkRoundTrip(world, SetMaterial{kDefaultMaterial, {.albedo = {0, 1, 0}}});
    checkRoundTrip(world, RenameAsset{redId, "Crimson"});
    checkRoundTrip(world, SetVoxelSize{0.25f});
    checkRoundTrip(world, SetGravity{1.62f});
    checkRoundTrip(world, SetInputMap{{{"fire", ActionType::Button, {Key::MouseLeft}}}});
    checkRoundTrip(world, SetInputMap{});
    const Uuid unused = addDefinition(world, bar);
    checkRoundTrip(world, RenameAsset{unused, "Crate"});
    checkRoundTrip(world, SaveBlueprint{unused, true});
    checkRoundTrip(world, DestroyDefinition{unused});
    checkRoundTrip(world, DestroyMaterial{world.materialId(addMaterial(world, "Unused"))});
}

VX_TEST("core.material_numbers_are_not_used_again") { // design v2.5 6.2
    World world;
    const MaterialNumber first = addMaterial(world, "first");
    CHECK(first == 2 && world.nextMaterialNumber() == 3);
    const Uuid id = world.materialId(first);
    const ApplyResult gone = mustApply(world, DestroyMaterial{id});
    CHECK(world.nextMaterialNumber() == 3 && world.materialId(first).isNull() && !world.material(first));
    addMaterial(world, "second");
    mustApply(world, gone.inverse);
    CHECK(world.materialId(first) == id && world.nextMaterialNumber() == 4);
    mustApply(world, CreateMaterial{generateUuid(), "from a file", 60'000, {}});
    CHECK(world.nextMaterialNumber() == 4);
}

VX_TEST("core.invalid_asset_commands_change_nothing") {
    World world;
    const MaterialNumber red = addMaterial(world, "Red"), blue = addMaterial(world, "Blue");
    const Uuid material = world.materialId(red);
    const EncodedBytes voxels = encodeVolume(solidBox({2, 2, 2}, red));
    const Uuid definition = addDefinition(world, solidBox({2, 2, 2}, red));
    const Uuid user = addGroup(world, definition);
    const Uuid outer = addDefinition(world, {}, "outer", {{generateUuid(), {Name{"inner"}, GroupRef{definition}}}});
    const Uuid outermost = addDefinition(world, {}, "outermost", {{generateUuid(), {Name{"inner"}, GroupRef{outer}}}});
    const Uuid unknown = generateUuid();
    checkRejected(world, DestroyDefinition{definition}); // a group uses it
    mustApply(world, DestroyEntity{user});
    checkRejected(world, DestroyDefinition{definition}); // a group in a definition uses it
    checkRejected(world, DestroyMaterial{material});     // voxels have it
    checkRejected(world, DestroyMaterial{kDefaultMaterial});
    checkRejected(world, DestroyDefinition{unknown});
    checkRejected(world, CreateDefinition{definition, "again", voxels, {}});
    checkRejected(world, CreateDefinition{{}, "null id", voxels, {}});
    checkRejected(world, CreateDefinition{unknown, "inside itself", voxels, {{generateUuid(), {Name{"x"}, GroupRef{unknown}}}}});
    checkRejected(world, CreateDefinition{unknown, "second environment", voxels, {{generateUuid(), {Name{"x"}, Environment{}}}}});
    checkRejected(world, CreateDefinition{unknown, "twice", voxels, {{user, {Name{"x"}}}, {user, {Name{"y"}}}}});
    checkRejected(world, CreateDefinition{unknown, "unknown material", encodeVolume(solidBox({2, 2, 2}, 99)), {}});
    checkRejected(world, SaveBlueprint{unknown, true});
    // A group cannot contain a copy of itself, however deep.
    for (const Uuid inner : {definition, outer, outermost}) checkRejected(world, CreateEntity{generateUuid(), {Name{"x"}, GroupRef{inner}}, definition});
    checkRejected(world, CreateMaterial{material, "again", 9, {}});
    checkRejected(world, CreateMaterial{unknown, "number in use", blue, {}});
    checkRejected(world, CreateMaterial{unknown, "air", 0, {}});
    checkRejected(world, CreateMaterial{unknown, "bad", 9, {.roughness = 7.0f}});
    checkRejected(world, SetMaterial{material, {.emission = -1.0f}});
    checkRejected(world, SetMaterial{material, {.tintDistance = 0.0f}});
    checkRejected(world, SetMaterial{unknown, {}});
    checkRejected(world, RenameAsset{unknown, "x"});
    checkRejected(world, RenameAsset{definition, ""});
    for (const float size : {0.0f, -1.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()})
        checkRejected(world, SetVoxelSize{size});
    for (const float value : {-1.0f, 1001.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) checkRejected(world, SetGravity{value});
    checkRejected(world, SetInputMap{{{"fire", ActionType::Button, {}}, {"fire", ActionType::Button, {}}}});
    checkRejected(world, SetInputMap{{{"fire", ActionType::Button, {Key(200)}}}});
    checkRejected(world, SetInputMap{InputMap(kMaxActions + 1, InputAction{"a", ActionType::Button, {}})});
}

VX_TEST("core.volume_codec_round_trip") {
    std::mt19937 rng(3);
    for (const int runs : {0, 1, 10, 500}) {
        VoxelVolume volume;
        applyRuns(volume, randomRuns(rng, runs, 60'000));
        if (runs > 0) applyRuns(volume, std::vector{runAt({-kReach.x, 0, kReach.z - 1}, 5)});
        if (runs > 10) fillBox(volume, {320, 0, 0}, {384, 32, 32}, 65'535);
        std::string error;
        const std::optional<VoxelVolume> copy = decodeVolume(*encodeVolume(volume), error);
        CHECK_MSG(copy, "{}", error);
        CHECK(sameCells(*copy, volume) && copy->usage == volume.usage);
        for (const auto& [coord, chunk] : volume.chunks) CHECK(sameCells(*decodeChunk(*encodeChunk(*chunk)), *chunk));
    }
    CHECK(encodeVolume({})->size() < 20 && !encodeChunk({}));
}

VX_TEST("core.groups_have_a_limited_depth") {
    World world;
    std::vector<Uuid> chain{addDefinition(world, solidBox({1, 1, 1}), "0")}; // each contains the one before
    while (chain.size() < kMostLevels) {
        chain.push_back(addDefinition(world, {}, std::to_string(chain.size())));
        addGroup(world, chain[chain.size() - 2], {1, 0, 0}, chain.back());
    }
    addGroup(world, chain.back());
    updateDerived(world);
    CHECK(world.tree().nodes.size() == kMostLevels);
    const auto refused = [&](const Command& command) {
        const ApplyResult result = world.apply(command);
        return !result.ok && result.error.find("deep") != std::string::npos;
    };
    const auto holding = [](Uuid definition) { return std::vector<AnyComponent>{Name{"g"}, Transform{}, GroupRef{definition}}; };
    Uuid outer = addDefinition(world, {}, "outer");
    CHECK(refused(CreateEntity{generateUuid(), holding(chain.back()), outer}));                                           // around all of them
    CHECK(refused(CreateDefinition{generateUuid(), "new", encodeVolume({}), {{generateUuid(), holding(chain.back())}}})); // also in one go
    CHECK(refused(CreateEntity{generateUuid(), holding(outer), chain.front()}));                                          // in the innermost
    addGroup(world, outer, {}, chain[1]); // beside it: just as deep as before
    addGroup(world, chain[chain.size() - 2], {}, outer = addDefinition(world, {}, "other"));
}

VX_TEST("core.volume_codec_refuses_damaged_data") {
    VoxelVolume volume;
    applyRuns(volume, std::vector{runAt({0, 0, 0}, 2, 50), runAt({3, 39, 29}, 300, 40), runAt({5, 5, 5}, 200)});
    const std::vector<std::byte> good = *encodeVolume(volume);
    const auto decodes = [](std::span<const std::byte> bytes) {
        std::string error;
        const bool ok = decodeVolume(bytes, error).has_value();
        CHECK(ok || !error.empty());
        return ok;
    };
    CHECK(decodes(good));
    for (std::size_t length = 0; length < good.size(); ++length) CHECK_MSG(!decodes(std::span(good).first(length)), "cut to {} bytes", length);
    for (std::size_t i = 0; i < good.size(); ++i) {
        std::vector<std::byte> bad = good;
        bad[i] ^= std::byte{0x41};
        CHECK_MSG(!decodes(bad), "byte {} changed", i);
    }
    std::vector<std::byte> longer = good;
    longer.push_back(std::byte{0});
    CHECK(!decodes(longer));
}

VX_TEST("core.volume_codec_refuses_files_that_need_too_much_memory") { // a few bytes can stand for a whole chunk
    const auto file = [](uint32_t chunks, bool mixed) {
        ByteWriter out;
        for (const uint32_t c : {0x56u, 0x58u, 0x4Du, 0x1Au}) out.u8(c);
        out.u32(kVolumeFormatVersion);
        out.u32(chunks);
        for (uint32_t i = 0; i < chunks; ++i) {
            for (const int c : {int(i / 16384) - 256, int(i / 256 % 64) - 32, int(i % 256) - 128}) out.u16(uint32_t(c) & 0xFFFFu);
            if (mixed) {
                out.varint(1);
                out.u16(2);
            }
            out.varint(kChunkCells - (mixed ? 1 : 0));
            out.u16(1);
        }
        out.u32(crc32(out.bytes));
        return out.bytes;
    };
    std::string error;
    const std::vector<std::byte> bomb = file(kMostMixedChunks + 1, true); // 1 MB that would become 4 GiB
    CHECK(bomb.size() < 1'100'000 && !decodeVolume(bomb, error) && error.find("too much memory") != std::string::npos);
    error.clear();
    CHECK(!decodeVolume(file(11, true), error, 10) && !error.empty());
    CHECK(decodeVolume(file(10, true), error, 10)->chunks.size() == 10 && error.empty());
    CHECK(decodeVolume(file(5000, false), error, 0)->chunks.size() == 5000); // chunks of one material need next to nothing
}

// ---- groups ------------------------------------------------------------------------------------------

namespace {
// What the tree must be, straight from the definition of a copy (design v2.5 6.3).
struct Expected {
    Uuid id, parent;
    std::vector<AnyComponent> components;
    glm::ivec3 origin; // of the group it is in
    bool hidden;
};
void expect(const World& world, Uuid owner, Uuid copy, glm::ivec3 origin, bool hidden, std::vector<Expected>& all) {
    for (const EntityRecord& record : recordsOf(world, owner)) {
        const Uuid id = copy.isNull() ? record.id : combine(copy, record.id);
        const bool isHidden = hidden || componentOf<Disabled>(record);
        all.push_back({id, copy, record.components, origin, isHidden});
        const Transform* t = componentOf<Transform>(record);
        if (const GroupRef* ref = componentOf<GroupRef>(record)) expect(world, ref->definition, id, origin + glm::ivec3(glm::round(t ? t->position : glm::vec3(0))), isHidden, all);
    }
}
void checkTree(const World& world) {
    std::vector<Expected> all;
    expect(world, {}, {}, glm::ivec3(0), false, all);
    const entt::registry& registry = world.registry();
    const std::vector<SceneTree::Node>& nodes = world.tree().nodes;
    CHECK(nodes.size() == all.size() && registry.view<const PersistentId>().size() == all.size() + 1);
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Entity entity = nodes[i].entity;
        CHECK(idOf(registry, entity) == all[i].id && world.find(all[i].id) == entity);
        CHECK(snapshot(registry, entity) == all[i].components);
        CHECK(registry.all_of<Hidden>(entity) == all[i].hidden);
        const Entity parent = parentOf(world, entity);
        CHECK(parent == (all[i].parent.isNull() ? Entity{entt::null} : world.find(all[i].parent)) && parentOrigin(world, entity) == all[i].origin);
        const WorldTransform* pose = registry.try_get<WorldTransform>(entity);
        if (const Transform* t = registry.try_get<Transform>(entity)) {
            CHECK(pose);
            if (!registry.all_of<GroupRef>(entity)) CHECK(glm::distance(glm::vec3(pose->worldFromLocal[3]), t->position + glm::vec3(all[i].origin)) < 1e-3f);
        } else {
            CHECK(!pose || registry.all_of<GroupRef>(entity));
        }
    }
}
} // namespace

VX_TEST("core.copies_of_groups_are_expanded") {
    World world;
    const glm::quat quarterTurn = glm::angleAxis(glm::radians(90.0f), glm::vec3(0, 1, 0));
    const Uuid window = addDefinition(world, solidBox({2, 2, 1}), "window");
    const Uuid house = addDefinition(world, solidBox({9, 9, 9}), "house");
    const Uuid lamp = addEntity(world, "lamp", {Transform{{0.5f, 3, 0}, quarterTurn}, PointLight{}}, house);
    addGroup(world, window, {1, 0, 0}, house);
    addGroup(world, window, {5, 0, 0}, house);
    const Uuid first = addGroup(world, house, {10, 0, 0});
    const Uuid second = addEntity(world, "turned and between cells", {Transform{{-20.4f, 0.6f, 0}, quarterTurn}, GroupRef{house}});
    updateDerived(world);
    checkTree(world);
    CHECK(world.tree().nodes.size() == 2 + 2 * 3);
    const auto position = [&](Uuid id) { return glm::vec3(world.registry().get<WorldTransform>(world.find(id)).worldFromLocal[3]); };
    CHECK(position(combine(first, lamp)) == glm::vec3(10.5f, 3, 0));
    CHECK(position(combine(second, lamp)) == glm::vec3(-19.5f, 4, 0)); // on whole voxels, and not swung around
    CHECK(std::abs(glm::dot(toTransform(world.registry().get<WorldTransform>(world.find(combine(second, lamp))).worldFromLocal).rotation, quarterTurn)) > 0.9999f);
    CHECK((keyOf(world.registry(), world.find(combine(second, lamp))) == EntityKey{house, lamp}));
    CHECK(groupsUsing(world, window).size() == 2 && groupsUsing(world, house).size() == 2);
    CHECK((definitionsInUse(world).size() == 2));

    // A change to the definition shows in all copies, and what stays keeps its entity.
    const Entity kept = world.find(combine(second, lamp));
    mustApply(world, SetComponent{lamp, PointLight{{1, 0, 0}, 5, 5}, house});
    const Uuid extra = addEntity(world, "extra", {}, house);
    updateDerived(world);
    checkTree(world);
    CHECK(world.find(combine(second, lamp)) == kept && world.registry().get<PointLight>(kept).intensity == 5);
    CHECK(world.find(combine(first, extra)) != entt::null);

    // Hiding a copy hides what is in it, but not the other copy.
    mustApply(world, SetComponent{first, Disabled{}});
    updateDerived(world);
    checkTree(world);
    CHECK(placedVolumes(world).size() == 1 + 3);

    mustApply(world, DestroyEntity{first});
    updateDerived(world);
    checkTree(world);
    CHECK(world.find(combine(first, lamp)) == entt::null);
    mustApply(world, DestroyEntity{second});
    CHECK(definitionsInUse(world).empty() && groupsUsing(world, window).empty());
    mustApply(world, SaveBlueprint{house, true});
    CHECK(definitionsInUse(world).size() == 2 && groupsUsing(world, window).size() == 2);
}

VX_TEST("core.later_groups_are_seen_first") { // design v2.5 3.3
    World world;
    const Uuid inner = addDefinition(world, solidBox({2, 2, 2}), "inner"), outer = addDefinition(world, solidBox({4, 4, 4}), "outer");
    const Uuid nested = addGroup(world, inner, {}, outer);
    const Uuid a = addGroup(world, outer), b = addGroup(world, inner);
    setVoxels(world, {}, {runAt({0, 0, 0}, 1)});
    updateDerived(world);
    const auto order = [&](Uuid open = {}) {
        std::vector<Uuid> ids;
        for (const PlacedVolume& v : placedVolumes(world, open)) {
            CHECK(ids.empty() ? v.priority == 0 : v.priority == ids.size());
            ids.push_back(v.entity);
        }
        return ids;
    };
    CHECK((order() == std::vector{kLooseVoxels, a, combine(a, nested), b}));
    CHECK((order(a) == std::vector{kLooseVoxels, b, a, combine(a, nested)})); // the open one, with what is in it
    mustApply(world, MoveEntity{b, 0});
    updateDerived(world);
    CHECK((order() == std::vector{kLooseVoxels, b, a, combine(a, nested)}));
    CHECK(isInside(world, world.find(combine(a, nested)), world.find(a)) && !isInside(world, world.find(b), world.find(a)));
}

VX_TEST("core.copies_stay_right_in_random_sessions") {
    for (const uint32_t seed : {1u, 2u, 3u, 4u}) {
        World world;
        for (int i = 0; i < 3; ++i) addGroup(world, addDefinition(world, solidBox({2, 2, 2})));
        RandomCommands commands(world, seed);
        for (int i = 0; i < 600; ++i) {
            world.apply(commands.next());
            if (i % 5 != 0) continue;
            updateDerived(world);
            if (world.tree().nodes.size() > 3000) break; // copies in copies grow quickly
            checkTree(world);
        }
    }
}

// ---- whole sessions ----------------------------------------------------------------------------------

VX_TEST("core.random_session_unwinds_to_the_start") {
    for (const uint32_t seed : {1u, 2u, 3u}) {
        World world;
        for (int i = 0; i < 5; ++i) addGroup(world, addDefinition(world));
        const WorldState start = capture(world);
        RandomCommands commands(world, seed);
        std::vector<Command> inverses;
        for (int i = 0; i < 400; ++i) { // random commands may be invalid; those must have no effect
            if (ApplyResult result = world.apply(commands.next()); result.ok) inverses.push_back(std::move(result.inverse));
        }
        CHECK(inverses.size() > 100);
        const WorldState end = capture(world);
        std::vector<Command> redo;
        for (; !inverses.empty(); inverses.pop_back()) redo.push_back(mustApply(world, inverses.back()).inverse);
        CHECK(capture(world) == start);
        for (; !redo.empty(); redo.pop_back()) mustApply(world, redo.back());
        CHECK(capture(world) == end);
    }
}

VX_TEST("core.entity_destroyed_is_queued_not_immediate") {
    World world;
    struct Listener {
        std::vector<Uuid> seen;
        void on(const EntityDestroyed& event) { seen.push_back(event.id); }
    } listener;
    world.events().sink<EntityDestroyed>().connect<&Listener::on>(listener);
    const Uuid id = addEntity(world, "x");
    mustApply(world, DestroyEntity{id});
    CHECK(listener.seen.empty());
    world.events().update();
    CHECK(listener.seen == std::vector<Uuid>{id});
}

// ---- v3: play copies and what belongs to the contents ---------------------------------------------------

VX_TEST("core.a_play_copy_shares_chunks_and_changes_nothing") { // design v3 3.1
    World world;
    const Uuid lamp = addDefinition(world, solidBox({40, 3, 3}), "lamp"), tower = addDefinition(world, solidBox({4, 4, 4}), "tower");
    addGroup(world, lamp, {0, 10, 0}, tower);
    const Uuid first = addGroup(world, tower), second = addGroup(world, tower, {50, 0, 0});
    setVoxels(world, {}, {runAt({0, -1, 0}, 1, 100)});
    updateDerived(world);
    const WorldState before = capture(world);

    const std::unique_ptr<World> play = world.playCopy();
    updateDerived(*play);
    const auto groups = [](const World& w) {
        std::vector<std::pair<Uuid, glm::mat4>> found;
        for (const PlacedVolume& v : placedVolumes(w)) found.emplace_back(v.entity, v.worldFromLocal);
        return found;
    };
    CHECK(groups(*play) == groups(world) && groups(world).size() == 5); // also those inside of groups
    CHECK(play->looseVoxels().chunks.begin()->second == world.looseVoxels().chunks.begin()->second); // the same memory
    CHECK(play->looseVoxels().identity != world.looseVoxels().identity);

    // A change of one copy leaves the other linked one alone, and the edited world too.
    const Entity shown = play->find(combine(second, world.assets().groups.get(tower)->children[0].id));
    CHECK(shown != entt::null);
    const Uuid own = play->ownDefinition(shown);
    CHECK(own != lamp && play->ownDefinition(shown) == own && play->volume(lamp)->identity != play->volume(own)->identity);
    play->setChunk(own, {0, 0, 0}, {});
    CHECK(play->volume(own)->chunks.size() == 1 && play->volume(lamp)->chunks.size() == 2);
    CHECK(play->volume(own)->chunks.begin()->second == world.volume(lamp)->chunks.rbegin()->second);
    mustApply(*play, SetMaterial{kDefaultMaterial, {.roughness = 0.1f}});
    mustApply(*play, SetComponent{first, Transform{{5.5f, 0, 0}, glm::angleAxis(0.5f, glm::vec3(0, 1, 0))}});
    updateDerived(*play);
    updateDerived(world);
    CHECK(capture(world) == before);

    // Groups turn with the group they are in.
    const glm::mat4 outer = toMatrix({{5.5f, 0, 0}, glm::angleAxis(0.5f, glm::vec3(0, 1, 0))});
    int turned = 0;
    for (const PlacedVolume& v : placedVolumes(*play)) {
        CHECK(v.isOnGrid == isOnGrid(v.worldFromLocal));
        turned += !v.isOnGrid;
        if (v.entity == combine(first, world.assets().groups.get(tower)->children[0].id))
            CHECK(v.worldFromLocal == outer * toMatrix({{0, 10, 0}, {1, 0, 0, 0}}));
    }
    CHECK(turned == 2);
}

VX_TEST("core.contents_components_are_shared_by_linked_copies") { // design v3 4.2
    World world;
    const Uuid lamp = addDefinition(world, solidBox({2, 2, 2})), other = addDefinition(world, {}), script = generateUuid();
    const Uuid a = addGroup(world, lamp), b = addGroup(world, lamp, {9, 0, 0});
    checkRoundTrip(world, CreateScript{script, "lamp.lua"});
    checkRejected(world, CreateScript{script, "again.lua"});
    checkRoundTrip(world, RenameAsset{script, "lights/lamp.lua"});
    checkRejected(world, SetComponent{a, SpotLight{}}); // of one copy
    checkRejected(world, SetComponent{lamp, PointLight{}, lamp}); // this one belongs to the copy
    checkRejected(world, SetComponent{lamp, Scripts{{{generateUuid(), {}}}}, lamp});
    checkRejected(world, SetComponent{lamp, Scripts{{{script, {{"speed", std::numeric_limits<double>::quiet_NaN()}}}}}, lamp});
    checkRoundTrip(world, SetComponent{lamp, SpotLight{.intensity = 3.0f}, lamp});
    checkRoundTrip(world, SetComponent{lamp, Scripts{{{script, {{"speed", 5.0}}}}}, lamp});
    checkRoundTrip(world, SetComponent{lamp, SpotLight{.intensity = 4.0f}, lamp});
    checkRejected(world, DestroyScript{script}); // it is used
    updateDerived(world);
    const entt::registry& registry = world.registry();
    for (const Uuid copy : {a, b}) {
        CHECK(registry.get<SpotLight>(world.find(copy)).intensity == 4.0f && registry.get<Scripts>(world.find(copy)).list.size() == 1);
        CHECK(keyOf(world, world.find(copy), componentIndex<SpotLight>()) == (EntityKey{lamp, lamp}));
        CHECK(snapshot(registry, world.find(copy)).size() == 3); // what is saved with the copy: name, place and group
        checkRejected(world, RemoveComponent{copy, componentIndex<SpotLight>()});
    }
    mustApply(world, SetComponent{b, GroupRef{other}});
    updateDerived(world);
    CHECK((!registry.any_of<SpotLight, Scripts>(world.find(b)) && registry.all_of<SpotLight>(world.find(a))));
    checkRejected(world, SetComponent{addEntity(world, "lamp", {SpotLight{}}), GroupRef{lamp}});

    // In a play copy every object has its own.
    updateDerived(world);
    const std::unique_ptr<World> play = world.playCopy();
    updateDerived(*play);
    CHECK(play->registry().get<SpotLight>(play->find(a)).intensity == 4.0f);
    CHECK(keyOf(*play, play->find(a), componentIndex<SpotLight>()) == (EntityKey{{}, a}));
    mustApply(*play, SetComponent{a, SpotLight{.intensity = 9.0f}});
    updateDerived(*play);
    CHECK(play->registry().get<SpotLight>(play->find(a)).intensity == 9.0f && registry.get<SpotLight>(world.find(a)).intensity == 4.0f);
    checkRoundTrip(world, DestroyEntity{a});
}
