// The world model: commands and their inverses, reflection, assets, hierarchy (design 5).
#include "test.h"

#include "core/reflect.h"
#include "core/systems.h"
#include "core/voxel_ops.h"
#include "core/world.h"

#include <algorithm>
#include <concepts>
#include <map>
#include <random>

using namespace vx;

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

// ---- world comparison ----------------------------------------------------------------------------
struct WorldState {
    std::map<Uuid, std::vector<AnyComponent>> entities;
    bool operator==(const WorldState&) const = default;
};
WorldState capture(const World& world) {
    WorldState state;
    for (const auto [entity, id] : world.registry().view<const PersistentId>().each())
        state.entities[id.value] = snapshot(world.registry(), entity);
    return state;
}

ApplyResult mustApply(World& world, const Command& command) {
    ApplyResult result = world.apply(command);
    CHECK_MSG(result.ok, "{}", result.error);
    return result;
}

Uuid addEntity(World& world, std::string name, std::vector<AnyComponent> components = {}) {
    const Uuid id = generateUuid();
    components.insert(components.begin(), Name{std::move(name)});
    mustApply(world, CreateEntity{id, std::move(components)});
    return id;
}

Uuid addModel(World& world, glm::uvec3 dims) {
    const Uuid id = generateUuid();
    world.assets().create(makeVoxelModel(dims), {.id = id, .name = "model", .source = {}, .modified = false});
    return id;
}
VoxelModel& modelOf(World& world, Uuid id) {
    return *world.assets().get(world.assets().find(id));
}

// apply, apply(inverse), apply(inverse of the inverse): the first must be undone exactly and the last
// must reproduce the edited state (that is redo in v2).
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
    AssetRegistry assets;
    const auto first = assets.create(makeVoxelModel({4, 4, 4}), {});
    const Uuid id = assets.info(first)->id;
    CHECK(!id.isNull());
    CHECK(assets.find(id) == first);
    assets.destroy(first);
    CHECK(assets.get(first) == nullptr);
    CHECK(assets.info(first) == nullptr);
    CHECK(!assets.find(id).isValid());
    const auto second = assets.create(makeVoxelModel({4, 4, 4}), {});
    CHECK(second.index == first.index); // slot reused, old handle still stale
    CHECK(assets.get(first) == nullptr);
    CHECK(assets.get(second) != nullptr);
    CHECK(assets.get(AssetHandle<VoxelModel>{}) == nullptr);
}

