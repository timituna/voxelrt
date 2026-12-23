// The editor driven through ImGui's input queue, without a window or a renderer.
#include "world_state.h"

#include "app/scenes.h"
#include "core/raycast.h"
#include "core/systems.h"
#include "editor/actions.h"
#include "editor/editor.h"
#include "editor/launcher.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace vx;
using namespace vxtest;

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

// ---- tools -------------------------------------------------------------------------------------------

namespace {
// The editor with a stand-in for the renderer: it answers what is under a pixel two frames later, like the
// real one. The scene is a flat 40 x 8 x 40 plate seen from above, a second copy of it, and a light.
class ToolSession : public GuiSession {
public:
    ToolSession() {
        propagateTransforms(world);
        world.events().sink<EntityDestroyed>().connect<&editor::Editor::onEntityDestroyed>(editor);
        VoxelModel plate = makeVoxelModel({40, 8, 40});
        plate.pivot = {20, 8, 20};
        plate.palette[1] = addMaterial(world, "Grey");
        std::vector<VoxelRun> runs;
        for (uint16_t y = 0; y < 4; ++y)
            for (uint16_t z = 0; z < 40; ++z) runs.push_back({0, y, z, 1, 40});
        applySetVoxels(plate, runs);
        model = addModel(world, plate, "Plate");
        addEntity(world, "Camera", {Transform{{0, 60, 0}, glm::angleAxis(glm::radians(-90.0f), glm::vec3(1, 0, 0))}, Camera{1.0f, 1000.0f}, ActiveCamera{}});
        entity = addEntity(world, "Plate", {Transform{}, VoxelModelRef{model}});
        light = addEntity(world, "Light", {Transform{{10, 5, 10}, {1, 0, 0, 0}}, PointLight{}});
        propagateTransforms(world);
        frames(5);
        findImage();
        session = capture(world);
    }

    void draw() override {
        editor::FrameInfo info;
        info.sceneTexture = 1;
        info.renderSize = kRender;
        info.project = {.name = "Test", .path = "/test", .unsaved = history.hasUnsavedChanges(), .undo = {}, .redo = {}};
        if (history.canUndo()) info.project.undo = history.undoName();
        if (history.canRedo()) info.project.redo = history.redoName();
        if (questions.size() == 3) { // asked two frames ago
            if (questions.front()) info.pick = answer(*questions.front());
            questions.erase(questions.begin());
        }
        output = editor.draw(world, info);
        questions.push_back(output.pick);
    }
    void afterFrame() override {
        for (const editor::Request request : output.requests) {
            if (request == editor::Request::Undo) history.undo(world);
            if (request == editor::Request::Redo) history.redo(world);
        }
        for (const Edit& edit : output.edits) {
            const std::string error = history.perform(world, edit);
            CHECK_MSG(error.empty(), "{}: {}", edit.name, error);
        }
        world.events().update();
        propagateTransforms(world);
    }

    // Screen position of a point in the world, computed independently of the editor.
    ImVec2 screen(glm::vec3 p) const {
        const float scale = 1.0f / ((60.0f - p.y) * std::tan(0.5f)); // looking straight down, up = -z
        const ImVec2 size(imageMax.x - imageMin.x, imageMax.y - imageMin.y);
        return {imageMin.x + (p.x * scale / (size.x / size.y) * 0.5f + 0.5f) * size.x, imageMin.y + (p.z * scale * 0.5f + 0.5f) * size.y};
    }
    void drag(std::initializer_list<glm::vec3> path) {
        ImGuiIO& io = ImGui::GetIO();
        moveTo(screen(*path.begin()));
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frames(4);
        for (const glm::vec3 p : path) {
            io.AddMousePosEvent(screen(p).x, screen(p).y);
            frame();
        }
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frames(4);
    }
    const VoxelModel& plate(Uuid id = {}) const { return modelOf(world, id.isNull() ? model : id); }

