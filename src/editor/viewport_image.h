// The rendered image inside the viewport panel, and the mapping between it and the world.
#pragma once

#include "core/raycast.h"
#include "core/world.h"

#include <imgui.h>

#include <optional>

namespace vx::editor {

struct ViewportImage {
    ImVec2 min, max;           // on screen
    glm::uvec2 pixels{0};      // of the render image
    bool hovered = false;      // the mouse is on the image and not on something drawn over it
    bool hasCamera = false;
    Uuid cameraEntity;
    glm::mat4 worldFromCamera{1.0f}, cameraFromWorld{1.0f};
    float fovY = 1.0f;

    static ViewportImage of(const World& world, ImVec2 min, ImVec2 max, glm::uvec2 pixels);

    float aspect() const { return float(pixels.x) / float(pixels.y); }
    Ray rayAt(ImVec2 mouse) const;
    glm::uvec2 pixelAt(ImVec2 mouse) const; // inside the image
    std::optional<ImVec2> onScreen(glm::vec3 world) const; // nullopt: behind the camera
    void line(ImDrawList& list, glm::vec3 a, glm::vec3 b, ImU32 color, float thickness) const;
    void box(ImDrawList& list, glm::vec3 lo, glm::vec3 hi, ImU32 color, float thickness, const glm::mat4& worldFromLocal = glm::mat4(1.0f)) const;

private:
    ImVec2 project(glm::vec3 inCamera) const;
};

} // namespace vx::editor
