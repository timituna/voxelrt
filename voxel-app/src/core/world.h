#pragma once
#include <optional>
#include <unordered_map>
#include <vector>

#include <entt/entity/registry.hpp>
#include <entt/signal/dispatcher.hpp>

#include "core/assets.h"
#include "core/commands.h"
#include "core/components.h"
#include "core/uuid.h"

// The World service (design §5.3): entity-component registry + assets.
// Everyone reads it through const access; intent-driven writes go through
// apply(Command) only (phase 3). Derived-data systems use registryForSystems().
namespace vx {

// Phase-drained notification (design §4.5): enqueued in apply(), delivered by
// events().update() at the end of phase 3.
struct EntityDestroyed {
    Uuid id;
};

class World {
public:
    World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    const entt::registry& registry() const { return registry_; }
    AssetRegistry& assets() { return assets_; }
    const AssetRegistry& assets() const { return assets_; }
    Entity find(Uuid id) const;  // entt::null if absent

    ApplyResult apply(const Command& command);  // never partially applies

    // Derived-data and (later) simulation systems only; never the editor.
    entt::registry& registryForSystems() { return registry_; }
    entt::dispatcher& events() { return events_; }

    // Every saved/undoable component of an entity, in AnyComponent order.
    std::vector<AnyComponent> snapshot(Entity entity) const;
    std::optional<AnyComponent> component(Entity entity, std::size_t type) const;

private:
    ApplyResult applyOne(const CreateEntity& c);
    ApplyResult applyOne(const DestroyEntity& c);
    ApplyResult applyOne(const SetComponent& c);
    ApplyResult applyOne(const RemoveComponent& c);
    ApplyResult applyOne(const SetVoxels& c);
    ApplyResult applyOne(const ResizeModel& c);
    ApplyResult applyOne(const SetMaterial& c);

    std::string validateComponent(Entity entity, const AnyComponent& value) const;
    void emplace(Entity entity, const AnyComponent& value);
    void onIdConstruct(entt::registry& registry, Entity entity);
    void onIdDestroy(entt::registry& registry, Entity entity);

    entt::registry registry_;
    AssetRegistry assets_;
    entt::dispatcher events_;
    std::unordered_map<Uuid, Entity, UuidHash> index_;
};

}  // namespace vx