    World world;
    UndoStack history;
    editor::Editor editor;
    editor::Output output;
    Uuid model, entity, light;
    WorldState session;
    ImVec2 imageMin, imageMax;

private:
    static constexpr glm::uvec2 kRender{1280, 720};

    void findImage() { // the image is the only thing drawn with a texture of this size
        for (const ImDrawList* list : ImGui::GetDrawData()->CmdLists)
            for (const ImDrawCmd& command : list->CmdBuffer) {
                if (command.ElemCount < 6) continue;
                for (unsigned i = 0; i + 5 < command.ElemCount; i += 6) {
                    const ImDrawVert& a = list->VtxBuffer[int(command.VtxOffset + list->IdxBuffer[int(command.IdxOffset + i)])];
                    const ImDrawVert& b = list->VtxBuffer[int(command.VtxOffset + list->IdxBuffer[int(command.IdxOffset + i + 2)])];
                    if (a.uv.x == 0.0f && a.uv.y == 0.0f && b.uv.x == 1.0f && b.uv.y == 1.0f) {
                        imageMin = a.pos;
                        imageMax = b.pos;
                    }
                }
            }
        CHECK(imageMax.x - imageMin.x > 400.0f);
    }
    editor::PickAnswer answer(const editor::PickQuestion& question) const {
        editor::PickAnswer result{.id = question.id, .pixel = question.pixel};
        float nearest = 1e9f;
        glm::mat4 camera(1.0f);
        for (const auto [e, pose] : world.registry().view<const WorldTransform, const ActiveCamera>().each()) camera = pose.worldFromLocal;
        const Ray ray = cameraRay(camera, 1.0f, float(kRender.x) / float(kRender.y), (glm::vec2(question.pixel) + 0.5f) / glm::vec2(kRender));
        for (const auto [e, id, ref, pose] : world.registry().view<const PersistentId, const VoxelModelRef, const WorldTransform>().each()) {
            const VoxelModel& m = modelOf(world, ref.model);
            const std::optional<VoxelHit> hit = raycast(m, {ray.origin - glm::vec3(pose.worldFromLocal[3]) + glm::vec3(m.pivot), ray.direction});
            if (!hit || hit->distance >= nearest) continue;
            nearest = hit->distance;
            result.entity = id.value;
            result.voxel = hit->cell;
            result.normal = hit->normal;
        }
        return result;
    }
    std::vector<std::optional<editor::PickQuestion>> questions;
};

// Cell (x, y, z) of the plate is at (x - 20, y - 8, z - 20) in the world. Its surface is at y = -4.
glm::vec3 onPlate(float x, float z) {
    return {x - 20.0f + 0.5f, -4.0f, z - 20.0f + 0.5f};
}
} // namespace

VX_TEST("editor.click_selects") {
    ToolSession s;
    s.click(s.screen(onPlate(5, 5)));
    s.frames(4);
    CHECK(s.editor.selection() == s.entity);
    s.click(s.screen({10, 5, 10})); // the light's icon is in front of the plate
    s.frames(4);
    CHECK(s.editor.selection() == s.light);
    s.click({s.imageMin.x + 5, s.imageMin.y + 5}); // sky
    s.frames(4);
    CHECK(s.editor.selection().isNull());
    CHECK(s.history.stepCount() == 0);
}

