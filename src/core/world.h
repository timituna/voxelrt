// The World service (design 5.3): everything that belongs to the project, and the event queues.
#pragma once

#include "core/assets.h"
#include "core/commands.h"
#include "core/components.h"
#include "core/input.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vx {

// The loose voxels have an entity of their own, so that they can be picked and hidden. It always exists,
// stands at the origin of the world and cannot be moved, deleted or copied.
inline constexpr Uuid kLooseVoxels{0x100c017000004000ull, 0x8000000000000001ull};

struct GroupDefinition { // the contents of a group (ADR-0034): the scene has the same shape
    VoxelVolume voxels;
    std::vector<EntityRecord> children; // lights, cameras and inner groups, in the order of the Scene panel
    std::vector<AnyComponent> components; // of the group itself: see belongsToContents(). In AnyComponent order
    bool savedAsBlueprint = false;
    uint64_t structure = 0; // changes with the children and the components
    glm::ivec3 imageOffset{0}; // from its cells to those that place the images of materials: grouping does not move them
};
struct ScriptFile {}; // its name is its path below scripts/. The text is read when it is needed

struct Assets {
    AssetTable<GroupDefinition> groups; // when nothing uses one any more, UndoStack takes it out
    AssetTable<MaterialAsset> materials;
    AssetTable<ScriptFile> scripts;
    AssetTable<ImageAsset> images; // like the groups: UndoStack takes out those that no material uses any more
};

// Everything that is shown, depth first in the order of the Scene panel: later ones are drawn over earlier
// ones. Without the loose voxels. Derived by expandGroups().
struct SceneTree {
    static constexpr uint32_t kTopLevel = ~0u;
    struct Node {
        Entity entity;
        uint32_t parent; // the group it is in, as an index; or kTopLevel
        uint32_t end;    // the first node that is not inside this one
        uint32_t depth;  // 0 = in the scene itself
    };
    std::vector<Node> nodes;
    uint64_t structure = 0; // World::structure() when it was made
    bool isCut = false;     // there was more than kMaxNodes
    static constexpr std::size_t kMaxNodes = 200'000;
};

// Queued by World::apply, drained by World::events().update() at the end of phase 3 (design 4.5).
struct EntityDestroyed {
    Uuid id;
};

inline constexpr float kDefaultVoxelSize = 0.1f; // metres
inline constexpr float kDefaultGravity = 9.81f;  // metres per second squared

class World {
public:
    World();
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    const entt::registry& registry() const { return registry_; } // read access for everyone
    const Assets& assets() const { return assets_; } // read-only: changes go through apply()
    const VoxelVolume& looseVoxels() const { return loose_; }
    const std::vector<Uuid>& sceneEntities() const { return order_; } // those of the scene itself, in order
    const SceneTree& tree() const { return tree_; }
    float voxelSize() const { return voxelSize_; } // edge of one voxel in metres
    float gravity() const { return gravity_; }     // in metres per second squared
    const InputMap& input() const { return input_; } // what the keys mean during play
    Entity find(Uuid id) const; // entt::null if absent; also finds derived ones
    const VoxelVolume* volume(Uuid owner) const; // null = the loose voxels; nullptr if absent or missing

    const MaterialAsset* material(MaterialNumber number) const; // nullptr: no such material
    Uuid materialId(MaterialNumber number) const; // null: no such material
    MaterialNumber materialNumber(Uuid id) const; // of the Default material if there is no such one (any more)
    Uuid materialNamed(std::string_view name) const; // null: there is none
    // The lowest one from `from` on that no material had since the project was opened; 0 = none left.
    MaterialNumber nextMaterialNumber(uint32_t from = 1) const;
    uint64_t materialsRevision() const { return materialsRevision_; } // changes when any material does

    uint64_t structure() const { return structure_; } // changes when entities or groups come, go or change places
    std::size_t mixedChunks() const { return mixedChunks_; } // of all volumes: those that take memory

    // Phase 3: the only intent-driven write path. Validates first; a failed command changes nothing.
    ApplyResult apply(const Command& command);

    // For the renderer: the chunks of this volume that changed since the last call.
    std::vector<ChunkCoord> takeDirtyChunks(Uuid owner);

    // Derived-data and simulation systems only; never the editor.
    entt::registry& registryForSystems() { return registry_; }
    SceneTree& treeForSystems() { return tree_; }

    // ---- play mode (design v3 3.1) --------------------------------------------------------------
    // A World of its own to play in. It shares the voxels until one of the two changes them. In it everything that is
    // shown is an ordinary entity of the scene, also what is inside of groups, so each copy of a group can change by
    // itself; tree() says what is in what. updateDerived() must have been called before.
    std::unique_ptr<World> playCopy() const;
    bool isPlayCopy() const { return isPlayCopy_; }

    // For the systems of a play copy:
    Uuid ownDefinition(Entity group);       // a definition that no other group uses: a copy of it if necessary
    void setChunk(Uuid owner, ChunkCoord coord, Chunk chunk); // settled
    void addToScene(Uuid id) { order_.push_back(id); }
    void removeFromScene(Uuid id) { std::erase(order_, id); }
    void structureChanged() { structure_ = ++revision_; }
    void destroyInPlay(Entity entity); // with the definition that only it used