VX_TEST("core.create_destroy_round_trip") {
    World world;
    const Uuid model = addModel(world, {32, 32, 32});
    checkRoundTrip(world, CreateEntity{generateUuid(), {Name{"lamp"}, Transform{}, PointLight{}, VoxelModelRef{model}}});

    const Uuid everything = addEntity(world, "everything",
                                      {Hierarchy{{}, 3}, Transform{{1, 2, 3}, {1, 0, 0, 0}, 2.0f}, Disabled{},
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
    checkRoundTrip(world, SetComponent{id, Transform{{5, 6, 7}, {1, 0, 0, 0}, 3.0f}}); // replace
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
    checkRejected(world, SetComponent{child, Transform{{nan, 0, 0}, {1, 0, 0, 0}, 1.0f}});
    checkRejected(world, SetComponent{child, Transform{{0, 0, 0}, {1, 0, 0, 0}, 0.0f}});
    checkRejected(world, SetComponent{child, Transform{{0, 0, 0}, {0, 0, 0, 0}, 1.0f}});
    checkRejected(world, SetComponent{child, PointLight{{-1, 0, 0}, 1.0f, 1.0f}});
    checkRejected(world, RemoveComponent{child, componentIndex<Name>()});
    checkRejected(world, RemoveComponent{child, componentIndex<Camera>()});
    checkRejected(world, RemoveComponent{child, kComponentTypeCount});
}

VX_TEST("core.set_voxels_round_trip") {
    World world;
    const Uuid id = addModel(world, {40, 33, 50});
    VoxelModel& model = modelOf(world, id);
    CHECK(model.capacity == glm::uvec3(64, 64, 64));
    std::mt19937 rng(7);
    const auto randomEdits = [&](int count) {
        std::vector<VoxelEdit> edits;
        for (int i = 0; i < count; ++i)
            edits.push_back({uint16_t(rng() % 40), uint16_t(rng() % 33), uint16_t(rng() % 50), uint8_t(rng() % 16)});
        return edits;
    };
    mustApply(world, SetVoxels{id, randomEdits(5000)});

    const VoxelModel before = model;
    std::vector<VoxelEdit> edits = randomEdits(5000);
    edits.push_back({1, 2, 3, 4}); // the same cell several times in one command
    edits.push_back({1, 2, 3, 0});
    edits.push_back({1, 2, 3, 9});
    const ApplyResult forward = mustApply(world, SetVoxels{id, edits});
    CHECK(cellAt(model, 1, 2, 3) == 9);
    const VoxelModel after = model;
    CHECK(!sameContents(before, after));

    VoxelModel rebuilt = after;
    rebuildOccupancy(rebuilt);
    CHECK(rebuilt.occupancy == after.occupancy); // incremental == from scratch

    const ApplyResult back = mustApply(world, forward.inverse);
    CHECK(model.cells == before.cells);
    CHECK(model.occupancy == before.occupancy);
    mustApply(world, back.inverse);
    CHECK(model.cells == after.cells);
    CHECK(world.assets().info(world.assets().find(id))->modified);
}

VX_TEST("core.set_voxels_marks_exactly_the_touched_chunks") {
    World world;
    const Uuid id = addModel(world, {128, 128, 128});
    VoxelModel& model = modelOf(world, id);
    mustApply(world, SetVoxels{id, {{0, 0, 0, 1}, {31, 31, 31, 1}, {32, 0, 0, 1}, {127, 127, 127, 2}, {0, 0, 1, 1}}});
    CHECK((model.dirtyChunks == std::vector<ChunkCoord>{{0, 0, 0}, {1, 0, 0}, {3, 3, 3}}));
    model.dirtyChunks.clear();
    mustApply(world, SetVoxels{id, {{0, 0, 0, 1}}}); // no change, nothing to upload
    CHECK(model.dirtyChunks.empty());
}

VX_TEST("core.invalid_voxel_commands_change_nothing") {
    World world;
    const Uuid id = addModel(world, {40, 40, 40}); // capacity 64: 40..63 is allocated but out of bounds
    const VoxelModel before = modelOf(world, id);
    CHECK(!world.apply(SetVoxels{id, {{1, 1, 1, 3}, {40, 0, 0, 1}}}).ok);
    CHECK(!world.apply(SetVoxels{id, {{1, 1, 1, 3}, {0, 0, 0, 16}}}).ok);
    CHECK(!world.apply(SetVoxels{generateUuid(), {}}).ok);
    CHECK(!world.apply(ResizeModel{id, {0, 4, 4}, {}}).ok);
    CHECK(!world.apply(ResizeModel{id, {4, 4, kMaxModelDim + 1}, {}}).ok);
    CHECK(!world.apply(ResizeModel{id, {8, 8, 8}, {{6, 0, 0, 4, 1}}}).ok);
    CHECK(!world.apply(ResizeModel{generateUuid(), {8, 8, 8}, {}}).ok);
    CHECK(sameContents(modelOf(world, id), before));
    CHECK(modelOf(world, id).dirtyChunks.empty());
}

VX_TEST("core.resize_model_round_trip") {
    // Shrink, grow within the capacity, grow beyond it, and mixed axes.
    for (const glm::uvec3 dims : {glm::uvec3{17, 9, 21}, {60, 64, 50}, {70, 40, 40}, {10, 100, 45}, {1, 1, 1}}) {
        World world;
        const Uuid id = addModel(world, {40, 40, 40});
        VoxelModel& model = modelOf(world, id);
        std::mt19937 rng(11);
        std::vector<VoxelEdit> edits;
        for (int i = 0; i < 20000; ++i)
            edits.push_back({uint16_t(rng() % 40), uint16_t(rng() % 40), uint16_t(rng() % 40), uint8_t(rng() % 16)});
        mustApply(world, SetVoxels{id, edits});
        const VoxelModel before = model;

        const ApplyResult forward = mustApply(world, ResizeModel{id, dims, {}});
        CHECK(model.dims == dims);
        const VoxelModel after = model;
        for (uint32_t z = 0; z < dims.z; ++z)
            for (uint32_t y = 0; y < dims.y; ++y)
                for (uint32_t x = 0; x < dims.x; ++x) {
                    const uint8_t expected = x < 40 && y < 40 && z < 40 ? cellAt(before, x, y, z) : uint8_t{0};
                    CHECK(cellAt(model, x, y, z) == expected);
                }
        VoxelModel rebuilt = after;
        rebuildOccupancy(rebuilt);
        CHECK(rebuilt.occupancy == after.occupancy);

        const ApplyResult back = mustApply(world, forward.inverse);
        CHECK(sameContents(model, before));
        mustApply(world, back.inverse);
        CHECK(sameContents(model, after));
    }
}

VX_TEST("core.random_session_unwinds_to_the_start") {
    // The v2 undo stack in miniature: 300 random commands, then all inverses in reverse order.
    World world;
    const Uuid model = addModel(world, {48, 48, 48});
    std::vector<Uuid> ids;
    for (int i = 0; i < 5; ++i) ids.push_back(addEntity(world, "start", {Transform{}}));
    const WorldState start = capture(world);
    const VoxelModel startModel = modelOf(world, model);

    std::mt19937 rng(42);
    std::vector<Command> inverses;
    const auto pick = [&] { return ids[rng() % ids.size()]; };
    const auto coord = [&](uint32_t limit) { return uint16_t(rng() % limit); };
    int accepted = 0;
    for (int i = 0; i < 300; ++i) {
        const glm::uvec3 dims = modelOf(world, model).dims;
        Command command;
        switch (rng() % 7) {
        case 0: ids.push_back(generateUuid()); command = CreateEntity{ids.back(), {Name{"new"}, Transform{}}}; break;
        case 1: command = DestroyEntity{pick()}; break;
        case 2: command = SetComponent{pick(), Hierarchy{pick(), coord(9)}}; break;
        case 3: command = SetComponent{pick(), ActiveCamera{}}; break;
        case 4: command = RemoveComponent{pick(), rng() % kComponentTypeCount}; break;
        case 5: command = SetVoxels{model, {{coord(dims.x), coord(dims.y), coord(dims.z), uint8_t(rng() % 16)}}}; break;
        default: command = ResizeModel{model, {20 + coord(50), 20 + coord(50), 20 + coord(50)}, {}}; break;
        }
        ApplyResult result = world.apply(command);
        if (!result.ok) continue; // random commands may be invalid; those must have no effect
        ++accepted;
        inverses.push_back(std::move(result.inverse));
    }
    CHECK(accepted > 100);
    while (!inverses.empty()) {
        mustApply(world, inverses.back());
        inverses.pop_back();
    }
    CHECK(capture(world) == start);
    CHECK(sameContents(modelOf(world, model), startModel));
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
    const Uuid root = addEntity(world, "root", {Transform{{10, 0, 0}, quarterTurn, 2.0f}});
    const Uuid group = addEntity(world, "no transform", {Hierarchy{root, 0}});
    const Uuid leaf = addEntity(world, "leaf", {Hierarchy{group, 0}, Transform{{1, 0, 0}, {1, 0, 0, 0}, 1.0f}});
    propagateTransforms(world);
    const auto worldMatrix = [&](Uuid id) { return world.registry().get<WorldTransform>(world.find(id)).worldFromLocal; };

    const glm::vec3 position(worldMatrix(leaf)[3]);
    CHECK(glm::length(position - glm::vec3(10, 0, -2)) < 1e-5f); // +X turned to -Z, scaled by 2
    CHECK(!world.registry().all_of<WorldTransform>(world.find(group)));

    const Transform back = toTransform(worldMatrix(leaf));
    CHECK(std::abs(back.scale - 2.0f) < 1e-5f);
    CHECK(std::abs(glm::dot(back.rotation, quarterTurn)) > 0.9999f);

    mustApply(world, RemoveComponent{leaf, componentIndex<Transform>()});
    propagateTransforms(world);
    CHECK(!world.registry().all_of<WorldTransform>(world.find(leaf)));
}