VX_TEST("editor.brushes") {
    ToolSession s;
    const Uuid red = addMaterial(s.world, "Red", {.albedo = {1, 0, 0}});
    s.editor.select(s.entity);
    const auto cell = [&](uint32_t x, uint32_t y, uint32_t z) { return s.plate().palette[cellAt(s.plate(), x, y, z)]; };

    // Place: one stroke is one layer and one undo step, without gaps although the mouse jumps.
    s.press(ImGuiKey_2);
    s.drag({onPlate(5, 10), onPlate(30, 10), onPlate(30, 20)});
    for (uint32_t x = 5; x <= 30; ++x) CHECK_MSG(cellAt(s.plate(), x, 4, 10) != 0, "gap at {}", x);
    for (uint32_t z = 10; z <= 20; ++z) CHECK(cellAt(s.plate(), 30, 4, z) != 0);
    CHECK(countSolidCells(s.plate()) == 40 * 40 * 4 + 26 + 10); // and nothing on top of itself
    CHECK(cell(5, 4, 10) == kDefaultMaterial);
    CHECK(s.history.stepCount() == 1 && s.history.undoName() == "Place voxels");

    // Erase: removes one layer, does not drill down.
    s.press(ImGuiKey_3);
    s.drag({onPlate(10, 30), onPlate(12, 30), onPlate(10, 30)});
    for (uint32_t x = 10; x <= 12; ++x) CHECK(cellAt(s.plate(), x, 3, 30) == 0 && cellAt(s.plate(), x, 2, 30) != 0);

    // Pick a material, then paint with another one: the shape stays.
    s.press(ImGuiKey_5);
    s.click(s.screen(onPlate(35, 35)));
    s.frames(4);
    s.press(ImGuiKey_2);
    s.click(s.screen(onPlate(35, 35)));
    s.frames(4);
    CHECK(cell(35, 4, 35) == cell(35, 3, 35));
    static_cast<void>(red);
    const std::size_t solid = countSolidCells(s.plate());
    s.press(ImGuiKey_4);
    s.drag({onPlate(2, 2), onPlate(20, 2)});
    CHECK(countSolidCells(s.plate()) == solid);

    while (s.history.canUndo()) s.press(ImGuiKey_Z, ImGuiMod_Ctrl);
    WorldState now = capture(s.world);
    now.materials.erase(red);
    CHECK(now == s.session);
}

VX_TEST("editor.box_tools") { // E14
    ToolSession s;
    const Uuid red = addMaterial(s.world, "Red", {.albedo = {1, 0, 0}});
    const WorldState before = capture(s.world);
    s.editor.select(s.entity);
    ImGuiIO& io = ImGui::GetIO();
    // Drags from one cell to another; with Shift the mouse then goes up or down from there.
    const auto drag = [&](glm::vec3 from, glm::vec3 to, float up) {
        s.moveTo(s.screen(from));
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        s.frames(4);
        s.moveTo(s.screen(to));
        io.AddKeyEvent(ImGuiMod_Shift, true);
        s.frame();
        to.y += up;
        s.moveTo(s.screen(to));
        io.AddKeyEvent(ImGuiMod_Shift, false);
        s.frame();
    };
    const auto release = [&] {
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        s.frames(4);
    };
    const std::size_t solid = countSolidCells(s.plate());

    s.press(ImGuiKey_6);
    drag(onPlate(15, 12), onPlate(10, 20), 3.0f); // backwards is fine, too
    CHECK(capture(s.world) == before);            // nothing happens until the button is released
    release();
    CHECK_MSG(countSolidCells(s.plate()) == solid + 6 * 9 * 4, "{} new voxels", countSolidCells(s.plate()) - solid);
    CHECK(cellAt(s.plate(), 10, 4, 12) != 0 && cellAt(s.plate(), 15, 7, 20) != 0);
    CHECK(s.history.stepCount() == 1 && s.history.undoName() == "Fill box");

    s.press(ImGuiKey_7);
    drag(onPlate(30, 30), onPlate(35, 31), -2.0f);
    release();
    CHECK(countSolidCells(s.plate()) == solid + 6 * 9 * 4 - 6 * 2 * 3);
    CHECK(cellAt(s.plate(), 30, 1, 30) == 0 && cellAt(s.plate(), 30, 0, 30) != 0);
    CHECK(s.history.stepCount() == 2 && s.history.undoName() == "Erase box");

    const WorldState now = capture(s.world);
    drag(onPlate(2, 2), onPlate(8, 8), 0.0f); // Esc gives up
    s.press(ImGuiKey_Escape);
    release();
    CHECK(capture(s.world) == now);

    s.press(ImGuiKey_6);
    drag(onPlate(35, 5), {200, -4, 5}, 0.0f); // ends at the edge of the model
    release();
    CHECK(cellAt(s.plate(), 39, 4, 5) != 0);
    for (int i = 0; i < 3; ++i) s.press(ImGuiKey_Z, ImGuiMod_Ctrl);
    CHECK(capture(s.world) == before);
    static_cast<void>(red);
}

