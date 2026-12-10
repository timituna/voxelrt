// Core tests: every command type round-trips (apply -> apply(inverse) -> world
// equals the original, design §9), voxel model bookkeeping, visit() coverage,
// transform propagation. No GPU needed.
#include <algorithm>
#include <map>
#include <random>
#include <string>
#include <tuple>

#include "core/reflect.h"
#include "core/systems.h"
#include "core/world.h"
#include "test.h"

using namespace vx;

namespace {

const Uuid kModel = uuidFromName("test/model");
const Uuid kRoot = uuidFromName("test/root");
const Uuid kChild = uuidFromName("test/child");
const Uuid kCamera = uuidFromName("test/camera");

gpu::Material mat(float r, float g, float b, float rough = 0.5f, float metal = 0.0f,
                  float opacity = 1.0f) {
    return gpu::Material{{r, g, b}, rough, metal, 0.0f, opacity};
}

// A small world touching every component type and a model with cubes.
void buildFixture(World& w) {
    VoxelModel m = makeVoxelModel({16, 16, 16});
    m.materials = {mat(1, 0, 0), mat(0, 1, 0), mat(0, 0, 1, 0.1f, 0.0f, 0.4f)};
    std::vector<VoxelEdit> edits;
    for (uint16_t i = 0; i < 10; ++i) edits.push_back({i, 0, i, static_cast<MaterialId>(i % 3)});
    applySetVoxels(m, edits);
    w.assets().create(std::move(m), AssetInfo{kModel, "model", {}, false});

    w.apply(CreateEntity{kRoot,
                         {Name{"root"}, Transform{{1, 2, 3}, {1, 0, 0, 0}, 1.0f},
                          VoxelModelRef{kModel}, Environment{}}});
    w.apply(CreateEntity{kChild,
                         {Name{"child"}, Hierarchy{kRoot, 0}, Transform{{0, 1, 0}, {1, 0, 0, 0}, 2.0f},
                          PointLight{{1, 0.5f, 0.2f}, 2.0f, 5.0f}, Disabled{}}});
    w.apply(CreateEntity{kCamera, {Name{"camera"}, Transform{}, Camera{}, ActiveCamera{},
                                   SunLight{}}});
}

// Worlds are equal when the same Uuids carry the same components and every
// model has the same dims, materials and set of cubes (cube order is free).
bool worldsEqual(const World& a, const World& b) {
    auto entities = [](const World& w) {
        std::map<Uuid, std::vector<AnyComponent>> out;
        for (const Entity e : w.registry().view<PersistentId>()) {
            out[w.registry().get<PersistentId>(e).value] = w.snapshot(e);
        }
        return out;
    };
    if (entities(a) != entities(b)) return false;
    bool same = true;
    size_t countA = 0;
    a.assets().forEach([&](auto, const AssetInfo& info, const VoxelModel& ma) {
        ++countA;
        const VoxelModel* mb = b.assets().get(b.assets().find(info.id));
        if (mb == nullptr || ma.dims != mb->dims || ma.materials != mb->materials) {
            same = false;
            return;
        }
        auto sorted = [](std::vector<Cube> v) {
            std::sort(v.begin(), v.end(), [](const Cube& x, const Cube& y) {
                return std::tie(x.position.x, x.position.y, x.position.z) <
                       std::tie(y.position.x, y.position.y, y.position.z);
            });
            return v;
        };
        if (sorted(ma.cubes) != sorted(mb->cubes)) same = false;
    });
    size_t countB = 0;
    b.assets().forEach([&](auto, const AssetInfo&, const VoxelModel&) { ++countB; });
    return same && countA == countB;
}

// apply(cmd) then apply(inverse) must restore the fixture; and the inverse's
// inverse must redo the command.
void roundTrip(const Command& cmd) {
    World w;
    buildFixture(w);
    World original;
    buildFixture(original);

    const ApplyResult done = w.apply(cmd);
    EXPECT(done.ok);
    if (!done.ok) {
        std::fprintf(stderr, "  apply failed: %s\n", done.error.c_str());
        return;
    }
    World after;
    buildFixture(after);
    EXPECT(after.apply(cmd).ok);
    EXPECT(!worldsEqual(w, original));  // the command changed something

    const ApplyResult undone = w.apply(done.inverse);
    EXPECT(undone.ok);
    EXPECT(worldsEqual(w, original));

    const ApplyResult redone = w.apply(undone.inverse);
    EXPECT(redone.ok);
    EXPECT(worldsEqual(w, after));
}

}  // namespace

