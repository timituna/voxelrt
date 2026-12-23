#include "core/systems.h"

#include "core/water.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

namespace vx {

glm::mat4 toMatrix(const Transform& t) {
    glm::mat4 m = glm::mat4_cast(t.rotation);
    m[3] = glm::vec4(t.position, 1.0f);
    return m;
}

Transform toTransform(const glm::mat4& m) {
    return {glm::vec3(m[3]), glm::normalize(glm::quat_cast(glm::mat3(m)))};
}

glm::vec3 eulerDegrees(const glm::quat& rotation) {
    const glm::mat3 m = glm::mat3_cast(rotation);
    const float x = std::asin(std::clamp(-m[2][1], -1.0f, 1.0f));
    if (std::abs(m[2][1]) > 0.99999f) return glm::degrees(glm::vec3(x, std::atan2(-m[0][2], m[0][0]), 0.0f)); // straight up or down
    return glm::degrees(glm::vec3(x, std::atan2(m[2][0], m[2][2]), std::atan2(m[0][1], m[1][1]))) + 0.0f; // no "-0.0"
}

glm::quat fromEulerDegrees(glm::vec3 degrees) {
    const glm::vec3 angle = glm::radians(degrees);
    return glm::angleAxis(angle.y, glm::vec3(0, 1, 0)) * glm::angleAxis(angle.x, glm::vec3(1, 0, 0)) * glm::angleAxis(angle.z, glm::vec3(0, 0, 1));
}

// ---- copies of groups ---------------------------------------------------------------------------

namespace {

struct Expander {
    World& world;
    entt::registry& registry;
    SceneTree& tree;

    void bringUpToDate(Entity entity, const EntityRecord& record) {
        const bool isGroup = componentOf<GroupRef>(record) != nullptr;
        forEachComponentType([&]<class T>(std::type_identity<T>) {
            if (isGroup && kBelongsToContents<T>) return; // see takeContents()
            const T* wanted = componentOf<T>(record);
            if (!wanted) registry.remove<T>(entity);
            else if constexpr (std::is_empty_v<T>) registry.emplace_or_replace<T>(entity);
            else if (const T* now = registry.try_get<T>(entity); !now || !(*now == *wanted)) registry.emplace_or_replace<T>(entity, *wanted);
        });
    }

    // The components that a group has from its definition.
    void takeContents(Entity entity) {
        const GroupRef* ref = registry.try_get<GroupRef>(entity);
        const ContentsOf* had = registry.try_get<ContentsOf>(entity);
        if (!ref && !had) return;
        const GroupDefinition* group = ref ? world.assets().groups.get(ref->definition) : nullptr;
        if (had && group && had->definition == ref->definition && had->structure == group->structure) return;
        forEachComponentType([&]<class T>(std::type_identity<T>) {
            if constexpr (kBelongsToContents<T>) {
                const T* wanted = group ? componentOf<T>(group->components) : nullptr;
                if (!wanted) registry.remove<T>(entity);
                else if (const T* now = registry.try_get<T>(entity); !now || !(*now == *wanted)) registry.emplace_or_replace<T>(entity, *wanted);
            }
        });
        if (ref) registry.emplace_or_replace<ContentsOf>(entity, ref->definition, group ? group->structure : 0);
        else registry.remove<ContentsOf>(entity);
    }

