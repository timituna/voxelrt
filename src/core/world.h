// The World service (design 5.3): owns the entity registry, the assets and the event queues.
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

class World {
public:
    World();
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    const entt::registry& registry() const { return registry_; } // read access for everyone
    AssetRegistry& assets() { return assets_; }
    const AssetRegistry& assets() const { return assets_; }
    Entity find(Uuid id) const; // entt::null if absent

    // Phase 3: the only intent-driven write path. Validates first; a failed command changes nothing.
    ApplyResult apply(const Command& command);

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

    // Empty string = the component may be stored on entity `id` (which may not exist yet).
    std::string check(Uuid id, const AnyComponent& component) const;

    void onIdAdded(entt::registry& registry, Entity entity);
    void onIdRemoved(entt::registry& registry, Entity entity);

    std::unordered_map<Uuid, Entity> index_; // declared before registry_: signals fire until it is gone
    entt::registry registry_;
    AssetRegistry assets_;
    entt::dispatcher events_;
};

// ---- read helpers over the registry -------------------------------------------------------------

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
