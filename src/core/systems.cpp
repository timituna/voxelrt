#include "core/systems.h"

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

glm::mat4 parentMatrix(const entt::registry& registry, Entity entity) {
    const Hierarchy* h = registry.try_get<Hierarchy>(entity);
    Uuid up = h ? h->parent : Uuid{};
    if (up.isNull()) return glm::mat4(1.0f);
    const auto parents = registry.view<const PersistentId>();
    for (const Entity candidate : parents) { // no index here: only World has one, and this is called rarely
        if (parents.get<const PersistentId>(candidate).value != up) continue;
        const WorldTransform* transform = registry.try_get<WorldTransform>(candidate);
        return transform ? transform->worldFromLocal : parentMatrix(registry, candidate);
    }
    return glm::mat4(1.0f);
}

Entity renderedSun(const World& world) {
    const entt::registry& registry = world.registry();
    for (const Entity entity : sceneOrder(registry)) {
        if (registry.all_of<SunLight, Transform>(entity) && !registry.all_of<Disabled>(entity)) return entity;
    }
    return entt::null;
}

} // namespace vx