VX_TEST(create_entity_round_trip) {
    roundTrip(CreateEntity{uuidFromName("new"), {Name{"new"}, Transform{{4, 5, 6}}}});
}

VX_TEST(destroy_entity_round_trip) {
    roundTrip(DestroyEntity{kChild});
    roundTrip(DestroyEntity{kCamera});  // empty tag components survive the snapshot
}

VX_TEST(set_component_round_trip) {
    roundTrip(SetComponent{kRoot, Transform{{9, 9, 9}, {0, 1, 0, 0}, 3.0f}});  // replace
    roundTrip(SetComponent{kRoot, SunLight{{1, 1, 0}, 5.0f}});                // add
    roundTrip(SetComponent{kRoot, Disabled{}});                                // add tag
}

VX_TEST(remove_component_round_trip) {
    roundTrip(RemoveComponent{kChild, componentIndex<PointLight>()});
    roundTrip(RemoveComponent{kChild, componentIndex<Disabled>()});
    roundTrip(RemoveComponent{kCamera, componentIndex<ActiveCamera>()});
}

VX_TEST(set_voxels_round_trip) {
    roundTrip(SetVoxels{kModel, {{1, 1, 1, 2}, {2, 0, 2, kAir}, {3, 0, 3, 0}, {1, 1, 1, 1}}});
    // Repeated edits of one cell must undo to the oldest value.
    roundTrip(SetVoxels{kModel, {{5, 5, 5, 0}, {5, 5, 5, 1}, {5, 5, 5, kAir}, {5, 5, 5, 2}}});
}

VX_TEST(resize_model_round_trip) {
    roundTrip(ResizeModel{kModel, {8, 8, 8}, {}});    // removes cubes at x,z >= 8
    roundTrip(ResizeModel{kModel, {32, 16, 16}, {}}); // grows
}

VX_TEST(set_material_round_trip) {
    roundTrip(SetMaterial{kModel, 1, mat(0.2f, 0.2f, 0.2f, 0.9f, 1.0f), false});  // replace
    roundTrip(SetMaterial{kModel, 3, mat(1, 1, 1), false});                       // append
}

VX_TEST(invalid_commands_change_nothing) {
    World w;
    buildFixture(w);
    World original;
    buildFixture(original);
    EXPECT(!w.apply(CreateEntity{kRoot, {}}).ok);                       // duplicate id
    EXPECT(!w.apply(DestroyEntity{uuidFromName("nobody")}).ok);
    EXPECT(!w.apply(SetComponent{kRoot, Hierarchy{kChild, 0}}).ok);    // cycle
    EXPECT(!w.apply(SetComponent{kRoot, Transform{{}, {1, 0, 0, 0}, 0.0f}}).ok);
    EXPECT(!w.apply(RemoveComponent{kRoot, componentIndex<Name>()}).ok);
    EXPECT(!w.apply(RemoveComponent{kRoot, componentIndex<Camera>()}).ok);
    EXPECT(!w.apply(SetVoxels{kModel, {{0, 0, 0, 1}, {99, 0, 0, 1}}}).ok);  // one bad edit
    EXPECT(!w.apply(SetVoxels{kModel, {{0, 0, 0, 7}}}).ok);                 // no such material
    EXPECT(!w.apply(SetMaterial{kModel, 2, {}, true}).ok);                  // still used
    EXPECT(!w.apply(SetComponent{kRoot, VoxelModelRef{uuidFromName("missing")}}).ok);
    EXPECT(worldsEqual(w, original));
}

