// The world model: commands and their inverses, reflection, assets, hierarchy (design 5).
#include "world_state.h"

#include "core/raycast.h"
#include "core/reflect.h"
#include "core/systems.h"

#include <concepts>
#include <limits>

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
    const auto first = assets.create(makeVoxelModel({4, 4, 4}), {.id = id, .name = "first"});
    CHECK(assets.find(id) == first && assets.count() == 1);
    CHECK(throwsInvalid([&] { assets.create({}, {.id = id, .name = "twice"}); }));
    assets.destroy(first);
    CHECK(assets.get(first) == nullptr);
    CHECK(assets.info(first) == nullptr);
    CHECK(!assets.find(id).isValid());
    const auto second = assets.create(makeVoxelModel({4, 4, 4}), {.id = generateUuid(), .name = "second"});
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

VX_TEST("core.set_voxels_round_trip") {
    World world;
    const Uuid id = addModel(world, {40, 33, 50});
    CHECK(modelOf(world, id).capacity == glm::uvec3(64, 64, 64));
    std::mt19937 rng(7);
    const auto randomRuns = [&](int count) {
        std::vector<VoxelRun> runs;
        for (int i = 0; i < count; ++i) {
            const auto x = uint16_t(rng() % 40);
            runs.push_back({x, uint16_t(rng() % 33), uint16_t(rng() % 50), uint8_t(rng() % 256), uint16_t(1 + rng() % (40u - x))});
        }
        return runs;
    };
    mustApply(world, SetVoxels{id, randomRuns(1000)});
    checkRoundTrip(world, SetVoxels{id, randomRuns(1000)});
    checkRoundTrip(world, SetVoxels{id, {{1, 2, 3, 4}, {1, 2, 3, 0}, {1, 2, 3, 201}}}); // one cell several times
    CHECK(cellAt(modelOf(world, id), 1, 2, 3) == 201);
}

VX_TEST("core.large_strokes_have_small_inverses") { // runs, not single voxels (design v2 5.2)
    World world;
    const Uuid id = addModel(world, {512, 16, 16});
    std::vector<VoxelRun> runs;
    for (uint16_t y = 0; y < 16; ++y)
        for (uint16_t z = 0; z < 16; ++z) runs.push_back({0, y, z, 1, 512});
    const ApplyResult result = mustApply(world, SetVoxels{id, runs});
    CHECK(countSolidCells(modelOf(world, id)) == 512 * 16 * 16);
    CHECK(std::get<SetVoxels>(result.inverse).runs.size() == 256);
}

VX_TEST("core.set_voxels_marks_exactly_the_touched_chunks") {
    World world;
    const Uuid id = addModel(world, {128, 128, 128});
    const auto dirty = [&] { return world.takeDirtyChunks(world.assets().models.find(id)); };
    dirty();
    mustApply(world, SetVoxels{id, {{0, 0, 0, 1}, {31, 31, 31, 1}, {32, 0, 0, 1}, {127, 127, 127, 2}, {0, 0, 1, 1}}});
    CHECK((dirty() == std::vector<ChunkCoord>{{0, 0, 0}, {1, 0, 0}, {3, 3, 3}}));
    CHECK(dirty().empty());
    mustApply(world, SetVoxels{id, {{0, 0, 0, 1}}}); // no change, nothing to upload
    CHECK(dirty().empty());
}

VX_TEST("core.invalid_voxel_commands_change_nothing") {
    World world;
    const Uuid id = addModel(world, {40, 40, 40}); // capacity 64: 40..63 is allocated but out of bounds
    const Uuid missing = generateUuid();
    mustApply(world, CreateModel{missing, "lost file", nullptr});
    world.takeDirtyChunks(world.assets().models.find(id));
    checkRejected(world, SetVoxels{id, {{1, 1, 1, 3}, {40, 0, 0, 1}}});
    checkRejected(world, SetVoxels{id, {{1, 1, 1, 3}, {30, 0, 0, 1, 11}}});
    checkRejected(world, SetVoxels{id, {{1, 1, 1, 3, 0}}});
    checkRejected(world, SetVoxels{generateUuid(), {}});
    checkRejected(world, SetVoxels{missing, {{0, 0, 0, 1}}});
    checkRejected(world, ResizeModel{.model = id, .dims = {0, 4, 4}});
    checkRejected(world, ResizeModel{.model = id, .dims = {4, 4, kMaxModelDim + 1}});
    checkRejected(world, ResizeModel{.model = id, .dims = {8, 8, 8}, .offset = {}, .restored = {{6, 0, 0, 1, 4}}});
    checkRejected(world, ResizeModel{.model = generateUuid(), .dims = {8, 8, 8}});
    CHECK(world.takeDirtyChunks(world.assets().models.find(id)).empty());
}

