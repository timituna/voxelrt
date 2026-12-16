#include "core/world.h"
#include <glm/gtc/matrix_transform.hpp>

namespace vx {

namespace {

glm::mat4 composeLocal(const Transform& t) {
    glm::mat4 m = glm::translate(glm::mat4(1.0f), t.position);
    m *= glm::mat4_cast(glm::normalize(t.rotation));
    m = glm::scale(m, glm::vec3(t.scale));
    return m;
}

glm::mat4 computeWorldRecursive(
    Entity e,
    entt::registry& reg,
    const std::unordered_map<Uuid, Entity, UuidHash>& lookup,
    std::unordered_map<Entity, glm::mat4>& cache,
    int depth = 0)
{
    if (auto it = cache.find(e); it != cache.end()) return it->second;

    glm::mat4 local = reg.all_of<Transform>(e) ? composeLocal(reg.get<Transform>(e)) : glm::mat4(1.0f);
    glm::mat4 world = local;

    if (depth < 64 && reg.all_of<Hierarchy>(e)) {
        Uuid parentId = reg.get<Hierarchy>(e).parent;
        if (!parentId.isZero()) {
            if (auto pit = lookup.find(parentId); pit != lookup.end() && reg.valid(pit->second)) {
                world = computeWorldRecursive(pit->second, reg, lookup, cache, depth + 1) * local;
            }
        }
    }
    cache[e] = world;
    return world;
}

} // namespace

void propagateTransforms(entt::registry& registry) {
    std::unordered_map<Uuid, Entity, UuidHash> lookup;
    for (auto [e, pid] : registry.view<PersistentId>().each()) {
        lookup[pid.value] = e;
    }

    std::unordered_map<Entity, glm::mat4> cache;
    auto view = registry.view<Transform>();
    for (Entity e : view) {
        glm::mat4 world = computeWorldRecursive(e, registry, lookup, cache);
        registry.emplace_or_replace<WorldTransform>(e, WorldTransform{world});
    }
}

} // namespace vx