VX_TEST(voxel_model_bookkeeping_matches_brute_force) {
    VoxelModel m = makeVoxelModel({40, 24, 40});  // rounds to 40, 24, 40
    EXPECT(m.dims == glm::uvec3(40, 24, 40));
    m.materials = {mat(1, 0, 0), mat(0, 1, 0), mat(0, 0, 1)};
    std::map<std::tuple<int, int, int>, MaterialId> truth;
    std::mt19937 rng(7);
    for (int round = 0; round < 40; ++round) {
        std::vector<VoxelEdit> edits;
        for (int i = 0; i < 200; ++i) {
            const uint16_t x = rng() % 40, y = rng() % 24, z = rng() % 40;
            const MaterialId material = rng() % 4 == 0 ? kAir : rng() % 3;
            edits.push_back({x, y, z, material});
        }
        applySetVoxels(m, edits);
        for (const VoxelEdit& e : edits) {
            if (e.material == kAir) {
                truth.erase({e.x, e.y, e.z});
            } else {
                truth[{e.x, e.y, e.z}] = e.material;
            }
        }
    }
    EXPECT(m.cubes.size() == truth.size());
    bool lookups = true;
    uint32_t occupiedCells = 0;
    for (uint32_t z = 0; z < 40; ++z) {
        for (uint32_t y = 0; y < 24; ++y) {
            for (uint32_t x = 0; x < 40; ++x) {
                const auto it = truth.find({x, y, z});
                const MaterialId expected = it == truth.end() ? kAir : it->second;
                if (materialAt(m, {x, y, z}) != expected) lookups = false;
                if (occupied(m, {x, y, z})) ++occupiedCells;
            }
        }
    }
    EXPECT(lookups);
    EXPECT(occupiedCells == truth.size());
    uint32_t brickTotal = 0;
    for (const uint32_t c : m.brickCounts) brickTotal += c;
    EXPECT(brickTotal == truth.size());
}

VX_TEST(entity_destroyed_is_queued_until_drained) {
    World w;
    buildFixture(w);
    int delivered = 0;
    struct Listener {
        int* count;
        void on(const EntityDestroyed&) { ++*count; }
    } listener{&delivered};
    w.events().sink<EntityDestroyed>().connect<&Listener::on>(listener);
    EXPECT(w.apply(DestroyEntity{kChild}).ok);
    EXPECT(delivered == 0);  // not immediate
    w.events().update();
    EXPECT(delivered == 1);
}

namespace {
struct FieldCounter {
    int fields = 0;
    template <class T, class... H>
    void operator()(const char*, T&, H...) { ++fields; }
};
}  // namespace

VX_TEST(visit_lists_fields) {
    using Counter = FieldCounter;
    Counter c;
    Transform t;
    visit(t, c);
    EXPECT(c.fields == 3);
    Disabled d;
    Counter tag;
    visit(d, tag);
    EXPECT(tag.fields == 0);
    EXPECT(componentName<PointLight>() == "PointLight");
}

VX_TEST(transforms_propagate_through_hierarchy) {
    World w;
    buildFixture(w);
    propagateTransforms(w);
    const Entity child = w.find(kChild);
    const glm::mat4 m = w.registry().get<WorldTransform>(child).worldFromLocal;
    // root at (1,2,3), child at (0,1,0) scale 2 -> child origin at (1,3,3).
    const glm::vec4 origin = m * glm::vec4(0, 0, 0, 1);
    EXPECT(glm::all(glm::lessThan(glm::abs(glm::vec3(origin) - glm::vec3(1, 3, 3)), glm::vec3(1e-5f))));
    const glm::vec4 unitX = m * glm::vec4(1, 0, 0, 0);
    EXPECT(std::abs(unitX.x - 2.0f) < 1e-5f);
}

int main() { return vxtest::runAll(); }
