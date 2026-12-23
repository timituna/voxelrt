// The world model: commands and their inverses, reflection, assets, hierarchy (design 5).
#include "world_state.h"

#include "core/cell_set.h"
#include "core/raycast.h"
#include "core/reflect.h"
#include "core/systems.h"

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
static_assert(componentIndex<Name>() == 0 && componentIndex<Environment>() == kComponentTypeCount - 1);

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
}

VX_TEST("core.asset_handles_are_generational") {
    AssetTable<VoxelModel> assets;
    const Uuid id = generateUuid();
    const auto first = assets.create(VoxelModel{}, {.id = id, .name = "first"});
    CHECK(assets.find(id) == first && assets.count() == 1);
    CHECK(throwsInvalid([&] { assets.create({}, {.id = id, .name = "twice"}); }));
    assets.destroy(first);
    CHECK(assets.get(first) == nullptr);
    CHECK(assets.info(first) == nullptr);
    CHECK(!assets.find(id).isValid());
    const auto second = assets.create(VoxelModel{}, {.id = generateUuid(), .name = "second"});
    CHECK(second.index == first.index); // slot reused, old handle still stale
    CHECK(assets.get(first) == nullptr);
    CHECK(assets.get(second) != nullptr);
    CHECK(assets.get(AssetHandle<VoxelModel>{}) == nullptr);
}

VX_TEST("core.create_destroy_round_trip") {
    World world;
    const Uuid model = addModel(world);
    checkRoundTrip(world, CreateEntity{generateUuid(), {Name{"lamp"}, Transform{}, PointLight{}, VoxelModelRef{model}}});

    const Uuid everything = addEntity(world, "everything",
                                      {Hierarchy{{}, 3}, Transform{{1, 2, 3}, {1, 0, 0, 0}}, Disabled{},
                                       VoxelModelRef{model}, Camera{}, ActiveCamera{}, SunLight{}, PointLight{},
                                       Environment{}});
    CHECK(snapshot(world.registry(), world.find(everything)).size() == kComponentTypeCount);
    checkRoundTrip(world, DestroyEntity{everything});
}