VX_TEST("editor.brushes_change_only_the_selected_entity") {
    ToolSession s;
    VoxelModel cube = makeVoxelModel({6, 6, 6});
    cube.pivot = {3, 0, 3};
    const Uuid empty = addModel(s.world, cube, "Empty");
    const Uuid other = addEntity(s.world, "Other", {Transform{{-10, -4, 0}, {1, 0, 0, 0}}, VoxelModelRef{empty}});
    s.frame();
    const WorldState before = capture(s.world);

    s.press(ImGuiKey_2);
    s.click(s.screen(onPlate(30, 30))); // nothing is selected
    s.frames(4);
    CHECK(capture(s.world) == before);

    s.editor.select(other); // an empty model: the first voxels go on the floor of its box
    s.click(s.screen(onPlate(30, 30))); // outside the box
    s.frames(4);
    CHECK(capture(s.world) == before);
    s.click(s.screen({-9.5f, -4.0f, 0.5f}));
    s.frames(4);
    CHECK(countSolidCells(modelOf(s.world, empty)) == 1 && cellAt(modelOf(s.world, empty), 3, 0, 3) != 0);

    const WorldState placed = capture(s.world);
    s.click(s.screen(onPlate(30, 30))); // now the plate is clicked, but it is not selected
    s.frames(4);
    CHECK(capture(s.world) == placed);
}

VX_TEST("editor.the_edge_of_a_model") { // nothing is placed outside, and the way out is offered
    ToolSession s;
    s.editor.select(s.entity);
    s.press(ImGuiKey_2);
    for (int i = 0; i < 6; ++i) { // from height 4 to 8, then twice at the edge
        s.click(s.screen({0.5f, -4.0f + float(std::min(i, 4)), 0.5f}));
        s.frames(4);
    }
    CHECK(countSolidCells(s.plate()) == 40 * 40 * 4 + 4 && cellAt(s.plate(), 20, 7, 20) != 0);
    CHECK(s.history.stepCount() == 4);
}

VX_TEST("editor.gizmo_moves_models_by_whole_voxels") {
    ToolSession s;
    s.editor.select(s.entity);
    s.frames(3);
    const auto position = [&](Uuid id) { return s.world.registry().get<Transform>(s.world.find(id)).position; };
    // The x arrow starts at the pivot and points right.
    const ImVec2 pivot = s.screen({0, 0, 0});
    const auto dragArrow = [&](float pixels) {
        ImGuiIO& io = ImGui::GetIO();
        const float grab = (s.imageMax.x - s.imageMin.x) * 0.03f;
        s.moveTo({pivot.x + grab, pivot.y});
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        s.frames(2);
        for (int i = 1; i <= 10; ++i) {
            io.AddMousePosEvent(pivot.x + grab + pixels * float(i) / 10.0f, pivot.y + 3.0f);
            s.frame();
            const glm::vec3 p = position(s.editor.selection());
            CHECK(p.y == 0.0f && p.z == 0.0f);
            if (s.editor.selection() == s.entity) CHECK(p.x == std::round(p.x));
        }
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        s.frames(3);
    };
    const float voxel = s.screen({1, 0, 0}).x - pivot.x;
    dragArrow(voxel * 7.2f);
    CHECK_MSG(position(s.entity).x == 7.0f, "{}", position(s.entity).x);
    CHECK(s.history.stepCount() == 1);
    s.press(ImGuiKey_Z, ImGuiMod_Ctrl);
    CHECK(position(s.entity) == glm::vec3(0.0f));
    CHECK(s.editor.selection() == s.entity); // the drag did not count as a click

    // Lights move freely, and a child of a turned parent goes where the arrow points.
    const Uuid parent = addEntity(s.world, "Turned", {Transform{{0, 0, 0}, glm::angleAxis(glm::radians(90.0f), glm::vec3(0, 1, 0))}});
    const Uuid child = addEntity(s.world, "Child", {Hierarchy{parent, 0}, Transform{}, VoxelModelRef{s.model}});
    s.editor.select(child);
    s.frames(3);
    ImGuiIO& io = ImGui::GetIO();
    s.moveTo({pivot.x + (s.imageMax.x - s.imageMin.x) * 0.03f, pivot.y});
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    s.frames(2);
    io.AddMousePosEvent(io.MousePos.x + voxel * 5.0f, pivot.y);
    s.frames(3);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    s.frames(3);
    CHECK(glm::distance(glm::vec3(s.world.registry().get<WorldTransform>(s.world.find(child)).worldFromLocal[3]), glm::vec3(5, 0, 0)) < 1e-3f);
    CHECK_MSG(glm::distance(position(child), glm::vec3(0, 0, 5)) < 1e-3f, "{} {} {}", position(child).x, position(child).y, position(child).z);
}

