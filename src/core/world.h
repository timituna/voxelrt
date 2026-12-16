#pragma once
#include "core/assets.h"
#include "core/commands.h"
#include "core/components.h"
#include <unordered_map>

namespace vx {

class World {
public:
    World();

    const entt::registry& registry() const noexcept { return registry_; }
    entt::registry&       registryForSystems() noexcept { return registry_; }

    AssetRegistry&        assets() noexcept { return assets_; }
    const AssetRegistry&  assets() const noexcept { return assets_; }

    Entity                find(Uuid id) const noexcept;
    ApplyResult           apply(const Command& cmd);
    entt::dispatcher&     events() noexcept { return events_; }

private:
    void onConstructId(entt::registry& r, Entity e);
    void onDestroyId(entt::registry& r, Entity e);

    entt::registry                            registry_;
    AssetRegistry                             assets_;
    entt::dispatcher                          events_;
    std::unordered_map<Uuid, Entity, UuidHash> uuidToEntity_;
};

// Phase 6 derived system: Hierarchy + Transform -> WorldTransform
void propagateTransforms(entt::registry& registry);

} // namespace vx