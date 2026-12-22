// The editor driven through ImGui's input queue, without a window or a renderer.
#include "test.h"

#include "app/scenes.h"
#include "core/systems.h"
#include "editor/editor.h"
#include "editor/launcher.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace vx;

namespace {

constexpr ImVec2 kDisplay{1600.0f, 900.0f};
constexpr float kFrameSeconds = 1.0f / 60.0f;

// ImGui with a display of a fixed size and no window: input goes in through its event queue.
class GuiSession {
public:
    GuiSession() {
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    }
    virtual ~GuiSession() { ImGui::DestroyContext(); }

    void frame() {
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = kDisplay;
        io.DeltaTime = kFrameSeconds;
        ImGui::NewFrame();
        draw();
        ImGui::Render();
        for (ImTextureData* texture : ImGui::GetPlatformIO().Textures) { // pretend to be a renderer
            if (texture->Status == ImTextureStatus_WantDestroy) texture->SetStatus(ImTextureStatus_Destroyed);
            else if (texture->Status != ImTextureStatus_OK) {
                texture->SetTexID(1);
                texture->SetStatus(ImTextureStatus_OK);
            }
        }
        afterFrame();
    }
    void frames(int count) {
        for (int i = 0; i < count; ++i) frame();
    }
    void moveTo(ImVec2 at) {
        ImGui::GetIO().AddMousePosEvent(at.x, at.y);
        frames(2);
    }
    void click(ImVec2 at, ImGuiMouseButton button = ImGuiMouseButton_Left) {
        moveTo(at);
        ImGui::GetIO().AddMouseButtonEvent(button, true);
        frames(2);
        ImGui::GetIO().AddMouseButtonEvent(button, false);
        frames(2);
    }
    void press(ImGuiKey key, ImGuiKey modifiers = ImGuiKey_None) {
        ImGuiIO& io = ImGui::GetIO();
        if (modifiers) io.AddKeyEvent(modifiers, true);
        io.AddKeyEvent(key, true);
        frame();
        io.AddKeyEvent(key, false);
        if (modifiers) io.AddKeyEvent(modifiers, false);
        frames(2);
    }
    void type(const char* text) {
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frames(2);
    }

protected:
    virtual void draw() = 0;
    virtual void afterFrame() {}
};

class EditorSession : public GuiSession {
public:
    EditorSession() {
        app::buildScene(world, app::SceneKind::Test);
        propagateTransforms(world);
        world.events().sink<EntityDestroyed>().connect<&editor::Editor::onEntityDestroyed>(editor);
        frames(5); // docking settles
        moveTo({kDisplay.x * 0.5f, kDisplay.y * 0.55f}); // over the image
    }

    void draw() override {
        editor::FrameInfo info;
        info.sceneTexture = 1;
        info.renderSize = {1280, 720};
        info.project = {.name = "Test", .path = "/test", .unsaved = history.hasUnsavedChanges(), .undo = {}, .redo = {}};
        if (history.canUndo()) info.project.undo = history.undoName();
        if (history.canRedo()) info.project.redo = history.redoName();
        output = editor.draw(world, info);
    }
    void afterFrame() override {
        for (const editor::Request request : output.requests) {
            if (request == editor::Request::Undo) history.undo(world);
            if (request == editor::Request::Redo) history.redo(world);
        }
        for (const Edit& edit : output.edits) CHECK(history.perform(world, edit).empty());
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
    UndoStack history;
    editor::Editor editor;
    editor::Output output; // of the last frame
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

VX_TEST("editor.delete_and_undo_by_keyboard") {
    EditorSession session;
    const auto names = [&] {
        std::vector<std::string> list;
        for (const auto [entity, name] : session.world.registry().view<const Name>().each()) list.push_back(name.value);
        std::sort(list.begin(), list.end());
        return list;
    };
    const auto before = names();
    session.click({63, 120}); // the third row: the sun
    CHECK(!session.editor.selection().isNull());
    session.press(ImGuiKey_Delete);
    CHECK(names().size() == before.size() - 1);
    CHECK(session.editor.selection().isNull());
    session.press(ImGuiKey_Z, ImGuiMod_Ctrl);
    CHECK(names() == before);
    session.press(ImGuiKey_Y, ImGuiMod_Ctrl);
    CHECK(names().size() == before.size() - 1);
}

// ---- launcher ----------------------------------------------------------------------------------------

namespace {
class LauncherSession : public GuiSession {
public:
    void draw() override {
        const editor::LauncherOutput now = launcher.draw(recent);
        if (now.open) output.open = now.open;
        if (now.create) output.create = now.create;
        if (now.forget) output.forget = now.forget;
        if (now.browse) output.browse = now.browse;
        if (now.useRecovery) output.useRecovery = now.useRecovery;
    }
    // Clicks at every place of a coarse grid until something happens.
    template <class Done> void clickUntil(const char* what, ImVec2 from, ImVec2 to, Done&& done) {
        for (float y = from.y; y < to.y; y += 9.0f)
            for (float x = from.x; x < to.x; x += 30.0f) {
                click({x, y});
                if (done()) return;
            }
        CHECK_MSG(false, "cannot find \"{}\"", what);
    }
    editor::Launcher launcher{"/home/someone"};
    std::vector<editor::LauncherProject> recent;
    editor::LauncherOutput output; // everything that was asked for so far
};
} // namespace

VX_TEST("editor.launcher") {
    LauncherSession session;
    session.recent = {{"Castle", "/p/castle", "2026-01-02 10:00", false}, {"Gone", "/p/gone", "2026-01-01 10:00", true}};
    session.frames(3);
    session.click({100, 95});
    CHECK(session.output.open == "/p/castle");
    session.output = {};
    session.click({100, 125}); // a missing project cannot be opened, only removed or located
    CHECK(!session.output.open);
    session.clickUntil("Remove from list", {900, 80}, {1160, 160}, [&] { return session.output.forget.has_value(); });
    session.output = {};
    session.clickUntil("Create project", {1185, 160}, {1300, 230}, [&] { return session.output.create.has_value(); });
    CHECK(session.output.create->location == "/home/someone" && !session.output.create->name.empty());
    CHECK(session.output.create->voxelSize == kDefaultVoxelSize);

    session.output = {};
    session.launcher.askAboutRecovery("Castle", "10:00", "10:03");
    session.frames(3);
    session.click({100, 95}); // the question is modal
    CHECK(!session.output.open);
    session.clickUntil("Automatic copy", {560, 440}, {900, 500}, [&] { return session.output.useRecovery.has_value(); });
    CHECK(*session.output.useRecovery);
}