    void place(Entity entity, uint32_t parent, uint32_t depth) {
        if (tree.nodes.size() >= SceneTree::kMaxNodes) {
            tree.isCut = true;
            return;
        }
        const auto index = uint32_t(tree.nodes.size());
        tree.nodes.push_back({entity, parent, index + 1, depth});
        registry.emplace_or_replace<TreeNode>(entity, index);
        takeContents(entity);
        if (const GroupRef* ref = registry.try_get<GroupRef>(entity)) {
            const Uuid copy = idOf(registry, entity), definition = ref->definition;
            const GroupDefinition* group = world.assets().groups.get(definition);
            for (std::size_t i = 0; group && !tree.isCut && i < group->children.size(); ++i) {
                const EntityRecord& record = group->children[i];
                const Uuid id = combine(copy, record.id);
                Entity child = world.find(id);
                if (child == entt::null) {
                    child = registry.create();
                    registry.emplace<PersistentId>(child, id);
                    registry.emplace<Derived>(child);
                }
                Derived& derived = registry.get<Derived>(child);
                const bool isCurrent = derived.definition == definition && derived.structure == group->structure;
                derived = {definition, record.id, copy, group->structure};
                if (!isCurrent) bringUpToDate(child, record);
                place(child, index, depth + 1);
            }
        }
        tree.nodes[index].end = uint32_t(tree.nodes.size());
    }
};

} // namespace

void expandGroups(World& world) {
    SceneTree& tree = world.treeForSystems();
    if (tree.structure == world.structure() || world.isPlayCopy()) return;
    entt::registry& registry = world.registryForSystems();
    registry.clear<TreeNode>();
    tree.nodes.clear();
    tree.isCut = false;
    Expander expander{world, registry, tree};
    for (const Uuid id : world.sceneEntities()) expander.place(world.find(id), SceneTree::kTopLevel, 0);
    tree.structure = world.structure();

    std::vector<Entity> gone; // everything that was not reached
    for (const Entity entity : registry.view<const Derived>(entt::exclude<TreeNode>)) gone.push_back(entity);
    registry.destroy(gone.begin(), gone.end());
}

void propagateTransforms(World& world) {
    entt::registry& registry = world.registryForSystems();
    const std::vector<SceneTree::Node>& nodes = world.tree().nodes;
    registry.clear<Hidden>();
    if (const Entity loose = world.find(kLooseVoxels); registry.all_of<Disabled>(loose)) registry.emplace<Hidden>(loose);

    if (world.isPlayCopy()) { // everything moves and turns with the group it is in (design v3 5.1)
        std::vector<glm::mat4> poses(nodes.size());
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const auto [entity, parent, end, depth] = nodes[i];
            const Transform* local = registry.try_get<Transform>(entity);
            poses[i] = parent == SceneTree::kTopLevel ? glm::mat4(1.0f) : poses[parent];
            if (local) poses[i] = poses[i] * toMatrix(*local);
            if (local || registry.all_of<GroupRef>(entity)) registry.emplace_or_replace<WorldTransform>(entity, poses[i]);
            else registry.remove<WorldTransform>(entity);
            if (registry.all_of<Disabled>(entity) || (parent != SceneTree::kTopLevel && registry.all_of<Hidden>(nodes[parent].entity)))
                registry.emplace<Hidden>(entity);
        }
        return;
    }

    std::vector<glm::ivec3> origins(nodes.size()); // of the groups
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto [entity, parent, end, depth] = nodes[i];
        const glm::ivec3 outer = parent == SceneTree::kTopLevel ? glm::ivec3(0) : origins[parent];
        const Transform* local = registry.try_get<Transform>(entity);
        if (registry.all_of<GroupRef>(entity)) {
            constexpr float kFarthest = 1e6f; // beyond it, floats cannot tell cells apart
            origins[i] = outer + (local ? glm::ivec3(glm::round(glm::clamp(local->position, -kFarthest, kFarthest))) : glm::ivec3(0));
            registry.emplace_or_replace<WorldTransform>(entity, glm::translate(glm::mat4(1.0f), glm::vec3(origins[i])));
        } else if (local) {
            glm::mat4 worldFromLocal = toMatrix(*local);
            worldFromLocal[3] += glm::vec4(outer, 0.0f);
            registry.emplace_or_replace<WorldTransform>(entity, worldFromLocal);
        } else {
            registry.remove<WorldTransform>(entity);
        }
        if (registry.all_of<Disabled>(entity) || (parent != SceneTree::kTopLevel && registry.all_of<Hidden>(nodes[parent].entity)))
            registry.emplace<Hidden>(entity);
    }
}