// ---- actions -----------------------------------------------------------------------------------------

namespace {
struct ActionFixture {
    ActionFixture() {
        app::buildScene(world, app::SceneKind::Models);
        propagateTransforms(world);
    }
    void perform(const char* name, std::vector<Command> commands) {
        const std::string error = history.perform(world, {name, std::move(commands), 0, true});
        CHECK_MSG(error.empty(), "{}: {}", name, error);
        propagateTransforms(world);
    }
    Uuid entity(std::string_view name) const {
        for (const Entity e : sceneOrder(world.registry()))
            if (nameOf(world.registry(), e) == name) return idOf(world.registry(), e);
        failAt(__FILE__, __LINE__, "no such entity");
    }
    Uuid modelOfEntity(Uuid id) const { return world.registry().get<VoxelModelRef>(world.find(id)).model; }
    Uuid material(std::string_view name) const {
        Uuid found;
        world.assets().materials.forEach([&](auto, const AssetInfo& info, const MaterialAsset&) { if (info.name == name) found = info.id; });
        return found;
    }
    World world;
    UndoStack history;
};
} // namespace

VX_TEST("editor.sun_angles") {
    const auto near = [](float a, float b) { return std::abs(a - b) < 0.01f; };
    for (const editor::SunAngles angles : {editor::SunAngles{0.0f, 0.0f}, {90.0f, 30.0f}, {210.0f, 75.0f}, {359.0f, -20.0f}}) {
        const editor::SunAngles back = editor::sunAngles(editor::towardsSun(angles));
        CHECK(near(back.direction, angles.direction) && near(back.height, angles.height));
        const glm::quat rotation = editor::sunRotation(angles);
        CHECK(glm::distance(rotation * glm::vec3(0, 0, 1), editor::towardsSun(angles)) < 1e-5f); // the light travels along -z
        CHECK(std::abs((rotation * glm::vec3(1, 0, 0)).y) < 1e-5f);                              // not tilted sideways
    }
    CHECK(glm::distance(editor::towardsSun({90.0f, 0.0f}), glm::vec3(1, 0, 0)) < 1e-5f);

    // Below a rotated parent the sun still ends up where it was asked to.
    World world;
    const Uuid parent = addEntity(world, "Parent", {Transform{{1, 2, 3}, glm::angleAxis(1.0f, glm::normalize(glm::vec3(1, 2, 0)))}});
    const Uuid sun = addEntity(world, "Sun", {Hierarchy{parent, 0}, Transform{{4, 5, 6}, {1, 0, 0, 0}}, SunLight{}});
    propagateTransforms(world);
    const Transform turned = editor::sunTurnedTo(world, sun, {120.0f, 40.0f});
    CHECK(turned.position == glm::vec3(4, 5, 6));
    CHECK(world.apply(SetComponent{sun, turned}).ok);
    propagateTransforms(world);
    const glm::vec3 towards(world.registry().get<WorldTransform>(world.find(sun)).worldFromLocal[2]);
    CHECK(glm::distance(towards, editor::towardsSun({120.0f, 40.0f})) < 1e-5f);
}