    entt::dispatcher& events() { return events_; }

private:
    ApplyResult applyOne(const CreateEntity& c);
    ApplyResult applyOne(const DestroyEntity& c);
    ApplyResult applyOne(const MoveEntity& c);
    ApplyResult applyOne(const SetComponent& c);
    ApplyResult applyOne(const RemoveComponent& c);
    ApplyResult applyOne(const EditVolume& c);
    ApplyResult applyOne(const CreateImage& c);
    ApplyResult applyOne(const DestroyImage& c);
    std::string checkMaterial(const MaterialAsset& value) const;
    ApplyResult applyOne(const CreateDefinition& c);
    ApplyResult applyOne(const DestroyDefinition& c);
    ApplyResult applyOne(const SaveBlueprint& c);
    ApplyResult applyOne(const CreateMaterial& c);
    ApplyResult applyOne(const DestroyMaterial& c);
    ApplyResult applyOne(const SetMaterial& c);
    ApplyResult applyOne(const RenameAsset& c);
    ApplyResult applyOne(const SetVoxelSize& c);
    ApplyResult applyOne(const SetGravity& c);
    ApplyResult applyOne(const SetInputMap& c);
    ApplyResult applyOne(const CreateScript& c);
    ApplyResult applyOne(const DestroyScript& c);

    VoxelVolume* editableVolume(Uuid owner);
    GroupDefinition* editableGroup(Uuid id); // nullptr if absent or missing
    Entity findInScene(Uuid id) const;       // entt::null for derived ones, too
    // The components that a command means: of an entity in a definition, or of the definition itself.
    std::vector<AnyComponent>* componentsIn(Uuid owner, Uuid id);

    // Empty string = the component may be stored on this entity (which may not exist yet).
    std::string check(Uuid owner, Uuid id, const AnyComponent& component) const;
    std::string check(Uuid owner, const EntityRecord& entity) const; // of a new entity
    std::size_t levelsIn(Uuid definition) const;
    std::size_t levelsAround(Uuid definition) const;
    std::string checkAll(Uuid owner, Uuid id, const std::vector<AnyComponent>& components) const; // each one, and that none is there twice
    std::string checkMaterials(const Chunk& chunk) const;            // all of them exist

    void changed(GroupDefinition& group) { group.structure = structure_ = ++revision_; }
    void onIdAdded(entt::registry& registry, Entity entity);
    void onIdRemoved(entt::registry& registry, Entity entity);

    std::unordered_map<Uuid, Entity> index_; // declared before registry_: signals fire until it is gone
    entt::registry registry_;
    std::vector<Uuid> order_;
    SceneTree tree_;
    VoxelVolume loose_;
    Assets assets_;
    std::vector<Uuid> materialIds_;    // by number
    std::vector<bool> numbersUsed_;    // since the project was opened
    float voxelSize_ = kDefaultVoxelSize, gravity_ = kDefaultGravity;
    InputMap input_ = defaultInput();
    bool isPlayCopy_ = false;
    std::unordered_set<Uuid> ownDefinitions_; // of a play copy
    std::size_t mixedChunks_ = 0;
    uint64_t revision_ = 0, structure_ = 0, materialsRevision_ = 0;
    entt::dispatcher events_;
};

// ---- read helpers -------------------------------------------------------------------------------

// An entity as commands name it.
struct EntityKey {
    Uuid owner; // null = the scene
    Uuid id;
    bool operator==(const EntityKey&) const = default;
};
EntityKey keyOf(const entt::registry& registry, Entity entity);
// The same for one of its components: what belongs to the contents of a group is named by its definition.
EntityKey keyOf(const World& world, Entity entity, std::size_t componentType);

// The entities of the scene (null) or of a definition; what is in a group is reached through its GroupRef.
std::vector<EntityRecord> recordsOf(const World& world, Uuid owner);
const EntityRecord* findRecord(const GroupDefinition& group, Uuid id);
template <class T> const T* componentOf(const std::vector<AnyComponent>& components) {
    for (const AnyComponent& component : components)
        if (const T* value = std::get_if<T>(&component)) return value;
    return nullptr;
}
template <class T> const T* componentOf(const EntityRecord& record) { return componentOf<T>(record.components); }

// Groups are in each other at most this deep. Everything that follows them into each other can rely on that.
inline constexpr std::size_t kMostLevels = 256;

// Definitions that belong to the project: used by the scene or saved as a blueprint, or used by such ones.
std::vector<Uuid> definitionsInUse(const World& world); // sorted
// The groups that use a definition, among those that belong to the project. Two or more are linked copies.
std::vector<EntityKey> groupsUsing(const World& world, Uuid definition);
std::unordered_map<Uuid, std::vector<EntityKey>> usersOfGroups(const World& world); // the same for all definitions
// Whether `definition` is `other` or contains it at any depth.
bool containsDefinition(const World& world, Uuid definition, Uuid other);

// The command that sets these cells of a volume (in reach; later ones win), given what it contains now.
EditVolume voxelEdit(const World& world, Uuid owner, std::span<const VoxelRun> runs);

// Whether an object or a definition of the project has this script.
bool isScriptUsed(const World& world, Uuid script);
bool isImageUsed(const World& world, Uuid image); // by the sky or a material, even if its layout does not show it

// How many voxels of the project have this material.
uint64_t voxelsWith(const World& world, MaterialNumber material);

Uuid idOf(const entt::registry& registry, Entity entity);
const std::string& nameOf(const entt::registry& registry, Entity entity);

// The component with the given AnyComponent index, or nullopt if the entity does not have it.
std::optional<AnyComponent> getComponent(const entt::registry& registry, Entity entity, std::size_t type);
bool hasComponent(const entt::registry& registry, Entity entity, std::size_t type);
AnyComponent defaultComponent(std::size_t type);

// Every AnyComponent that is the entity's own, in AnyComponent order: those that a group has from its definition are not.
std::vector<AnyComponent> snapshot(const entt::registry& registry, Entity entity);

} // namespace vx
