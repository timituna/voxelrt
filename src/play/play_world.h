// The scene that runs while the user plays: a copy of the edited one (design v3 3.1, ADR-0038). Scripts and the
// simulation change it directly; Stop throws it away.
#pragma once

#include "core/input.h"
#include "core/systems.h"
#include "core/world.h"
#include "play/voxel_edits.h"

#include <memory>
#include <string_view>
#include <vector>

namespace vx::play {

// An object of the running scene, named by its PersistentId. When the object is gone, the name finds nothing.
using ObjectId = Uuid;

class PlayWorld {
public:
    explicit PlayWorld(const World& edited); // updateDerived() must have been called on it. Throws std::runtime_error if there is too much in it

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
    bool isIn(Entity entity, Entity group) const; // at any depth, or the group itself
    // What an id means that was stored with `from` in the editor: something in the same group, in the group around that,
    // and so on. So in linked copies, each one finds its own.
    Entity findFrom(Entity from, Uuid stored) const;
    // f(entity, pose) for everything that is not hidden, also what is in groups. In the order of the Scene panel.
    template <class F> void forEachShown(F&& f) const {
        for (const Uuid id : world_->sceneEntities()) show(find(id), glm::mat4(1.0f), f);
    }

    // ---- where things are ------------------------------------------------------------------------
    // As of now: also right after something was moved. Objects without a Transform have no pose.
    bool hasPose(Entity entity) const { return registry().all_of<Transform>(entity); }
    glm::mat4 pose(Entity entity) const;
    glm::mat4 parentPose(Entity entity) const;
    void setPose(Entity entity, const glm::mat4& worldFromLocal);
    void setLocalPose(Entity entity, const Transform& pose); // relative to the group it is in

    // ---- voxels (design v3 5.3) ------------------------------------------------------------------------
    // In the cells of a group, or in those of the world for the entry of the loose voxels. A change gives a group contents
    // of its own. Changes are collected; everything else sees them after finishEdits().
    MaterialNumber voxelAt(Entity entity, glm::ivec3 cell) const;
    void setVoxels(Entity entity, const CellBox& cells, MaterialNumber material); // in reach; kAir removes them
    void finishEdits() { edits_.finish(*world_); }
    std::size_t mixedChunks() const { return world_->mixedChunks() + edits_.mixedChunks(); } // that take memory, also for collected changes

    // ---- objects come and go ----------------------------------------------------------------------
    // A copy of a group definition, with everything in it. At the top level if there is no parent.
    Entity create(Uuid definition, const Transform& pose, Entity parent = entt::null);
    Uuid blueprintNamed(std::string_view name) const; // null: there is none
    std::size_t objectCount() const { return count_; }
    std::size_t objectsIn(Uuid definition) const; // how many create() would make; above SceneTree::kMaxNodes, only that it is more

    // Removed objects stay until removeNow(), so that nothing disappears while scripts are running.
    void remove(Entity entity);
    bool hasRemoved() const { return !removed_.empty(); }
    std::vector<Entity> removedOnes() const; // with everything in them, what is inside comes first
    void removeNow();

    // Phase 6: World::tree(), and the WorldTransform of everything.
    void updateDerived();

    // ---- phase 1 of this frame --------------------------------------------------------------------------
    void setInput(const InputState& state, float seconds) { input_ = state, seconds_ = seconds; }
    const InputState& input() const { return input_; }
    float seconds() const { return seconds_; } // that the frame lasts

private:
    struct Links { // a component of every object
        Entity parent{entt::null};
        std::vector<Entity> children;
    };
    struct Removed {}; // a tag: until removeNow()
    template <class F> void show(Entity entity, const glm::mat4& around, F&& f) const {
        if (registry().all_of<Disabled>(entity)) return;
        const Transform* const local = registry().try_get<Transform>(entity);
        const glm::mat4 pose = local ? around * toMatrix(*local) : around;
        f(entity, pose);
        for (const Entity child : registry().get<Links>(entity).children) show(child, pose, f);
    }
    Entity copyRecord(Uuid id, const std::vector<AnyComponent>& components, Entity parent);
    void fill(Entity group);

    std::unique_ptr<World> world_;
    VoxelEdits edits_;
    std::vector<Entity> removed_;
    std::size_t count_ = 0;
    uint64_t created_ = 0;
    InputState input_;
    float seconds_ = 0.0f;
    bool treeChanged_ = false;
};

} // namespace vx::play
