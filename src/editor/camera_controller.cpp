// Fly camera (design F5). Runs in the UI phase and only emits SetComponent commands.
#include "core/systems.h"
#include "editor/panels.h"

#include <algorithm>
#include <cmath>

namespace vx::editor {
namespace {

constexpr float kRadiansPerPixel = 0.0035f;
constexpr float kFastFactor = 4.0f;
constexpr float kMaxUp = 0.999f; // stop just before looking straight up or down

glm::vec3 moveInput() {
    const auto axis = [](ImGuiKey positive, ImGuiKey negative) {
        return static_cast<float>(ImGui::IsKeyDown(positive)) - static_cast<float>(ImGui::IsKeyDown(negative));
    };
    return {axis(ImGuiKey_D, ImGuiKey_A), axis(ImGuiKey_E, ImGuiKey_Q), axis(ImGuiKey_S, ImGuiKey_W)};
}

// The transform the camera's parents contribute, or identity.
glm::mat4 parentMatrix(const entt::registry& registry, Entity entity) {
    const glm::mat4& worldFromLocal = registry.get<WorldTransform>(entity).worldFromLocal;
    return worldFromLocal * glm::inverse(toMatrix(registry.get<Transform>(entity)));
}

} // namespace

void updateFlyCamera(const PanelContext& c, bool imageHovered, bool viewportFocused) {
    const ImGuiIO& io = ImGui::GetIO();
    CameraControl& control = c.state.camera;

    if (imageHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) control.looking = true;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) control.looking = false;
    if (imageHovered && io.MouseWheel != 0.0f)
        control.speed = std::clamp(control.speed * std::pow(1.15f, io.MouseWheel), 0.5f, 5000.0f);

    const bool mayMove = (viewportFocused || control.looking) && !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt;
    glm::vec3 move = mayMove ? moveInput() : glm::vec3(0.0f);
    const glm::vec2 look = control.looking ? glm::vec2(io.MouseDelta.x, io.MouseDelta.y) : glm::vec2(0.0f);
    if (control.looking) ImGui::SetMouseCursor(ImGuiMouseCursor_None);
    if (move == glm::vec3(0.0f) && look == glm::vec2(0.0f)) return;

    const entt::registry& registry = c.world.registry();
    const auto cameras =
        registry.view<const Transform, const Camera, const ActiveCamera, const WorldTransform>(entt::exclude<Disabled>);
    for (const Entity entity : cameras) { // at most one
        const Transform& transform = cameras.get<const Transform>(entity);
        const glm::mat4 parent = parentMatrix(registry, entity);
        Transform pose = toTransform(parent * toMatrix(transform));

        const glm::quat yaw = glm::angleAxis(-look.x * kRadiansPerPixel, glm::vec3(0, 1, 0));
        const glm::quat pitch = glm::angleAxis(-look.y * kRadiansPerPixel, glm::vec3(1, 0, 0));
        glm::quat rotation = glm::normalize(yaw * pose.rotation * pitch);
        if (std::abs((rotation * glm::vec3(0, 0, -1)).y) > kMaxUp) rotation = glm::normalize(yaw * pose.rotation);
        pose.rotation = rotation;

        if (move != glm::vec3(0.0f)) {
            const float seconds = std::min(io.DeltaTime, 0.1f);
            const float speed = control.speed * (io.KeyShift ? kFastFactor : 1.0f);
            pose.position += pose.rotation * glm::normalize(move) * speed * seconds;
        }

        Transform local = toTransform(glm::inverse(parent) * toMatrix(pose));
        local.scale = transform.scale; // keep the exact value: moving must not drift the scale
        c.emit(SetComponent{idOf(registry, entity), local});
    }
}

} // namespace vx::editor
