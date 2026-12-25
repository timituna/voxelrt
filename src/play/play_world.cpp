#include "play/play_world.h"

#include <algorithm>
#include <format>
#include <map>
#include <stdexcept>
#include <type_traits>

namespace vx::play {

namespace {
const World& checked(const World& edited) { // the tree ends there, and what comes after it would not be found
    if (edited.tree().isCut)
        throw std::runtime_error(std::format("There are more than {} objects in the scene, counting what is in every copy of a group. That is too many to play it.", SceneTree::kMaxNodes));
    return edited;
}
} // namespace

PlayWorld::PlayWorld(const World& edited) : world_(checked(edited).playCopy()) {
    const std::vector<SceneTree::Node>& nodes = world_->tree().nodes;
    for (const SceneTree::Node& node : nodes) {
        const Entity parent = node.parent == SceneTree::kTopLevel ? Entity{entt::null} : nodes[node.parent].entity;
        registry().emplace<Links>(node.entity, parent, std::vector<Entity>{});
        if (parent != entt::null) registry().get<Links>(parent).children.push_back(node.entity);
    }
    count_ = nodes.size();
    updateDerived(); // so that scripts find everything in place from the beginning, also the water
}

// ---- what is in what ----------------------------------------------------------------------------------

Entity PlayWorld::parentOf(Entity entity) const {
    const Links* links = registry().try_get<Links>(entity);
    return links ? links->parent : Entity{entt::null};
}

std::vector<Entity> PlayWorld::childrenOf(Entity entity) const {
    if (entity != entt::null) {
        const Links* links = registry().try_get<Links>(entity);
        return links ? links->children : std::vector<Entity>{};
    }
    std::vector<Entity> all;
    for (const Uuid id : world_->sceneEntities()) all.push_back(find(id));
    return all;
}

Entity PlayWorld::findByName(std::string_view name, Entity inside) const {
    for (const Entity child : childrenOf(inside)) {
        if (nameOf(registry(), child) == name) return child;
        if (const Entity found = registry().all_of<GroupRef>(child) ? findByName(name, child) : Entity{entt::null}; found != entt::null) return found;
    }
    return entt::null;
}

bool PlayWorld::isIn(Entity entity, Entity group) const {
    while (entity != entt::null && entity != group) entity = parentOf(entity);
    return entity != entt::null;
}

Entity PlayWorld::findFrom(Entity from, Uuid stored) const {
    if (stored.isNull()) return entt::null;
    for (Entity group = from; group != entt::null; group = parentOf(group))
        if (const Entity inside = find(combine(idOf(group), stored)); inside != entt::null) return inside;
    return find(stored);
}

// ---- where things are -----------------------------------------------------------------------------------

glm::mat4 PlayWorld::pose(Entity entity) const {
    const Transform* local = registry().try_get<Transform>(entity);
    return local ? parentPose(entity) * toMatrix(*local) : parentPose(entity);
}

glm::mat4 PlayWorld::parentPose(Entity entity) const {
    const Entity parent = parentOf(entity);
    return parent == entt::null ? glm::mat4(1.0f) : pose(parent);
}

void PlayWorld::setPose(Entity entity, const glm::mat4& worldFromLocal) {
    if (parentOf(entity) == entt::null) return setLocalPose(entity, toTransform(worldFromLocal));
    setLocalPose(entity, toTransform(glm::inverse(parentPose(entity)) * worldFromLocal));
}

void PlayWorld::setLocalPose(Entity entity, const Transform& pose) {
    registry().emplace_or_replace<Transform>(entity, pose.position, glm::normalize(pose.rotation));
}

// ---- voxels ----------------------------------------------------------------------------------------------

MaterialNumber PlayWorld::voxelAt(Entity entity, glm::ivec3 cell) const {
    const GroupRef* const group = registry().try_get<GroupRef>(entity);
    return edits_.at(*world_, group ? group->definition : Uuid{}, cell);
}

void PlayWorld::setVoxels(Entity entity, const CellBox& cells, MaterialNumber material) {
    const bool isGroup = registry().all_of<GroupRef>(entity);
    const Uuid owner = isGroup ? world_->ownDefinition(entity) : Uuid{};
    if (!isGroup || !owner.isNull()) edits_.set(*world_, owner, cells, material); // a group whose file is missing stays empty
}

// ---- objects come and go -----------------------------------------------------------------------------------

Entity PlayWorld::copyRecord(Uuid id, const std::vector<AnyComponent>& components, Entity parent) {
    const Entity entity = registry().create();
    registry().emplace<PersistentId>(entity, id);
    registry().emplace<Links>(entity, parent, std::vector<Entity>{});
    for (const AnyComponent& component : components)
        std::visit([&]<class T>(const T& value) {
            if constexpr (std::is_empty_v<T>) registry().emplace_or_replace<T>(entity);
            else registry().emplace_or_replace<T>(entity, value);
        }, component);
    if (parent != entt::null) registry().get<Links>(parent).children.push_back(entity);
    else world_->addToScene(id);
    ++count_;
    return entity;
}

// Gives a new group what its definition says: components of its own, and what is in it.
void PlayWorld::fill(Entity group) {
    const GroupDefinition* contents = world_->assets().groups.get(registry().get<GroupRef>(group).definition);
    if (!contents) return;
    for (const AnyComponent& component : contents->components)
        std::visit([&]<class T>(const T& value) {
            if constexpr (!std::is_empty_v<T>) registry().emplace_or_replace<T>(group, value);
        }, component);
    const Uuid id = idOf(group);
    for (const EntityRecord& record : contents->children) {
        const Entity child = copyRecord(combine(id, record.id), record.components, group);
        if (registry().all_of<GroupRef>(child)) fill(child);
    }
}

Entity PlayWorld::create(Uuid definition, const Transform& pose, Entity parent) {
    // The same ids every time the scene is played: what happens may depend on them.
    constexpr Uuid kCreated{0x100c017000004000ull, 0x8000000000000003ull};
    const Uuid id = combine(kCreated, Uuid{0, ++created_});
    const Entity group = copyRecord(id, {Name{world_->assets().groups.info(definition)->name}, pose, GroupRef{definition}}, parent);
    fill(group);
    treeChanged_ = true;
    return group;
}

std::size_t PlayWorld::objectsIn(Uuid definition) const {
    std::map<Uuid, std::size_t> known; // a group can be in others very many times
    const auto count = [&](const auto& self, Uuid id) -> std::size_t {
        if (const auto it = known.find(id); it != known.end()) return it->second;
        std::size_t all = 1; // the group itself
        if (const GroupDefinition* const contents = world_->assets().groups.get(id))
            for (const EntityRecord& record : contents->children) {
                const GroupRef* const ref = componentOf<GroupRef>(record);
                all = std::min(all + (ref ? self(self, ref->definition) : 1), SceneTree::kMaxNodes + 1);
            }
        return known[id] = all;
    };
    return count(count, definition);
}

Uuid PlayWorld::blueprintNamed(std::string_view name) const {
    Uuid found;
    world_->assets().groups.forEach([&](AssetHandle<GroupDefinition>, const AssetInfo& info, const GroupDefinition& group) {
        if (group.savedAsBlueprint && info.name == name && (found.isNull() || info.id < found)) found = info.id;
    });
    return found;
}

void PlayWorld::remove(Entity entity) {
    if (registry().all_of<Removed>(entity)) return;
    registry().emplace<Removed>(entity);
    removed_.push_back(entity);
}

std::vector<Entity> PlayWorld::removedOnes() const {
    std::vector<Entity> all;
    const auto add = [&](const auto& self, Entity entity) -> void {
        for (const Entity child : registry().get<Links>(entity).children) self(self, child);
        all.push_back(entity);
    };
    for (const Entity entity : removed_) {
        Entity outer = parentOf(entity);
        while (outer != entt::null && !registry().all_of<Removed>(outer)) outer = parentOf(outer);
        if (outer == entt::null) add(add, entity); // otherwise it goes with the one it is in
    }
    return all;
}

void PlayWorld::removeNow() {
    if (removed_.empty()) return;
    const std::vector<Entity> all = removedOnes();
    for (const Entity entity : removed_) {
        const Entity parent = parentOf(entity);
        if (parent == entt::null) world_->removeFromScene(idOf(entity));
        else std::erase(registry().get<Links>(parent).children, entity);
    }
    for (const Entity entity : all) world_->destroyInPlay(entity);
    count_ -= all.size();
    removed_.clear();
    treeChanged_ = true;
}

void PlayWorld::updateDerived() {
    if (treeChanged_) {
        treeChanged_ = false;
        SceneTree& tree = world_->treeForSystems();
        tree.nodes.clear();
        registry().clear<TreeNode>();
        const auto place = [&](const auto& self, Entity entity, uint32_t parent, uint32_t depth) -> void {
            const auto index = uint32_t(tree.nodes.size());
            tree.nodes.push_back({entity, parent, index + 1, depth});
            registry().emplace<TreeNode>(entity, index);
            for (const Entity child : registry().get<Links>(entity).children) self(self, child, index, depth + 1);
            tree.nodes[index].end = uint32_t(tree.nodes.size());
        };
        for (const Uuid id : world_->sceneEntities()) place(place, find(id), SceneTree::kTopLevel, 0);
        world_->structureChanged();
        tree.structure = world_->structure();
    }
    vx::updateDerived(*world_);
}

} // namespace vx::play
