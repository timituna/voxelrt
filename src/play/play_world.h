// The scene that runs while the user plays: a copy of the edited one (design v3 3.1, ADR-0038). Scripts and the
// simulation change it directly; Stop throws it away.
#pragma once

#include "core/systems.h"
#include "core/world.h"

#include <memory>
#include <string_view>
#include <vector>

namespace vx::play {

// An object of the running scene, named by its PersistentId. When the object is gone, the name finds nothing.
using ObjectId = Uuid;

class PlayWorld {
public:
    explicit PlayWorld(const World& edited); // updateDerived() must have been called on it

    World& world() { return *world_; }
    const World& world() const { return *world_; }
    entt::registry& registry() { return world_->registryForSystems(); }
    const entt::registry& registry() const { return world_->registry(); }

    // ---- what is in what ------------------------------------------------------------------------
    Entity find(ObjectId id) const { return world_->find(id); } // entt::null if there is no such object (any more)
    ObjectId idOf(Entity entity) const { return vx::idOf(registry(), entity); }
    Entity parentOf(Entity entity) const; // the group it is in; entt::null at the top level
    std::vector<Entity> childrenOf(Entity entity) const; // entt::null: the top level. In the order of the Scene panel
    Entity findByName(std::string_view name, Entity inside = entt::null) const; // the first one, at any depth

    // ---- where things are ------------------------------------------------------------------------
    // As of now: also right after something was moved. Objects without a Transform have no pose.
    bool hasPose(Entity entity) const { return registry().all_of<Transform>(entity); }
    glm::mat4 pose(Entity entity) const;
    glm::mat4 parentPose(Entity entity) const;
    void setPose(Entity entity, const glm::mat4& worldFromLocal);
    void setLocalPose(Entity entity, const Transform& pose); // relative to the group it is in

    // ---- objects come and go ----------------------------------------------------------------------
    // A copy of a group definition, with everything in it. At the top level if there is no parent.
    Entity create(Uuid definition, const Transform& pose, Entity parent = entt::null);
    Uuid blueprintNamed(std::string_view name) const; // null: there is none
    std::size_t objectCount() const { return count_; }

    // Removed objects stay until removeNow(), so that nothing disappears while scripts are running.
    void remove(Entity entity);
    bool hasRemoved() const { return !removed_.empty(); }
    std::vector<Entity> removedOnes() const; // with everything in them, what is inside comes first
    void removeNow();

    // Phase 6: World::tree(), and the WorldTransform of everything.
    void updateDerived();

private:
    struct Links { // a component of every object
        Entity parent{entt::null};
        std::vector<Entity> children;
    };
    struct Removed {}; // a tag: until removeNow()
    Entity copyRecord(Uuid id, const std::vector<AnyComponent>& components, Entity parent);
    void fill(Entity group);

    std::unique_ptr<World> world_;
    std::vector<Entity> removed_;
    std::size_t count_ = 0;
    uint64_t created_ = 0;
    bool treeChanged_ = false;
};

} // namespace vx::play