// The sun has no position: the rings in the middle of the scene turn it, wherever the entity is.
VX_TEST("editor.sun_is_turned_not_moved") {
    ToolSession session;
    const Transform before{{500, 0, 0}, editor::sunRotation({45.0f, 50.0f})}; // far outside the image
    const Uuid sun = addEntity(session.world, "Sun", {before, SunLight{}});
    session.editor.select(sun);
    session.frames(3);
    const auto now = [&] { return session.world.registry().get<Transform>(session.world.find(sun)); };

    // The ring around the vertical axis is a circle in this view from above.
    for (float radius = 2.0f; radius < 30.0f && now() == before; radius += 0.4f) {
        const auto at = [&](float degrees) { return glm::vec3(std::cos(glm::radians(degrees)), 0, std::sin(glm::radians(degrees))) * radius; };
        session.drag({at(200), at(205), at(210), at(215), at(220), at(225), at(230)});
        session.editor.select(sun);
    }
    CHECK(now() != before);
    CHECK(now().position == before.position);
    const editor::SunAngles angles = editor::sunAngles(now().rotation * glm::vec3(0, 0, 1));
    CHECK_MSG(std::abs(angles.height - 50.0f) < 0.1f && std::abs(angles.direction - 45.0f) > 15.0f, "direction {}, height {}", angles.direction, angles.height);
    CHECK(session.history.undoName() == "Turn \"Sun\"");
    session.history.undo(session.world); // one drag, one step
    CHECK(now() == before);
}

VX_TEST("editor.make_unique") {
    ActionFixture f;
    const Uuid tree = f.entity("Tree"), model = f.modelOfEntity(tree);
    CHECK(entitiesUsing(f.world, model).size() == 9);
    f.perform("model", editor::makeModelUnique(f.world, tree).commands);
    const Uuid own = f.modelOfEntity(tree);
    CHECK(own != model && entitiesUsing(f.world, model).size() == 8 && sameContents(modelOf(f.world, own), modelOf(f.world, model)));
    CHECK(f.world.assets().models.info(own)->name == "Tree copy");

    // A material for one model: all its voxels follow, other models do not.
    const Uuid leaves = f.material("Leaves");
    const std::size_t uses = palettesUsing(f.world, leaves).size();
    const editor::Creation forModel = editor::makeMaterialUnique(f.world, own, leaves);
    f.perform("for model", forModel.commands);
    CHECK(palettesUsing(f.world, leaves).size() == uses - 1 && palettesUsing(f.world, forModel.id).size() == 1);

    // And for one voxel.
    const glm::ivec3 trunk(20, 1, 20);
    const auto forVoxel = editor::makeMaterialUnique(f.world, own, trunk);
    CHECK(forVoxel);
    f.perform("for voxel", forVoxel->commands);
    const VoxelModel& m = modelOf(f.world, own);
    CHECK(m.palette[cellAt(m, 20, 1, 20)] == forVoxel->id && m.usage[cellAt(m, 20, 1, 20)] == 1);
    CHECK(m.palette[cellAt(m, 20, 2, 20)] == f.material("Wood"));
}

VX_TEST("editor.full_palette") {
    World world;
    VoxelModel model = makeVoxelModel({16, 16, 16});
    std::vector<VoxelRun> runs;
    for (uint32_t slot = 1; slot < gpu::kPaletteSize; ++slot) {
        model.palette[slot] = addMaterial(world, "m");
        runs.push_back({uint16_t(slot % 16), uint16_t(slot / 16), 0, uint8_t(slot)});
    }
    applySetVoxels(model, runs);
    const Uuid id = addModel(world, model), extra = addMaterial(world, "extra");
    std::vector<Command> commands;
    CHECK(!editor::slotFor(world, id, extra, commands) && commands.empty());
    CHECK(!editor::makeMaterialUnique(world, id, glm::ivec3(1, 0, 0)));
    CHECK(editor::slotFor(world, id, model.palette[77], commands) == uint8_t{77} && commands.empty());
    CHECK(editor::removeUnusedSlots(world, id).empty());
    mustApply(world, SetVoxels{id, {{1, 0, 0, 0}}});
    CHECK(!editor::slotFor(world, id, extra, commands)); // the slot still names its material
    for (const Command& command : editor::removeUnusedSlots(world, id)) mustApply(world, command);
    CHECK(editor::slotFor(world, id, extra, commands) == uint8_t{1} && commands.size() == 1);
}

