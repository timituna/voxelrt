#include "core/systems.h"

#include <algorithm>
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

// ---- copies of groups ---------------------------------------------------------------------------

namespace {

struct Expander {
    World& world;
    entt::registry& registry;
    SceneTree& tree;

    void bringUpToDate(Entity entity, const EntityRecord& record) {
        forEachComponentType([&]<class T>(std::type_identity<T>) {
            const T* wanted = componentOf<T>(record);
            if (!wanted) registry.remove<T>(entity);
            else if constexpr (std::is_empty_v<T>) registry.emplace_or_replace<T>(entity);
            else if (const T* now = registry.try_get<T>(entity); !now || !(*now == *wanted)) registry.emplace_or_replace<T>(entity, *wanted);
        });
    }

    void place(Entity entity, uint32_t parent, uint32_t depth) {
        if (tree.nodes.size() >= SceneTree::kMaxNodes) {
            tree.isCut = true;
            return;
        }
        const auto index = uint32_t(tree.nodes.size());
        tree.nodes.push_back({entity, parent, index + 1, depth});
        registry.emplace_or_replace<TreeNode>(entity, index);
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
    if (tree.structure == world.structure()) return;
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
}

// ---- where things are ---------------------------------------------------------------------------

glm::ivec3 gridOrigin(const entt::registry& registry, Entity group) {
    const WorldTransform* pose = registry.try_get<WorldTransform>(group);
    return pose ? glm::ivec3(glm::vec3(pose->worldFromLocal[3])) : glm::ivec3(0);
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
            if (volume) volumes.push_back({idOf(registry, entity), ref->definition, volume, gridOrigin(registry, entity), uint32_t(volumes.size())});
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
        if (!volume) return;
        for (const auto& [coord, chunk] : volume->chunks) count += chunk.cells.empty() ? 0 : 1;
    };
    add(&world.looseVoxels());
    for (const Uuid id : definitionsInUse(world)) add(world.volume(id));
    return count;
}

} // namespace vx
