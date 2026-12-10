#include "core/systems.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <unordered_map>

namespace vx {

glm::mat4 localMatrix(const Transform& t) {
    glm::mat4 m = glm::translate(glm::mat4(1.0f), t.position);
    m *= glm::mat4_cast(t.rotation);
    return glm::scale(m, glm::vec3(t.scale));
}

void propagateTransforms(World& world) {
    entt::registry& reg = world.registryForSystems();
    std::unordered_map<Entity, glm::mat4> done;
    done.reserve(reg.storage<Transform>().size());

    // Resolves parents first; depth is bounded so a corrupt cycle cannot hang.
    auto resolve = [&](auto&& self, Entity e, int depth) -> glm::mat4 {
        if (auto it = done.find(e); it != done.end()) return it->second;
        glm::mat4 parent(1.0f);
        if (depth < 256 && reg.all_of<Hierarchy>(e)) {
            const Entity p = world.find(reg.get<Hierarchy>(e).parent);
            if (p != entt::null && reg.all_of<Transform>(p)) parent = self(self, p, depth + 1);
        }
        const glm::mat4 m = parent * localMatrix(reg.get<Transform>(e));
        done.emplace(e, m);
        return m;
    };

    for (const Entity e : reg.view<Transform>()) {
        reg.emplace_or_replace<WorldTransform>(e, WorldTransform{resolve(resolve, e, 0)});
    }
}

}  // namespace vx
