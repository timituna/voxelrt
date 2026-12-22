// The World service (design 5.3): everything that belongs to the project, and the event queues.
#pragma once

#include "core/assets.h"
#include "core/commands.h"
#include "core/components.h"

#include <cstddef>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace vx {

// Queued by World::apply, drained by World::events().update() at the end of phase 3 (design 4.5).
struct EntityDestroyed {
    Uuid id;
};

inline constexpr float kDefaultVoxelSize = 0.1f; // metres

class World {
public:
    World();
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    const entt::registry& registry() const { return registry_; } // read access for everyone
    const Assets& assets() const { return assets_; } // read-only: changes go through apply()
    float voxelSize() const { return voxelSize_; }   // edge of one voxel in metres
    Entity find(Uuid id) const; // entt::null if absent

    // Phase 3: the only intent-driven write path. Validates first; a failed command changes nothing.
    ApplyResult apply(const Command& command);

    // For the renderer: the chunks of this model that changed since the last call.
    std::vector<ChunkCoord> takeDirtyChunks(AssetHandle<VoxelModel> model);

    // Derived-data and (later) simulation systems only; never the editor.
    entt::registry& registryForSystems() { return registry_; }

    entt::dispatcher& events() { return events_; }

private:
    ApplyResult applyOne(const CreateEntity& c);
    ApplyResult applyOne(const DestroyEntity& c);
    ApplyResult applyOne(const SetComponent& c);
    ApplyResult applyOne(const RemoveComponent& c);
    ApplyResult applyOne(const SetVoxels& c);
    ApplyResult applyOne(const ResizeModel& c);
    ApplyResult applyOne(const SetPaletteSlot& c);
    ApplyResult applyOne(const CreateModel& c);
    ApplyResult applyOne(const DestroyModel& c);
    ApplyResult applyOne(const CreateMaterial& c);
    ApplyResult applyOne(const DestroyMaterial& c);
    ApplyResult applyOne(const SetMaterial& c);
    ApplyResult applyOne(const RenameAsset& c);
    ApplyResult applyOne(const SetVoxelSize& c);

    VoxelModel* editableModel(Uuid id); // nullptr if absent or missing
    void touch(AssetInfo& info) { info.revision = ++revision_; }

    // Empty string = the component may be stored on entity `id` (which may not exist yet).
    std::string check(Uuid id, const AnyComponent& component) const;

    void onIdAdded(entt::registry& registry, Entity entity);
    void onIdRemoved(entt::registry& registry, Entity entity);

    std::unordered_map<Uuid, Entity> index_; // declared before registry_: signals fire until it is gone
    entt::registry registry_;
    Assets assets_;
    float voxelSize_ = kDefaultVoxelSize;
    uint64_t revision_ = 0;
    entt::dispatcher events_;
};

// ---- read helpers -------------------------------------------------------------------------------

std::vector<Uuid> entitiesUsing(const World& world, Uuid model);
struct PaletteUse {
    Uuid model;
    uint32_t slot;
};
std::vector<PaletteUse> palettesUsing(const World& world, Uuid material);

Uuid idOf(const entt::registry& registry, Entity entity);
const std::string& nameOf(const entt::registry& registry, Entity entity);

// The component with the given AnyComponent index, or nullopt if the entity does not have it.
std::optional<AnyComponent> getComponent(const entt::registry& registry, Entity entity, std::size_t type);
bool hasComponent(const entt::registry& registry, Entity entity, std::size_t type);
AnyComponent defaultComponent(std::size_t type);

// Every AnyComponent the entity has, in AnyComponent order.
std::vector<AnyComponent> snapshot(const entt::registry& registry, Entity entity);

// Children of every entity, keyed by parent id (null id = roots), sorted by (order, id). Scene-tree
// order is this map walked depth first.
using ChildIndex = std::unordered_map<Uuid, std::vector<Entity>>;
ChildIndex buildChildIndex(const entt::registry& registry);

} // namespace vx
