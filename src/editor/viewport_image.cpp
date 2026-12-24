#include "editor/viewport_image.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace vx::editor {
namespace {
constexpr float kNear = 0.05f; // lines are cut here, in voxels in front of the camera
}

ViewportImage ViewportImage::of(const World& world, ImVec2 min, ImVec2 max, glm::uvec2 pixels) {
    ViewportImage image{.min = min, .max = max, .pixels = glm::max(pixels, glm::uvec2(1))};
    const auto cameras = world.registry().view<const PersistentId, const Camera, const ActiveCamera, const WorldTransform>(entt::exclude<Disabled>);
    for (const auto [entity, id, camera, transform] : cameras.each()) { // at most one
        image.hasCamera = true;
        image.cameraEntity = id.value;
        image.worldFromCamera = transform.worldFromLocal;
        image.cameraFromWorld = glm::inverse(transform.worldFromLocal);
        image.fovY = camera.fovY;
    }
    return image;
}

Ray ViewportImage::rayAt(ImVec2 mouse) const {
    return cameraRay(worldFromCamera, fovY, aspect(), {(mouse.x - min.x) / (max.x - min.x), (mouse.y - min.y) / (max.y - min.y)});
}

glm::uvec2 ViewportImage::pixelAt(ImVec2 mouse) const {
    const auto along = [](float value, float lo, float hi, uint32_t size) {
        return uint32_t(std::clamp((value - lo) / (hi - lo) * float(size), 0.0f, float(size - 1)));
    };
    return {along(mouse.x, min.x, max.x, pixels.x), along(mouse.y, min.y, max.y, pixels.y)};
}

ImVec2 ViewportImage::project(glm::vec3 p) const {
    const float scale = 1.0f / (-p.z * std::tan(fovY * 0.5f));
    const float x = p.x * scale / aspect(), y = p.y * scale;
    return {min.x + (x * 0.5f + 0.5f) * (max.x - min.x), min.y + (0.5f - y * 0.5f) * (max.y - min.y)};
}

std::optional<ImVec2> ViewportImage::onScreen(glm::vec3 world) const {
    const glm::vec3 p(cameraFromWorld * glm::vec4(world, 1.0f));
    if (!hasCamera || p.z > -kNear) return std::nullopt;
    return project(p);
}

void ViewportImage::line(ImDrawList& list, glm::vec3 a, glm::vec3 b, ImU32 color, float thickness) const {
    if (!hasCamera) return;
    glm::vec3 from(cameraFromWorld * glm::vec4(a, 1.0f)), to(cameraFromWorld * glm::vec4(b, 1.0f));
    if (from.z > to.z) std::swap(from, to); // from = farther away
    if (from.z > -kNear) return;
    if (to.z > -kNear) to = glm::mix(from, to, (-kNear - from.z) / (to.z - from.z));
    list.AddLine(project(from), project(to), color, thickness);
}

void ViewportImage::box(ImDrawList& list, glm::vec3 lo, glm::vec3 hi, ImU32 color, float thickness, const glm::mat4& worldFromLocal) const {
    for (int axis = 0; axis < 3; ++axis) {
        const int u = (axis + 1) % 3, v = (axis + 2) % 3;
        for (int corner = 0; corner < 4; ++corner) {
            glm::vec3 a = lo;
            if (corner & 1) a[u] = hi[u];
            if (corner & 2) a[v] = hi[v];
            glm::vec3 b = a;
            b[axis] = hi[axis];
            line(list, glm::vec3(worldFromLocal * glm::vec4(a, 1.0f)), glm::vec3(worldFromLocal * glm::vec4(b, 1.0f)), color, thickness);
        }
    }
}

} // namespace vx::editor
