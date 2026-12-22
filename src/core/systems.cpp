#include "core/systems.h"

#include <vector>

#include <glm/gtc/matrix_transform.hpp>

namespace vx {

glm::mat4 toMatrix(const Transform& t) {
    glm::mat4 m = glm::mat4_cast(t.rotation);
    m[0] *= t.scale;
    m[1] *= t.scale;
    m[2] *= t.scale;
    m[3] = glm::vec4(t.position, 1.0f);
    return m;
}

Transform toTransform(const glm::mat4& m) {
    Transform t;
    t.position = glm::vec3(m[3]);
    t.scale = glm::length(glm::vec3(m[0]));
    t.rotation = glm::normalize(glm::quat_cast(glm::mat3(m) / t.scale));
    return t;
}

void propagateTransforms(World& world) {
    entt::registry& registry = world.registryForSystems();

    // WorldTransform exists exactly where Transform does.
    const auto stale = registry.view<WorldTransform>(entt::exclude<Transform>);
    registry.remove<WorldTransform>(stale.begin(), stale.end());

    struct Item {
        Entity entity;
        glm::mat4 parent;
    };
    const ChildIndex children = buildChildIndex(registry);
    std::vector<Item> stack;
    const auto pushChildren = [&](Uuid parent, const glm::mat4& worldFromParent) {
        const auto it = children.find(parent);
        if (it == children.end()) return;
        for (const Entity child : it->second) stack.push_back({child, worldFromParent});
    };

    pushChildren(Uuid{}, glm::mat4(1.0f));
    while (!stack.empty()) {
        const Item item = stack.back();
        stack.pop_back();
        glm::mat4 worldFromLocal = item.parent;
        if (const Transform* local = registry.try_get<Transform>(item.entity)) {
            worldFromLocal = item.parent * toMatrix(*local);
            registry.emplace_or_replace<WorldTransform>(item.entity, worldFromLocal);
        }
        pushChildren(idOf(registry, item.entity), worldFromLocal);
    }
}

std::vector<Entity> sceneOrder(const entt::registry& registry) {
    const ChildIndex children = buildChildIndex(registry);
    std::vector<Entity> order, stack;
    const auto pushChildren = [&](Uuid parent) {
        const auto it = children.find(parent);
        if (it != children.end()) stack.insert(stack.end(), it->second.rbegin(), it->second.rend());
    };
    pushChildren(Uuid{});
    while (!stack.empty()) {
        const Entity entity = stack.back();
        stack.pop_back();
        order.push_back(entity);
        pushChildren(idOf(registry, entity));
    }
    return order;
}

Entity renderedModel(const World& world) {
    const entt::registry& registry = world.registry();
    for (const Entity entity : sceneOrder(registry)) {
        if (!registry.all_of<VoxelModelRef, Transform>(entity) || registry.all_of<Disabled>(entity)) continue;
        if (world.assets().find(registry.get<VoxelModelRef>(entity).model).isValid()) return entity;
    }
    return entt::null;
}

Entity renderedSun(const World& world) {
    const entt::registry& registry = world.registry();
    for (const Entity entity : sceneOrder(registry)) {
        if (registry.all_of<SunLight, Transform>(entity) && !registry.all_of<Disabled>(entity)) return entity;
    }
    return entt::null;
}

} // namespace vx