VX_TEST("editor.fifty_mixed_steps_can_be_undone_and_redone") { // done when: M9
    ActionFixture f;
    f.perform("delete the ground", editor::deleteModel(f.world, f.modelOfEntity(f.entity("Ground")))); // large, so comparing it is slow
    std::vector<WorldState> states{capture(f.world)};
    std::mt19937 rng(50);
    const auto anyOf = [&](const std::vector<Uuid>& ids) { return ids[rng() % ids.size()]; };
    for (int step = 0; step < 60; ++step) {
        std::vector<Uuid> entities, models, materials;
        for (const Entity e : sceneOrder(f.world.registry()))
            if (f.world.registry().all_of<VoxelModelRef>(e)) entities.push_back(idOf(f.world.registry(), e));
        f.world.assets().models.forEach([&](auto, const AssetInfo& info, const VoxelModel&) { models.push_back(info.id); });
        f.world.assets().materials.forEach([&](auto, const AssetInfo& info, const MaterialAsset&) { if (info.id != kDefaultMaterial) materials.push_back(info.id); });
        const Uuid entity = anyOf(entities), model = f.modelOfEntity(entity), material = anyOf(materials);
        const glm::uvec3 dims = modelOf(f.world, model).dims;
        std::vector<Command> commands;
        switch (step % 15) {
        case 0: commands = editor::duplicateEntity(f.world, entity).commands; break;
        case 1: commands = {SetComponent{entity, editor::movedTo(f.world, entity, {float(rng() % 99) + 0.4f, 3, -7})}}; break;
        case 2: commands = editor::makeModelUnique(f.world, entity).commands; break;
        case 3:
        case 4: {
            const auto slot = editor::slotFor(f.world, model, material, commands);
            commands.push_back(SetVoxels{model, {{0, uint16_t(rng() % dims.y), uint16_t(rng() % dims.z), slot.value(), uint16_t(dims.x)}}});
            break;
        }
        case 5: commands = editor::makeMaterialUnique(f.world, model, material).commands; break;
        case 6: commands = {editor::resizeAt(model, dims, dims + glm::uvec3(8, 0, 5), {-1, 0, 1})}; break;
        case 7: commands = {SetMaterial{material, {.albedo = {float(step) / 60.0f, 0, 0}}}}; break;
        case 8: commands = editor::deleteMaterial(f.world, material); break;
        case 9: commands = editor::removeUnusedSlots(f.world, model); break;
        case 10: commands = editor::duplicateModel(f.world, model).commands; break;
        case 11: commands = editor::deleteEntity(f.world, entity); break;
        case 12: commands = {SetVoxelSize{0.05f * float(step + 1)}, RenameAsset{model, "renamed"}}; break;
        case 13: commands = editor::duplicateMaterial(f.world, material).commands; break;
        default: if (models.size() > 3) commands = editor::deleteModel(f.world, anyOf(models)); break;
        }
        if (commands.empty()) commands = {CreateEntity{generateUuid(), {Name{"filler"}, Transform{}}}};
        f.perform("step", std::move(commands));
        states.push_back(capture(f.world));
    }
    for (std::size_t i = states.size() - 1; i-- > 0;) {
        f.history.undo(f.world);
        CHECK_MSG(capture(f.world) == states[i], "undo to step {}", i);
    }
    CHECK(f.history.canUndo() && f.history.undoName() == "delete the ground");
    for (std::size_t i = 1; i < states.size(); ++i) {
        f.history.redo(f.world);
        CHECK_MSG(capture(f.world) == states[i], "redo to step {}", i);
    }
}
