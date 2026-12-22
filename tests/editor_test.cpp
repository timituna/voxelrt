// The editor driven through ImGui's input queue, without a window or a renderer.
#include "test.h"

#include "app/scenes.h"
#include "core/systems.h"
#include "editor/editor.h"

#include <imgui.h>

#include <cmath>

using namespace vx;

namespace {

constexpr ImVec2 kDisplay{1600.0f, 900.0f};
constexpr float kFrameSeconds = 1.0f / 60.0f;

class EditorSession {
public:
    EditorSession() {
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        app::buildScene(world, app::SceneKind::Test);
        propagateTransforms(world);
        for (int i = 0; i < 5; ++i) frame(); // docking settles
        io.AddMousePosEvent(kDisplay.x * 0.5f, kDisplay.y * 0.55f); // over the image
        frame();
    }
    ~EditorSession() { ImGui::DestroyContext(); }

    void frame() {
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = kDisplay;
        io.DeltaTime = kFrameSeconds;
        ImGui::NewFrame();
        editor::FrameInfo info;
        info.sceneTexture = 1;
        info.renderSize = {1280, 720};
        const editor::Output output = editor.draw(world, info);
        ImGui::Render();
        for (ImTextureData* texture : ImGui::GetPlatformIO().Textures) { // pretend to be a renderer
            if (texture->Status == ImTextureStatus_WantDestroy) texture->SetStatus(ImTextureStatus_Destroyed);
            else if (texture->Status != ImTextureStatus_OK) {
                texture->SetTexID(1);
                texture->SetStatus(ImTextureStatus_OK);
            }
        }
        for (const Command& command : output.commands) CHECK(world.apply(command).ok);
        world.events().update();
        propagateTransforms(world);
    }
    glm::vec3 cameraPosition() const {
        for (const auto [entity, transform] : world.registry().view<const WorldTransform, const ActiveCamera>().each())
            return glm::vec3(transform.worldFromLocal[3]);
        vxtest::failAt(__FILE__, __LINE__, "no active camera");
    }
    float distancePerSecond() { // over one frame
        const glm::vec3 before = cameraPosition();
        frame();
        return glm::distance(before, cameraPosition()) / kFrameSeconds;
    }

    World world;
    editor::Editor editor;
};

} // namespace

// The speed may depend on the speed setting and Shift only: not on time, looking around or scrolling.
VX_TEST("editor.flight_speed_is_constant") {
    EditorSession session;
    ImGuiIO& io = ImGui::GetIO();
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, true); // focuses the viewport
    for (int i = 0; i < 3; ++i) session.frame();
    io.AddKeyEvent(ImGuiKey_W, true);
    session.frame();
    const float start = session.distancePerSecond();
    CHECK_MSG(start > 1.0f, "the camera does not move: {}", start);

    const auto fly = [&](const char* what, auto&& input) {
        for (int i = 0; i < 300; ++i) {
            input(i);
            const float speed = session.distancePerSecond();
            CHECK_MSG(std::abs(speed - start) < 0.02f * start, "{}: {} units/s at first, {} after {} frames", what, start, speed, i);
        }
    };
    const glm::vec2 centre(kDisplay.x * 0.5f, kDisplay.y * 0.55f);
    fly("only moving", [](int) {});
    fly("looking around", [&](int i) { io.AddMousePosEvent(centre.x + 40.0f * std::sin(float(i) * 0.1f), centre.y); });
    fly("scrolling while looking", [&](int i) { if (i % 60 == 0) io.AddMouseWheelEvent(0.0f, -1.0f); });
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    fly("not looking", [](int) {});
    fly("scrolling", [&](int i) { if (i % 60 == 0) io.AddMouseWheelEvent(0.0f, -1.0f); });
}