void updateDerived(World& world) {
    expandGroups(world);
    propagateTransforms(world);
    updateWater(world);
}

// ---- where things are ---------------------------------------------------------------------------

glm::ivec3 gridOrigin(const entt::registry& registry, Entity group) {
    const WorldTransform* pose = registry.try_get<WorldTransform>(group);
    return pose ? glm::ivec3(glm::round(glm::vec3(pose->worldFromLocal[3]))) : glm::ivec3(0);
}

bool isOnGrid(const glm::mat4& pose) {
    const glm::vec3 position(pose[3]);
    return glm::mat3(pose) == glm::mat3(1.0f) && position == glm::round(position);
}

Entity parentOf(const World& world, Entity entity) {
    const TreeNode* node = world.registry().try_get<TreeNode>(entity);
    if (!node) return entt::null;
    const uint32_t parent = world.tree().nodes[node->index].parent;
    return parent == SceneTree::kTopLevel ? Entity{entt::null} : world.tree().nodes[parent].entity;
}

glm::ivec3 parentOrigin(const World& world, Entity entity) {
    const Entity parent = parentOf(world, entity);
    return parent == entt::null ? glm::ivec3(0) : gridOrigin(world.registry(), parent);
}

bool isInside(const World& world, Entity entity, Entity group) {
    if (entity == group) return true;
    const TreeNode* node = world.registry().try_get<TreeNode>(entity);
    const TreeNode* outer = world.registry().try_get<TreeNode>(group);
    return node && outer && node->index >= outer->index && node->index < world.tree().nodes[outer->index].end;
}

std::vector<PlacedVolume> placedVolumes(const World& world, Uuid openGroup) {
    const entt::registry& registry = world.registry();
    const std::vector<SceneTree::Node>& nodes = world.tree().nodes;
    std::vector<PlacedVolume> volumes;
    if (!registry.all_of<Hidden>(world.find(kLooseVoxels))) volumes.push_back({kLooseVoxels, {}, &world.looseVoxels(), glm::ivec3(0), 0});

    uint32_t openFirst = 0, openEnd = 0;
    if (const Entity open = openGroup.isNull() ? Entity{entt::null} : world.find(openGroup); open != entt::null) {
        if (const TreeNode* node = registry.try_get<TreeNode>(open)) {
            openFirst = node->index;
            openEnd = nodes[node->index].end;
        }
    }
    const auto add = [&](uint32_t first, uint32_t end) {
        for (uint32_t i = first; i < end; ++i) {
            const Entity entity = nodes[i].entity;
            const GroupRef* ref = registry.try_get<GroupRef>(entity);
            if (!ref || registry.all_of<Hidden>(entity)) continue;
            const VoxelVolume* volume = world.volume(ref->definition);
            if (!volume) continue;
            const glm::mat4& pose = registry.get<WorldTransform>(entity).worldFromLocal;
            volumes.push_back({idOf(registry, entity), ref->definition, volume, gridOrigin(registry, entity), uint32_t(volumes.size()), pose, isOnGrid(pose),
                               world.assets().groups.get(ref->definition)->imageOffset});
        }
    };
    add(0, openFirst);
    add(openEnd, uint32_t(nodes.size()));
    add(openFirst, openEnd);
    return volumes;
}

Entity renderedSun(const World& world) {
    const entt::registry& registry = world.registry();
    for (const SceneTree::Node& node : world.tree().nodes)
        if (registry.all_of<SunLight, Transform>(node.entity) && !registry.all_of<Hidden>(node.entity)) return node.entity;
    return entt::null;
}

std::size_t mixedChunksInUse(const World& world) {
    std::size_t count = 0;
    const auto add = [&](const VoxelVolume* volume) {
        if (volume) count += countMixed(*volume);
    };
    add(&world.looseVoxels());
    for (const Uuid id : definitionsInUse(world)) add(world.volume(id));
    return count;
}

} // namespace vx