VX_TEST("core.resize_model_round_trip") {
    // Shrink, grow within the capacity, grow beyond it, and mixed axes; growing at either side.
    for (const glm::ivec3 offset : {glm::ivec3(0), {5, 0, 12}, {-7, 3, -40}, {100, 0, 0}}) {
        for (const glm::uvec3 dims : {glm::uvec3{17, 9, 21}, {60, 64, 50}, {70, 40, 40}, {10, 100, 45}, {1, 1, 1}}) {
            World world;
            const Uuid id = addModel(world, {40, 40, 40});
            std::mt19937 rng(11);
            std::vector<VoxelRun> runs;
            for (int i = 0; i < 20000; ++i)
                runs.push_back({uint16_t(rng() % 40), uint16_t(rng() % 40), uint16_t(rng() % 40), uint8_t(rng() % 16)});
            mustApply(world, SetVoxels{id, runs});
            const VoxelModel before = modelOf(world, id);
            checkRoundTrip(world, ResizeModel{.model = id, .dims = dims, .offset = offset});
            const VoxelModel& after = modelOf(world, id);
            CHECK(after.dims == dims);
            CHECK(after.pivot - before.pivot == offset); // so that nothing moves in the world
            for (int z = 0; z < int(dims.z); ++z)
                for (int y = 0; y < int(dims.y); ++y)
                    for (int x = 0; x < int(dims.x); ++x) {
                        const glm::ivec3 old = glm::ivec3(x, y, z) - offset;
                        const uint8_t expected = isInside(before, old) ? cellAt(before, uint32_t(old.x), uint32_t(old.y), uint32_t(old.z)) : uint8_t{0};
                        CHECK(cellAt(after, uint32_t(x), uint32_t(y), uint32_t(z)) == expected);
                    }
        }
    }
}

VX_TEST("core.raycast_finds_the_first_voxel") {
    VoxelModel model = makeVoxelModel({40, 33, 50});
    std::mt19937 rng(5);
    std::vector<VoxelRun> runs;
    for (int i = 0; i < 300; ++i) runs.push_back({uint16_t(rng() % 40), uint16_t(rng() % 33), uint16_t(rng() % 50), 1});
    applySetVoxels(model, runs);
    const auto uniform = [&](float lo, float hi) { return lo + (hi - lo) * float(rng() % 10000) / 10000.0f; };
    int hits = 0;
    for (int i = 0; i < 500; ++i) {
        const glm::vec3 origin(uniform(-30, 70), uniform(-30, 60), uniform(-30, 80)), target(uniform(0, 40), uniform(0, 33), uniform(0, 50));
        const Ray ray{origin, glm::normalize(target - origin)};
        std::optional<glm::ivec3> expected; // by brute force: march in tiny steps
        for (float t = 0.0f; t < 130.0f && !expected; t += 0.01f) {
            const glm::ivec3 cell(glm::floor(ray.origin + ray.direction * t));
            if (isInside(model, cell) && cellAt(model, uint32_t(cell.x), uint32_t(cell.y), uint32_t(cell.z))) expected = cell;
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
    CHECK(!raycast(model, {{-5, -5, -5}, {-1, 0, 0}}));
    CHECK(!raycast(makeVoxelModel({4, 4, 4}), {{-5, 2, 2}, {1, 0, 0}}));
    CHECK(!raycast(model, {{100, 5, 5}, {0, 1, 0}})); // parallel to the box, beside it
}

// ---- assets ----------------------------------------------------------------------------------------

VX_TEST("core.asset_commands_round_trip") {
    World world;
    const Uuid red = addMaterial(world, "Red", {.albedo = {1, 0, 0}});
    VoxelModel model = makeVoxelModel({30, 20, 10});
    model.pivot = {-4, 5, 60};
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
    VoxelModel voxels = makeVoxelModel({8, 8, 8});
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
    VoxelModel foreign = makeVoxelModel({4, 4, 4});
    foreign.palette[1] = unknown;
    checkRejected(world, CreateModel{unknown, "unknown material", encodeModel(foreign)});
}

VX_TEST("core.model_codec_round_trip") {
    std::mt19937 rng(3);
    for (const glm::uvec3 dims : {glm::uvec3{1, 1, 1}, {32, 32, 32}, {33, 1, 70}, {100, 64, 40}}) {
        VoxelModel model = makeVoxelModel(dims);
        model.pivot = {-5, 1000, int(dims.x / 2)};
        for (const uint32_t slot : {1u, 77u, 255u}) model.palette[slot] = generateUuid();
        std::vector<VoxelRun> runs;
        for (int i = 0; i < 200; ++i) {
            const auto x = uint16_t(rng() % dims.x);
            runs.push_back({x, uint16_t(rng() % dims.y), uint16_t(rng() % dims.z), uint8_t(rng() % 256), uint16_t(1 + rng() % (dims.x - x))});
        }
        applySetVoxels(model, runs);
        std::string error;
        const std::optional<VoxelModel> copy = decodeModel(*encodeModel(model), error);
        CHECK_MSG(copy, "{}", error);
        CHECK(sameContents(*copy, model) && copy->occupancy == model.occupancy && copy->usage == model.usage);
    }
    // Empty space costs nothing.
    CHECK(encodeModel(makeVoxelModel(glm::uvec3(512)))->size() < 200);
}

VX_TEST("core.model_codec_refuses_damaged_data") {
    VoxelModel model = makeVoxelModel({50, 40, 30});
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
        addModel(world, {48, 20, 33});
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