VX_TEST("core.set_remove_component_round_trip_for_every_type") {
    for (std::size_t type = 0; type < kComponentTypeCount; ++type) {
        World world;
        const Uuid other = addEntity(world, "other");
        const Uuid id = addEntity(world, "subject");
        AnyComponent value = defaultComponent(type);
        CHECK(value.index() == type);
        if (auto* name = std::get_if<Name>(&value)) name->value = "renamed";
        if (auto* h = std::get_if<Hierarchy>(&value)) h->parent = other;
        checkRoundTrip(world, SetComponent{id, value});                    // add (or replace, for Name)
        if (type != componentIndex<Name>()) checkRoundTrip(world, RemoveComponent{id, type});
    }
    World world;
    const Uuid id = addEntity(world, "subject", {Transform{}});
    checkRoundTrip(world, SetComponent{id, Transform{{5, 6, 7}, {1, 0, 0, 0}}}); // replace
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
    const Uuid parent = addEntity(world, "parent", {Environment{}});
    const Uuid child = addEntity(world, "child", {Hierarchy{parent, 0}, Transform{}});
    const Uuid missing = generateUuid();
    const float nan = std::numeric_limits<float>::quiet_NaN();

    checkRejected(world, CreateEntity{{}, {Name{"null id"}}});
    checkRejected(world, CreateEntity{child, {Name{"duplicate id"}}});
    checkRejected(world, CreateEntity{generateUuid(), {Transform{}}}); // no name
    checkRejected(world, CreateEntity{generateUuid(), {Name{"x"}, Name{"y"}}});
    checkRejected(world, CreateEntity{generateUuid(), {Name{"x"}, Hierarchy{missing, 0}}});
    checkRejected(world, CreateEntity{generateUuid(), {Name{"x"}, Environment{}}}); // second one
    checkRejected(world, DestroyEntity{missing});
    checkRejected(world, DestroyEntity{parent}); // has a child
    checkRejected(world, SetComponent{missing, Transform{}});
    checkRejected(world, SetComponent{parent, Hierarchy{child, 0}}); // cycle
    checkRejected(world, SetComponent{parent, Hierarchy{parent, 0}});
    checkRejected(world, SetComponent{child, VoxelModelRef{missing}});
    checkRejected(world, SetComponent{child, Transform{{nan, 0, 0}, {1, 0, 0, 0}}});
    checkRejected(world, SetComponent{child, Transform{{0, 0, 0}, {0, 0, 0, 0}}});
    checkRejected(world, SetComponent{child, PointLight{{-1, 0, 0}, 1.0f, 1.0f}});
    checkRejected(world, RemoveComponent{child, componentIndex<Name>()});
    checkRejected(world, RemoveComponent{child, componentIndex<Camera>()});
    checkRejected(world, RemoveComponent{child, kComponentTypeCount});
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

VX_TEST("core.set_voxels_round_trip") {
    World world;
    const Uuid id = addModel(world);
    std::mt19937 rng(7);
    mustApply(world, SetVoxels{id, randomRuns(rng, 1000, 256)});
    checkRoundTrip(world, SetVoxels{id, randomRuns(rng, 1000, 256)});
    checkRoundTrip(world, SetVoxels{id, {{-1, 2, 3, 4}, {-1, 2, 3, 0}, {-1, 2, 3, 201}}}); // one cell several times
    CHECK(cellAt(modelOf(world, id), {-1, 2, 3}) == 201);

    // Anywhere in reach, and gone again without a trace.
    const Uuid far = addModel(world);
    checkRoundTrip(world, SetVoxels{far, {runAt({-kReach, -kReach, -kReach}, 1), runAt({0, kReach - 1, kReach - 1}, 2, kReach)}});
    CHECK(modelOf(world, far).chunks.size() == 1 + kReach / 32);
    mustApply(world, SetVoxels{far, {runAt({-kReach, -kReach, -kReach}, 0), runAt({0, kReach - 1, kReach - 1}, 0, kReach)}});
    CHECK(modelOf(world, far).chunks.empty());
}

VX_TEST("core.large_strokes_have_small_inverses") { // runs, not single voxels (design v2 5.2)
    World world;
    const Uuid id = addModel(world);
    std::vector<VoxelRun> runs;
    for (int y = 0; y < 16; ++y)
        for (int z = 0; z < 16; ++z) runs.push_back(runAt({-100, y, z}, 1, 512));
    const ApplyResult result = mustApply(world, SetVoxels{id, runs});
    CHECK(countSolidCells(modelOf(world, id)) == 512 * 16 * 16);
    CHECK(std::get<SetVoxels>(result.inverse).runs.size() == 256);
}

VX_TEST("core.set_voxels_marks_exactly_the_touched_chunks") {
    World world;
    const Uuid id = addModel(world);
    const auto dirty = [&] { return world.takeDirtyChunks(world.assets().models.find(id)); };
    dirty();
    mustApply(world, SetVoxels{id, {{0, 0, 0, 1}, {31, 31, 31, 1}, {32, 0, 0, 1}, {127, 127, 127, 2}, {0, 0, 1, 1}, {-1, 0, 0, 1}}});
    CHECK((dirty() == std::vector<ChunkCoord>{{-1, 0, 0}, {0, 0, 0}, {1, 0, 0}, {3, 3, 3}}));
    CHECK(dirty().empty());
    mustApply(world, SetVoxels{id, {{0, 0, 0, 1}}}); // no change, nothing to upload
    CHECK(dirty().empty());
    mustApply(world, SetVoxels{id, {{-1, 0, 0, 0}}}); // the chunk is gone, which is a change as well
    CHECK((dirty() == std::vector<ChunkCoord>{{-1, 0, 0}}));
}

VX_TEST("core.invalid_voxel_commands_change_nothing") {
    World world;
    const Uuid id = addModel(world);
    const Uuid missing = generateUuid();
    mustApply(world, CreateModel{missing, "lost file", nullptr});
    world.takeDirtyChunks(world.assets().models.find(id));
    checkRejected(world, SetVoxels{id, {{1, 1, 1, 3}, {kReach, 0, 0, 1}}});
    checkRejected(world, SetVoxels{id, {{1, 1, 1, 3}, {0, -kReach - 1, 0, 1}}});
    checkRejected(world, SetVoxels{id, {{1, 1, 1, 3}, {kReach - 10, 0, 0, 1, 11}}});
    checkRejected(world, SetVoxels{id, {{1, 1, 1, 3, 0}}});
    checkRejected(world, SetVoxels{generateUuid(), {}});
    checkRejected(world, SetVoxels{missing, {{0, 0, 0, 1}}});
    CHECK(world.takeDirtyChunks(world.assets().models.find(id)).empty());
}

VX_TEST("core.loose_voxels_are_always_there") { // ADR-0032
    World world;
    CHECK(world.find(kLooseVoxels) != entt::null && world.assets().models.get(kLooseModel));
    CHECK(gridOrigin(world.registry(), world.find(kLooseVoxels)) == glm::ivec3(0));
    checkRoundTrip(world, SetVoxels{kLooseModel, {{-5, 0, 7, 1, 20}}});
    checkRoundTrip(world, CreateModel{kLooseModel, "loaded", encodeModel(solidBox({3, 3, 3}))}); // replaces them
    CHECK(countSolidCells(modelOf(world, kLooseModel)) == 27);
    checkRoundTrip(world, SetComponent{kLooseVoxels, Disabled{}}); // hiding them is all that can be done
    const Uuid other = addEntity(world, "other");
    checkRejected(world, DestroyEntity{kLooseVoxels});
    checkRejected(world, DestroyModel{kLooseModel});
    checkRejected(world, SetComponent{kLooseVoxels, Transform{}});
    checkRejected(world, SetComponent{kLooseVoxels, Name{"mine"}});
    checkRejected(world, SetComponent{kLooseVoxels, Hierarchy{other, 0}});
    checkRejected(world, RemoveComponent{kLooseVoxels, componentIndex<VoxelModelRef>()});
    checkRejected(world, SetComponent{other, Hierarchy{kLooseVoxels, 0}});
    checkRejected(world, SetComponent{other, VoxelModelRef{kLooseModel}});
}

VX_TEST("core.raycast_finds_the_first_voxel") {
    VoxelModel model;
    std::mt19937 rng(5);
    std::vector<VoxelRun> runs;
    for (int i = 0; i < 300; ++i) runs.push_back(runAt({int(rng() % 40) - 20, int(rng() % 33) - 10, int(rng() % 50) - 25}, 1));
    runs.push_back(runAt({1500, 3, 3}, 1)); // far away: empty space in between must not cost correctness
    applySetVoxels(model, runs);
    const auto uniform = [&](float lo, float hi) { return lo + (hi - lo) * float(rng() % 10000) / 10000.0f; };
    int hits = 0;
    for (int i = 0; i < 500; ++i) {
        const glm::vec3 origin(uniform(-50, 50), uniform(-40, 50), uniform(-55, 55)), target(uniform(-20, 20), uniform(-10, 23), uniform(-25, 25));
        const Ray ray{origin, glm::normalize(target - origin)};
        std::optional<glm::ivec3> expected; // by brute force: march in tiny steps
        for (float t = 0.0f; t < 170.0f && !expected; t += 0.01f) {
            const glm::ivec3 cell(glm::floor(ray.origin + ray.direction * t));
            if (cellAt(model, cell) != 0) expected = cell;
        }
        const std::optional<VoxelHit> hit = raycast(model, ray);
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
    const auto far = raycast(model, {{100.0f, 3.5f, 3.5f}, {1, 0, 0}});
    CHECK(far && far->cell == glm::ivec3(1500, 3, 3) && far->normal == glm::ivec3(-1, 0, 0) && std::abs(far->distance - 1400.0f) < 0.01f);
    CHECK(!raycast(model, {{-60, -5, -5}, {-1, 0, 0}}));
    CHECK(!raycast(VoxelModel{}, {{-5, 2, 2}, {1, 0, 0}}));
    CHECK(!raycast(model, {{100, 5, 5}, {0, 1, 0}})); // parallel to the box, beside it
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
    VoxelModel model;
    fillBox(model, {-40, 0, -40}, {40, 1, 40}, 1); // a floor over several chunks
    fillBox(model, {-3, 1, -3}, {3, 9, 3}, 2);     // a tower on it
    fillBox(model, {20, 3, 20}, {24, 5, 24}, 2);   // something of the same material that touches nothing
    model.palette[1] = generateUuid();
    CHECK(solidCells(model, {{-1000, 1, -1000}, {1000, 1000, 1000}}).count() == 6 * 6 * 8 + 4 * 4 * 2);
    CHECK((solidCells(model, {{-10, -5, -10}, {10, 3, 10}}).bounds() == CellBox{{-10, 0, -10}, {10, 3, 10}}));
    CHECK(solidCells(model, {{0, 50, 0}, {10, 60, 10}}).empty());
    CHECK(connectedCells(model, {0, 5, 0}, true).count() == 6 * 6 * 8);
    CHECK(connectedCells(model, {0, 5, 0}, false).count() == 6 * 6 * 8 + 80 * 80);
    CHECK(connectedCells(model, {-40, 0, 39}, true).count() == 80 * 80);
    CHECK(connectedCells(model, {0, 20, 0}, true).empty());
    CHECK(cellsWithSlot(model, 2).count() == 6 * 6 * 8 + 4 * 4 * 2);

    std::size_t cells = 0; // the contents of a set, wherever something is
    CellSet asked;
    for (int y = -2; y < 4; ++y) asked.add({-10, y, 0}, 20);
    for (const VoxelRun& run : runsIn(model, asked)) {
        for (int x = 0; x < run.length; ++x) CHECK(cellAt(model, {run.x + x, run.y, run.z}) == run.material && run.material != 0);
        cells += run.length;
    }
    CHECK(cells == 20 + 3 * 6);
}

// ---- assets ----------------------------------------------------------------------------------------

VX_TEST("core.asset_commands_round_trip") {
    World world;
    const Uuid red = addMaterial(world, "Red", {.albedo = {1, 0, 0}});
    VoxelModel model;
    model.palette[3] = red;
    applySetVoxels(model, std::vector<VoxelRun>{{0, 0, 0, 3, 30}});
    checkRoundTrip(world, CreateModel{generateUuid(), "Box", encodeModel(model)});
    checkRoundTrip(world, CreateModel{generateUuid(), "Lost", nullptr});
    checkRoundTrip(world, CreateMaterial{generateUuid(), "Blue", {.albedo = {0, 0, 1}}});
    checkRoundTrip(world, SetMaterial{red, {.albedo = {0.5f, 0, 0}, .roughness = 0.1f, .metallic = 1.0f}});
    checkRoundTrip(world, SetMaterial{kDefaultMaterial, {.albedo = {0, 1, 0}}});
    checkRoundTrip(world, RenameAsset{red, "Crimson"});
    checkRoundTrip(world, SetVoxelSize{0.25f});
    const Uuid unused = addModel(world, model);
    checkRoundTrip(world, SetPaletteSlot{unused, 255, kDefaultMaterial});
    checkRoundTrip(world, SetPaletteSlot{unused, 3, Uuid{}});
    checkRoundTrip(world, RenameAsset{unused, "Crate"});
    checkRoundTrip(world, DestroyModel{unused});
    checkRoundTrip(world, DestroyMaterial{addMaterial(world, "Unused")});
}

VX_TEST("core.invalid_asset_commands_change_nothing") {
    World world;
    const Uuid material = addMaterial(world, "Red");
    VoxelModel voxels;
    voxels.palette[1] = material;
    const Uuid model = addModel(world, voxels);
    addEntity(world, "user", {Transform{}, VoxelModelRef{model}});
    const Uuid unknown = generateUuid();
    checkRejected(world, DestroyModel{model});       // an entity uses it
    checkRejected(world, DestroyMaterial{material}); // a palette uses it
    checkRejected(world, DestroyMaterial{kDefaultMaterial});
    checkRejected(world, DestroyModel{unknown});
    checkRejected(world, CreateModel{model, "again", encodeModel(voxels)});
    checkRejected(world, CreateModel{{}, "null id", encodeModel(voxels)});
    checkRejected(world, CreateMaterial{material, "again", {}});
    checkRejected(world, CreateMaterial{unknown, "bad", {.roughness = 7.0f}});
    checkRejected(world, SetMaterial{material, {.emission = -1.0f}});
    checkRejected(world, SetMaterial{material, {.tintDistance = 0.0f}});
    checkRejected(world, SetMaterial{unknown, {}});
    checkRejected(world, RenameAsset{unknown, "x"});
    checkRejected(world, RenameAsset{model, ""});
    checkRejected(world, SetPaletteSlot{model, 0, material});
    checkRejected(world, SetPaletteSlot{model, 256, material});
    checkRejected(world, SetPaletteSlot{model, 1, unknown});
    for (const float size : {0.0f, -1.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()})
        checkRejected(world, SetVoxelSize{size});
    VoxelModel foreign;
    foreign.palette[1] = unknown;
    checkRejected(world, CreateModel{unknown, "unknown material", encodeModel(foreign)});
}

VX_TEST("core.model_codec_round_trip") {
    std::mt19937 rng(3);
    for (const int runs : {0, 1, 10, 500}) {
        VoxelModel model;
        for (const uint32_t slot : {1u, 77u, 255u}) model.palette[slot] = generateUuid();
        applySetVoxels(model, randomRuns(rng, runs, 256));
        if (runs > 0) applySetVoxels(model, std::vector{runAt({-kReach, 0, kReach - 1}, 5)});
        std::string error;
        const std::optional<VoxelModel> copy = decodeModel(*encodeModel(model), error);
        CHECK_MSG(copy, "{}", error);
        CHECK(sameContents(*copy, model) && copy->usage == model.usage);
    }
    CHECK(encodeModel({})->size() < 200);
}

VX_TEST("core.model_codec_refuses_damaged_data") {
    VoxelModel model;
    model.palette[2] = generateUuid();
    applySetVoxels(model, std::vector<VoxelRun>{{0, 0, 0, 2, 50}, {3, 39, 29, 9, 40}, {5, 5, 5, 200}});
    const std::vector<std::byte> good = *encodeModel(model);
    const auto decodes = [](std::span<const std::byte> bytes) {
        std::string error;
        const bool ok = decodeModel(bytes, error).has_value();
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

// ---- whole sessions ----------------------------------------------------------------------------------

VX_TEST("core.random_session_unwinds_to_the_start") {
    for (const uint32_t seed : {1u, 2u, 3u}) {
        World world;
        addModel(world);
        for (int i = 0; i < 5; ++i) addEntity(world, "start", {Transform{}});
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

VX_TEST("core.transforms_propagate_through_the_hierarchy") {
    World world;
    const glm::quat quarterTurn = glm::angleAxis(glm::radians(90.0f), glm::vec3(0, 1, 0));
    const Uuid root = addEntity(world, "root", {Transform{{10, 0, 0}, quarterTurn}});
    const Uuid group = addEntity(world, "no transform", {Hierarchy{root, 0}});
    const Uuid leaf = addEntity(world, "leaf", {Hierarchy{group, 0}, Transform{{1, 0, 0}, {1, 0, 0, 0}}});
    propagateTransforms(world);
    const auto worldMatrix = [&](Uuid id) { return world.registry().get<WorldTransform>(world.find(id)).worldFromLocal; };

    const glm::vec3 position(worldMatrix(leaf)[3]);
    CHECK(glm::length(position - glm::vec3(10, 0, -1)) < 1e-5f); // +X turned to -Z
    CHECK(!world.registry().all_of<WorldTransform>(world.find(group)));

    const Transform back = toTransform(worldMatrix(leaf));
    CHECK(std::abs(glm::dot(back.rotation, quarterTurn)) > 0.9999f);

    mustApply(world, RemoveComponent{leaf, componentIndex<Transform>()});
    propagateTransforms(world);
    CHECK(!world.registry().all_of<WorldTransform>(world.find(leaf)));
}
