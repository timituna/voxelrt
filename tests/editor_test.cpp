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
    const auto suns = session.world.registry().view<const PersistentId, const SunLight>();
    session.editor.select(suns.get<const PersistentId>(suns.front()).value);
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
// real one. The scene is a flat plate of 40 x 4 x 40 loose voxels seen from above, a group on it, and a light.
class ToolSession : public GuiSession {
public:
    ToolSession() {
        propagateTransforms(world);
        world.events().sink<EntityDestroyed>().connect<&editor::Editor::onEntityDestroyed>(editor);
        VoxelModel plate, crate;
        plate.palette[1] = addMaterial(world, "Grey");
        fillBox(plate, {-20, -8, -20}, {20, -4, 20}, 1); // its surface is at y = -4
        mustApply(world, CreateModel{kLooseModel, "loose", encodeModel(plate)});
        crate.palette[1] = addMaterial(world, "Wood");
        fillBox(crate, {-2, 0, -2}, {2, 3, 2}, 1);
        crateModel = addModel(world, crate, "Crate");
        addEntity(world, "Camera", {Transform{{0, 60, 0}, glm::angleAxis(glm::radians(-90.0f), glm::vec3(1, 0, 0))}, Camera{1.0f, 1000.0f}, ActiveCamera{}});
        crateEntity = addEntity(world, "Crate", {Transform{{12, -4, -12}, {1, 0, 0, 0}}, VoxelModelRef{crateModel}});
        light = addEntity(world, "Light", {Transform{{-15, 5, 15}, {1, 0, 0, 0}}, PointLight{}});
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
    void clickAt(glm::vec3 p, bool withCtrl = false) {
        if (withCtrl) ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        click(screen(p));
        frames(4);
        if (withCtrl) ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        frames(40); // so that the next click is not a double-click
    }
    void doubleClickAt(glm::vec3 p) {
        click(screen(p));
        click(screen(p));
        frames(44);
    }
    // Drags from one cell to another; with Shift the mouse then goes up or down from there.
    void dragBox(glm::vec3 from, glm::vec3 to, float up = 0.0f, bool withCtrl = false) {
        ImGuiIO& io = ImGui::GetIO();
        moveTo(screen(from));
        if (withCtrl) io.AddKeyEvent(ImGuiMod_Ctrl, true);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frames(4);
        if (withCtrl) io.AddKeyEvent(ImGuiMod_Ctrl, false);
        moveTo(screen(to));
        if (up == 0.0f) return;
        io.AddKeyEvent(ImGuiMod_Shift, true);
        frame();
        to.y += up;
        moveTo(screen(to));
        io.AddKeyEvent(ImGuiMod_Shift, false);
        frame();
    }
    void release() {
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frames(44);
    }
    // Grabs the x arrow of a gizmo at this place and pulls it to the right.
    void dragArrow(glm::vec3 middle, float voxels) {
        ImGuiIO& io = ImGui::GetIO();
        const ImVec2 start = screen(middle);
        const float grab = (imageMax.x - imageMin.x) * 0.03f, pixels = (screen(middle + glm::vec3(1, 0, 0)).x - start.x) * voxels;
        moveTo({start.x + grab, start.y});
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frames(2);
        for (int i = 1; i <= 10; ++i) {
            io.AddMousePosEvent(start.x + grab + pixels * float(i) / 10.0f, start.y + 2.0f);
            frame();
        }
        release();
    }
    void build(glm::ivec3 lo, glm::ivec3 hi) { // loose voxels of the Default material, as one step
        SetVoxels edit{kLooseModel, {}};
        for (int z = lo.z; z < hi.z; ++z)
            for (int y = lo.y; y < hi.y; ++y) edit.runs.push_back(runAt({lo.x, y, z}, 9, hi.x - lo.x));
        CHECK(history.perform(world, {"Build", {SetPaletteSlot{kLooseModel, 9, kDefaultMaterial}, edit}, 0, true}).empty());
        frame();
    }
    void undoAll() {
        while (history.canUndo()) press(ImGuiKey_Z, ImGuiMod_Ctrl);
    }
    const VoxelModel& loose() const { return modelOf(world, kLooseModel); }
    const VoxelModel& crate() const { return modelOf(world, crateModel); }
    glm::vec3 positionOf(Uuid id) const { return world.registry().get<Transform>(world.find(id)).position; }
    std::size_t selectedVoxels() const {
        const editor::Highlight highlight = editor.highlight();
        return highlight.cells ? highlight.cells->count() : 0;
    }
    std::string materialAt(const VoxelModel& model, glm::ivec3 cell) const {
        const uint8_t slot = cellAt(model, cell);
        return slot == 0 ? "" : world.assets().materials.info(model.palette[slot])->name;
    }
    Uuid entityNamed(std::string_view name) const {
        for (const auto [e, id, n] : world.registry().view<const PersistentId, const Name>().each())
            if (n.value == name) return id.value;
        return {};
    }

    World world;
    UndoStack history;
    editor::Editor editor;
    editor::Output output;
    Uuid crateModel, crateEntity, light;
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
        for (const auto [e, id, ref] : world.registry().view<const PersistentId, const VoxelModelRef>(entt::exclude<Hidden>).each()) {
            const std::optional<glm::ivec3> origin = gridOrigin(world.registry(), e);
            if (!origin) continue;
            const std::optional<VoxelHit> hit = raycast(modelOf(world, ref.model), {ray.origin - glm::vec3(*origin), ray.direction});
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

// The middle of the top of a cell on the plate, whose highest cells are at y = -5.
glm::vec3 onPlate(int x, int z) {
    return {float(x) + 0.5f, -4.0f, float(z) + 0.5f};
}
constexpr glm::vec3 kCrateTop{12.5f, -1.0f, -11.5f}; // on the crate, which has 4 x 3 x 4 voxels
constexpr glm::vec3 kCrateMiddle{12.0f, -2.5f, -12.0f};
constexpr std::size_t kPlate = 40 * 40 * 4, kCrate = 4 * 3 * 4;
} // namespace

VX_TEST("editor.click_selects") {
    ToolSession s;
    s.clickAt(kCrateTop);
    CHECK(s.editor.selection() == s.crateEntity && s.selectedVoxels() == 0);
    s.clickAt({-15, 5, 15}); // the light's icon is in front of the plate
    CHECK(s.editor.selection() == s.light);
    s.clickAt(onPlate(3, 4)); // a loose voxel
    CHECK(s.editor.selection().isNull() && s.selectedVoxels() == 1 && s.editor.highlight().entity == kLooseVoxels);
    CHECK(s.editor.highlight().cells->contains({3, -5, 4}));
    s.clickAt(onPlate(5, 4), true);
    CHECK(s.selectedVoxels() == 2); // Ctrl adds ...
    s.clickAt(onPlate(3, 4), true);
    CHECK(s.selectedVoxels() == 1 && s.editor.highlight().cells->contains({5, -5, 4})); // ... and takes away
    s.click({s.imageMin.x + 5, s.imageMin.y + 5}); // sky
    s.frames(4);
    CHECK(s.editor.selection().isNull() && s.selectedVoxels() == 0);
    CHECK(s.history.stepCount() == 0 && capture(s.world) == s.session);
}

VX_TEST("editor.brushes") {
    ToolSession s;
    // Place: one stroke is one layer and one undo step, without gaps although the mouse jumps.
    s.press(ImGuiKey_2);
    s.drag({onPlate(-15, -10), onPlate(10, -10), onPlate(10, 0)});
    for (int x = -15; x <= 10; ++x) CHECK_MSG(cellAt(s.loose(), {x, -4, -10}) != 0, "gap at {}", x);
    for (int z = -10; z <= 0; ++z) CHECK(cellAt(s.loose(), {10, -4, z}) != 0 || z == -10);
    CHECK(countSolidCells(s.loose()) == kPlate + 26 + 10); // and nothing on top of itself
    CHECK(s.materialAt(s.loose(), {-15, -4, -10}) == "Default");
    CHECK(s.history.stepCount() == 1 && s.history.undoName() == "Place voxels");

    // Erase: removes one layer, does not drill down.
    s.press(ImGuiKey_3);
    s.drag({onPlate(-10, 10), onPlate(-8, 10), onPlate(-10, 10)});
    for (int x = -10; x <= -8; ++x) CHECK(cellAt(s.loose(), {x, -5, 10}) == 0 && cellAt(s.loose(), {x, -6, 10}) != 0);

    // Pick a material, then use it: the shape stays.
    s.press(ImGuiKey_5);
    s.clickAt(kCrateTop);
    const std::size_t solid = countSolidCells(s.loose());
    s.press(ImGuiKey_4);
    s.drag({onPlate(-18, -18), onPlate(0, -18)});
    CHECK(countSolidCells(s.loose()) == solid);
    for (int x = -18; x <= 0; ++x) CHECK(s.materialAt(s.loose(), {x, -5, -18}) == "Wood" && s.materialAt(s.loose(), {x, -6, -18}) == "Grey");
    CHECK(s.history.undoName() == "Paint voxels");

    s.undoAll();
    CHECK(capture(s.world) == s.session);
}

VX_TEST("editor.voxels_can_be_placed_anywhere") {
    ToolSession s;
    s.press(ImGuiKey_2);
    s.clickAt(kCrateTop); // on a group: it stays as it is, the new voxel is loose
    CHECK(countSolidCells(s.crate()) == kCrate && cellAt(s.loose(), {12, -1, -12}) != 0);
    s.drag({{18.5f, -4.0f, 5.5f}, {24.5f, -4.0f, 5.5f}}); // past the edge of the plate
    for (int x = 18; x <= 24; ++x) CHECK(cellAt(s.loose(), {x, -4, 5}) != 0);
    s.clickAt({30.5f, 0.0f, 12.5f}); // where nothing is, the floor is at y = 0
    CHECK(cellAt(s.loose(), {30, 0, 12}) != 0);
    s.press(ImGuiKey_6);
    s.dragBox({-40.5f, 0.0f, 0.5f}, {-30.5f, 0.0f, 3.5f}, 5.0f);
    CHECK(s.history.stepCount() == 3); // nothing happens until the button is released
    s.release();
    CHECK(cellAt(s.loose(), {-35, 5, 2}) != 0 && cellAt(s.loose(), {-35, 6, 2}) == 0);
    s.undoAll();
    CHECK(capture(s.world) == s.session);
}

VX_TEST("editor.box_tools") { // E14
    ToolSession s;
    s.press(ImGuiKey_6);
    // Seen from above, heights are easier to hit far from the middle.
    s.dragBox(onPlate(-5, 8), onPlate(-19, 18), 3.0f); // backwards is fine, too
    CHECK(capture(s.world) == s.session);              // nothing happens until the button is released
    s.release();
    CHECK_MSG(countSolidCells(s.loose()) == kPlate + 15 * 11 * 4, "{} new voxels", countSolidCells(s.loose()) - kPlate);
    CHECK(cellAt(s.loose(), {-19, -4, 8}) != 0 && cellAt(s.loose(), {-5, -1, 18}) != 0);
    CHECK(s.history.stepCount() == 1 && s.history.undoName() == "Fill box");

    s.press(ImGuiKey_7);
    s.dragBox(onPlate(9, 15), onPlate(19, 19), -2.0f);
    s.release();
    CHECK(countSolidCells(s.loose()) == kPlate + 15 * 11 * 4 - 11 * 5 * 3);
    CHECK(cellAt(s.loose(), {9, -7, 15}) == 0 && cellAt(s.loose(), {9, -8, 15}) != 0);
    CHECK(s.history.stepCount() == 2 && s.history.undoName() == "Erase box");

    const WorldState now = capture(s.world);
    s.dragBox(onPlate(-18, -18), onPlate(-12, -12)); // Esc gives up
    s.press(ImGuiKey_Escape);
    s.release();
    CHECK(capture(s.world) == now);

    s.press(ImGuiKey_7); // goes through everything, whatever group it is in
    s.dragBox({11.5f, -1.0f, -10.5f}, {13.5f, -1.0f, -13.5f}, -8.0f);
    s.release();
    CHECK(countSolidCells(s.crate()) == kCrate - 3 * 3 * 4 && countSolidCells(s.loose()) < kPlate + 15 * 11 * 4 - 11 * 5 * 3 - 3 * 4);
    s.undoAll();
    CHECK(capture(s.world) == s.session);
}

VX_TEST("editor.select_and_group") { // what the redesign is about (ADR-0033)
    ToolSession s;
    s.build({-10, -4, 0}, {-4, 0, 1}); // a small wall
    const WorldState built = capture(s.world);

    // Around it on the ground: all that stands there is selected, and seen while the mouse moves.
    s.press(ImGuiKey_8);
    s.dragBox(onPlate(-13, -3), onPlate(-1, 4));
    CHECK(s.selectedVoxels() == 6 * 4 && s.editor.highlight().entity == kLooseVoxels);
    s.release();
    CHECK(s.selectedVoxels() == 6 * 4 && capture(s.world) == built);

    s.press(ImGuiKey_G, ImGuiMod_Ctrl);
    const Uuid group = s.editor.selection();
    CHECK(group == s.entityNamed("Group") && s.selectedVoxels() == 0);
    const VoxelModel& model = modelOf(s.world, s.world.registry().get<VoxelModelRef>(s.world.find(group)).model);
    CHECK(countSolidCells(model) == 24 && countSolidCells(s.loose()) == kPlate);
    CHECK((solidBounds(model) == CellBox{{-3, 0, 0}, {3, 4, 1}}) && s.positionOf(group) == glm::vec3(-7, -4, 0)); // it stands on its position
    CHECK(s.history.undoName() == "Group voxels");

    // It moves as one, over other voxels without harming them.
    s.dragArrow({-7.0f, -2.0f, 0.5f}, 19.3f);
    CHECK_MSG(s.positionOf(group) == glm::vec3(12, -4, 0), "{}", s.positionOf(group).x);
    CHECK(countSolidCells(s.loose()) == kPlate);
    s.press(ImGuiKey_Z, ImGuiMod_Ctrl);

    s.press(ImGuiKey_G, ImGuiMod_Ctrl); // no voxels are selected: no effect
    CHECK(s.history.undoName() == "Group voxels" && s.history.canRedo());
    s.editor.select(group);
    s.frame();
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    s.press(ImGuiKey_G, ImGuiMod_Ctrl); // Ctrl+Shift+G: the same voxels as before, loose again
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    CHECK(s.world.find(group) == entt::null && s.history.undoName() == "Ungroup \"Group\"");
    CHECK(capture(s.world) == built);
    s.undoAll();
    CHECK(capture(s.world) == s.session);
}

VX_TEST("editor.box_select") {
    ToolSession s;
    s.press(ImGuiKey_8);
    s.dragBox(onPlate(-10, 5), onPlate(-6, 7)); // nothing stands there: the surface itself
    s.release();
    CHECK(s.selectedVoxels() == 5 * 3 && s.editor.highlight().cells->contains({-10, -5, 5}));
    s.dragBox(onPlate(0, 5), onPlate(1, 5), -3.0f, true); // Ctrl adds, Shift goes down
    s.release();
    CHECK(s.selectedVoxels() == 5 * 3 + 2 * 3 && s.editor.highlight().cells->contains({1, -7, 5}));
    s.dragBox(onPlate(-10, 5), onPlate(-9, 7), 0.0f, true); // Ctrl on something selected takes away
    CHECK(s.selectedVoxels() == 3 * 3 + 2 * 3);
    s.press(ImGuiKey_Escape); // never mind
    s.release();
    CHECK(s.selectedVoxels() == 5 * 3 + 2 * 3);

    s.dragBox(onPlate(8, -16), onPlate(16, -8)); // only a group stands there: it is not taken apart
    s.release();
    CHECK(s.selectedVoxels() == 0);

    s.press(ImGuiKey_A, ImGuiMod_Ctrl);
    CHECK(s.selectedVoxels() == kPlate);
    CHECK(s.history.stepCount() == 0 && capture(s.world) == s.session);
}

VX_TEST("editor.select_same") {
    ToolSession s;
    s.build({-10, -4, 0}, {-4, -1, 3}); // 6 x 3 x 3 voxels of another material
    s.press(ImGuiKey_9);
    s.clickAt({-7.5f, -1.0f, 1.5f});
    CHECK(s.selectedVoxels() == 6 * 3 * 3);
    s.clickAt(onPlate(5, 5));
    CHECK(s.selectedVoxels() == kPlate);
    s.clickAt(kCrateTop); // in a group that is not open: the selection stays
    CHECK(s.selectedVoxels() == kPlate);
    s.press(ImGuiKey_Delete);
    CHECK(countSolidCells(s.loose()) == 6 * 3 * 3 && s.selectedVoxels() == 0);
    s.undoAll();
    CHECK(capture(s.world) == s.session);
}

VX_TEST("editor.selected_voxels_can_be_moved") {
    ToolSession s;
    s.build({-10, -4, 0}, {-6, -1, 1}); // 4 x 3 x 1
    s.press(ImGuiKey_9);
    s.clickAt({-8.5f, -1.0f, 0.5f});
    CHECK(s.selectedVoxels() == 12);
    s.dragArrow({-8.0f, -2.5f, 0.5f}, 6.2f);
    CHECK(s.history.stepCount() == 2 && s.history.undoName() == "Move voxels");
    CHECK(cellAt(s.loose(), {-10, -4, 0}) == 0 && cellAt(s.loose(), {-4, -4, 0}) != 0 && cellAt(s.loose(), {-1, -2, 0}) != 0);
    CHECK(countSolidCells(s.loose()) == kPlate + 12);
    CHECK(s.selectedVoxels() == 12 && s.editor.highlight().cells->contains({-4, -4, 0})); // still selected, at the new place
    s.undoAll();
    CHECK(capture(s.world) == s.session);
}

VX_TEST("editor.an_open_group_owns_what_is_drawn") {
    ToolSession s;
    s.doubleClickAt(kCrateTop);
    CHECK(s.editor.highlight().front == s.crateEntity && s.editor.selection().isNull());
    s.press(ImGuiKey_2);
    s.clickAt(onPlate(0, 0)); // far from the others: a group has no size
    CHECK(countSolidCells(s.crate()) == kCrate + 1 && countSolidCells(s.loose()) == kPlate);
    CHECK(cellAt(s.crate(), {0 - 12, 0, 0 + 12}) != 0);

    // Everything else is out of reach meanwhile.
    const WorldState now = capture(s.world);
    s.press(ImGuiKey_3);
    s.clickAt(onPlate(-10, 10));
    s.press(ImGuiKey_4);
    s.clickAt(onPlate(-10, 10));
    s.press(ImGuiKey_7);
    s.dragBox(onPlate(-10, 10), onPlate(-8, 12), -2.0f);
    s.release();
    CHECK(capture(s.world) == now);

    // Some of its voxels leave the group.
    s.press(ImGuiKey_1);
    s.clickAt({0.5f, -3.0f, 0.5f});
    CHECK(s.selectedVoxels() == 1 && s.editor.highlight().entity == s.crateEntity);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    s.press(ImGuiKey_G, ImGuiMod_Ctrl);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    CHECK(countSolidCells(s.crate()) == kCrate && cellAt(s.loose(), {0, -4, 0}) != 0);

    s.press(ImGuiKey_Escape); // leaves the group and selects it
    CHECK(s.editor.highlight().front.isNull() && s.editor.selection() == s.crateEntity);
    s.doubleClickAt(kCrateTop);
    CHECK(s.editor.highlight().front == s.crateEntity);
    s.clickAt(onPlate(-10, 10)); // a click on something else does as well
    CHECK(s.editor.highlight().front.isNull() && s.selectedVoxels() == 1);
    s.undoAll();
    CHECK(capture(s.world) == s.session);
}

VX_TEST("editor.voxels_join_an_existing_group") { // "later group them with a model if they wish to do so"
    ToolSession s;
    s.press(ImGuiKey_2);
    s.drag({onPlate(5, -12), onPlate(8, -12)});
    s.press(ImGuiKey_9);
    s.clickAt({6.5f, -3.0f, -11.5f});
    CHECK(s.selectedVoxels() == 4);
    s.press(ImGuiKey_1);
    s.clickAt(kCrateTop, true); // Ctrl+click: the voxels stay selected
    CHECK(s.editor.selection() == s.crateEntity && s.selectedVoxels() == 4);
    s.press(ImGuiKey_G, ImGuiMod_Ctrl);
    CHECK(countSolidCells(s.loose()) == kPlate && countSolidCells(s.crate()) == kCrate + 4);
    CHECK(s.materialAt(s.crate(), {5 - 12, 0, 0}) == "Default" && s.materialAt(s.crate(), {0, 0, 0}) == "Wood");
    CHECK(s.editor.selection() == s.crateEntity && s.history.undoName() == "Add voxels to \"Crate\"");
    s.undoAll();
    CHECK(capture(s.world) == s.session);
}

VX_TEST("editor.duplicate_and_duplicate_linked") {
    ToolSession s;
    s.editor.select(s.crateEntity);
    s.frame();
    s.press(ImGuiKey_D, ImGuiMod_Ctrl);
    const Uuid copy = s.editor.selection();
    const auto modelOfEntity = [&](Uuid id) { return s.world.registry().get<VoxelModelRef>(s.world.find(id)).model; };
    CHECK(copy != s.crateEntity && modelOfEntity(copy) != s.crateModel);
    CHECK(s.positionOf(copy) == glm::vec3(17, -4, -12)); // next to the original
    s.press(ImGuiKey_Delete);
    CHECK(capture(s.world) == s.session); // its voxels are gone with it

    s.editor.select(s.crateEntity);
    s.frame();
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    s.press(ImGuiKey_D, ImGuiMod_Ctrl);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    const Uuid linked = s.editor.selection();
    CHECK(linked != s.crateEntity && modelOfEntity(linked) == s.crateModel);
    s.press(ImGuiKey_3);
    s.clickAt(kCrateTop); // one edit changes both
    CHECK(countSolidCells(s.crate()) == kCrate - 1);
    s.editor.select(linked);
    s.frame();
    s.press(ImGuiKey_Delete); // the other one still needs the voxels
    CHECK(countSolidCells(s.crate()) == kCrate - 1);
    s.undoAll();
    CHECK(capture(s.world) == s.session);
}

VX_TEST("editor.nested_groups") {
    ToolSession s;
    const Uuid outer = addEntity(s.world, "Outer", {Transform{{1, 2, 3}, {1, 0, 0, 0}}});
    mustApply(s.world, SetComponent{s.crateEntity, Hierarchy{outer, 0}});
    mustApply(s.world, SetComponent{s.crateEntity, Transform{{11, -6, -15}, {1, 0, 0, 0}}}); // in the same place as before
    s.frame();
    const WorldState start = capture(s.world);
    s.clickAt(kCrateTop);
    CHECK(s.editor.selection() == outer); // the outermost group first ...
    s.dragArrow(kCrateMiddle, -4.1f);
    CHECK(s.positionOf(outer) == glm::vec3(-3, 2, 3));
    s.press(ImGuiKey_Z, ImGuiMod_Ctrl);
    s.doubleClickAt(kCrateTop);
    CHECK(s.editor.highlight().front == outer);
    s.clickAt(kCrateTop);
    CHECK(s.editor.selection() == s.crateEntity); // ... then what is inside
    s.doubleClickAt(kCrateTop);
    CHECK(s.editor.highlight().front == s.crateEntity);
    s.press(ImGuiKey_Escape);
    s.press(ImGuiKey_Escape); // deselects the crate
    s.press(ImGuiKey_Escape);
    CHECK(s.editor.highlight().front.isNull() && s.editor.selection() == outer);

    s.press(ImGuiKey_G, ImGuiMod_Ctrl); // without voxels there is nothing to group
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    s.press(ImGuiKey_G, ImGuiMod_Ctrl); // the groups inside move up and stay where they are
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    CHECK(s.world.find(outer) == entt::null && s.positionOf(s.crateEntity) == glm::vec3(12, -4, -12));
    s.undoAll();
    CHECK(capture(s.world) == start);
}

VX_TEST("editor.gizmo_moves_groups_by_whole_voxels") {
    ToolSession s;
    s.editor.select(s.crateEntity);
    s.frames(3);
    s.dragArrow(kCrateMiddle, -7.2f); // the arrows are in the middle of the voxels, not at the position
    CHECK_MSG(s.positionOf(s.crateEntity) == glm::vec3(5, -4, -12), "{}", s.positionOf(s.crateEntity).x);
    CHECK(s.history.stepCount() == 1);
    CHECK(s.editor.selection() == s.crateEntity); // the drag did not count as a click
    s.press(ImGuiKey_Z, ImGuiMod_Ctrl);
    CHECK(capture(s.world) == s.session);

    // A child of a turned parent goes where the arrow points.
    const Uuid parent = addEntity(s.world, "Turned", {Transform{{0, 0, 0}, glm::angleAxis(glm::radians(90.0f), glm::vec3(0, 1, 0))}});
    const Uuid child = addEntity(s.world, "Child", {Hierarchy{parent, 0}, Transform{}, VoxelModelRef{s.crateModel}});
    s.editor.select(child);
    s.frames(3);
    s.dragArrow({0.0f, 1.5f, 0.0f}, 5.0f);
    CHECK(glm::distance(glm::vec3(s.world.registry().get<WorldTransform>(s.world.find(child)).worldFromLocal[3]), glm::vec3(5, 0, 0)) < 1e-3f);
    CHECK_MSG(glm::distance(s.positionOf(child), glm::vec3(0, 0, 5)) < 1e-3f, "{} {} {}", s.positionOf(child).x, s.positionOf(child).y, s.positionOf(child).z);
}

VX_TEST("editor.hidden_voxels_are_left_alone") {
    ToolSession s;
    mustApply(s.world, SetComponent{kLooseVoxels, Disabled{}});
    s.frame();
    const WorldState before = capture(s.world);
    s.press(ImGuiKey_2); // they would be invisible
    s.clickAt(onPlate(0, 0));
    s.press(ImGuiKey_7);
    s.dragBox({0.5f, 0.0f, 0.5f}, {5.5f, 0.0f, 5.5f}, -9.0f);
    s.release();
    CHECK(capture(s.world) == before);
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
    CHECK(editor::linkedCopies(f.world, tree) == 8);
    f.perform("independent", editor::makeIndependent(f.world, tree).commands);
    const Uuid own = f.modelOfEntity(tree);
    CHECK(own != model && editor::linkedCopies(f.world, tree) == 0 && entitiesUsing(f.world, model).size() == 8);
    CHECK(sameContents(modelOf(f.world, own), modelOf(f.world, model)));

    // A material for one group: all its voxels follow, others do not.
    const Uuid leaves = f.material("Leaves"), wood = f.material("Wood");
    const std::size_t uses = palettesUsing(f.world, leaves).size();
    const editor::Plan forGroup = editor::makeMaterialUnique(f.world, tree, leaves);
    f.perform("for the group", forGroup.commands);
    CHECK(palettesUsing(f.world, leaves).size() == uses - 1 && palettesUsing(f.world, forGroup.created).size() == 1);

    // And for some voxels.
    const VoxelModel& m = modelOf(f.world, own);
    glm::ivec3 trunk(0);
    for (const VoxelRun& run : allRuns(m))
        if (m.palette[run.material] == wood) trunk = {run.x, run.y, run.z};
    editor::VoxelSelection selection{.entity = tree, .cells = {}};
    selection.cells.add(trunk);
    const editor::Plan forVoxel = editor::makeMaterialUnique(f.world, selection, wood);
    CHECK_MSG(forVoxel.problem.empty(), "{}", forVoxel.problem);
    const std::size_t before = m.usage[slotOf(m, wood)];
    f.perform("for voxels", forVoxel.commands);
    CHECK(m.palette[cellAt(m, trunk)] == forVoxel.created && m.usage[cellAt(m, trunk)] == 1 && m.usage[slotOf(m, wood)] == before - 1);
    CHECK(!editor::makeMaterialUnique(f.world, selection, wood).problem.empty()); // not any more
}

VX_TEST("editor.palettes_fill_up") { // 255 materials per group; the user never sees slots
    World world;
    VoxelModel model;
    std::vector<VoxelRun> runs;
    for (int slot = 1; slot < int(gpu::kPaletteSize); ++slot) {
        model.palette[std::size_t(slot)] = addMaterial(world, "m");
        runs.push_back(runAt({slot, 0, 0}, uint32_t(slot)));
    }
    applySetVoxels(model, runs);
    const Uuid id = addModel(world, model), extra = addMaterial(world, "extra");
    const Uuid entity = addEntity(world, "full", {Transform{{0, 7, 0}, {1, 0, 0, 0}}, VoxelModelRef{id}});
    propagateTransforms(world);
    {
        editor::VoxelChanges changes(world);
        CHECK(!changes.set(entity, {5, 5, 5}, extra) && !changes.problem().empty() && changes.empty());
        CHECK(changes.set(entity, {5, 5, 5}, model.palette[77]));
        const std::vector<Command> commands = changes.take();
        CHECK(commands.size() == 1); // no new slot
        mustApply(world, commands[0]);
        CHECK(cellAt(modelOf(world, id), {5, 5 - 7, 5}) == 77);
    }
    mustApply(world, SetVoxels{id, {runAt({3, 0, 0}, 0)}}); // slot 3 names a material that no voxel has any more
    editor::VoxelChanges changes(world);
    CHECK(changes.set(entity, {9, 9, 9}, extra));
    for (const Command& command : changes.take()) mustApply(world, command);
    CHECK(modelOf(world, id).palette[3] == extra && cellAt(modelOf(world, id), {9, 2, 9}) == 3);

    editor::VoxelChanges far(world);
    CHECK(!far.set(entity, {kReach, 7, 0}, extra) && !far.set(entity, {kReach - 5, 7, 0}, extra, 6) && !far.problem().empty());
}

VX_TEST("editor.groups_without_voxels_get_some") {
    World world;
    const Uuid group = addEntity(world, "New", {Transform{{10, 0, 0}, {1, 0, 0, 0}}});
    propagateTransforms(world);
    const WorldState before = capture(world);
    editor::VoxelChanges changes(world);
    CHECK(changes.set(group, {10, 0, 0}, kDefaultMaterial) && changes.set(group, {11, 0, 0}, kDefaultMaterial));
    UndoStack history;
    CHECK(history.perform(world, {"draw", changes.take(), 0, true}).empty());
    const Uuid model = world.registry().get<VoxelModelRef>(world.find(group)).model;
    CHECK(countSolidCells(modelOf(world, model)) == 2 && cellAt(modelOf(world, model), {0, 0, 0}) != 0);
    history.undo(world);
    CHECK(capture(world) == before);
}

VX_TEST("editor.rays_agree_with_what_is_seen") { // several groups in one place: the same order as in the image
    World world;
    const Uuid model = addModel(world, solidBox({4, 4, 4}));
    std::vector<Uuid> groups;
    for (int i = 0; i < 4; ++i) groups.push_back(addEntity(world, "g", {Transform{}, VoxelModelRef{model}}));
    mustApply(world, CreateModel{kLooseModel, "loose", encodeModel(solidBox({4, 5, 4}))});
    propagateTransforms(world);
    const Ray ray{{1.5f, 1.5f, 50.0f}, {0, 0, -1}};
    std::sort(groups.begin(), groups.end());
    CHECK(editor::raycast(editor::visibleVoxels(world, {}), ray)->entity == groups[0]);
    CHECK(editor::raycast(editor::visibleVoxels(world, groups[2]), ray)->entity == groups[2]);
    CHECK(editor::seenAt(editor::visibleVoxels(world, groups[3]), {1, 1, 1})->entity == groups[3]);
    CHECK(editor::seenAt(editor::visibleVoxels(world, {}), {1, 4, 1})->entity == kLooseVoxels);
    CHECK(!editor::seenAt(editor::visibleVoxels(world, {}), {1, 5, 1}));
}

VX_TEST("editor.fifty_mixed_steps_can_be_undone_and_redone") { // done when: M9
    ActionFixture f;
    f.perform("delete the ground", {CreateModel{kLooseModel, "loose", encodeModel(solidBox({30, 2, 20}))}}); // large, so comparing it is slow
    std::vector<WorldState> states{capture(f.world)};
    std::mt19937 rng(50);
    const auto anyOf = [&](const std::vector<Uuid>& ids) { return ids[rng() % ids.size()]; };
    const auto someCells = [&](Uuid entity) {
        editor::VoxelSelection selection{.entity = entity, .cells = {}};
        const VoxelModel& model = modelOf(f.world, f.modelOfEntity(entity));
        const std::optional<CellBox> box = solidBounds(model);
        if (box) selection.cells = solidCells(model, {box->lo, box->lo + glm::max(glm::ivec3(1), box->size() / 2)});
        if (box && selection.cells.empty()) selection.cells = solidCells(model, *box);
        return selection;
    };
    int grouped = 0, moved = 0, ungrouped = 0;
    for (int step = 0; step < 85; ++step) {
        std::vector<Uuid> entities, materials;
        for (const Entity e : sceneOrder(f.world.registry()))
            if (const Uuid id = idOf(f.world.registry(), e); id != kLooseVoxels && f.world.registry().all_of<VoxelModelRef>(e)) entities.push_back(id);
        f.world.assets().materials.forEach([&](auto, const AssetInfo& info, const MaterialAsset&) { if (info.id != kDefaultMaterial) materials.push_back(info.id); });
        const Uuid entity = anyOf(entities), other = anyOf(entities), material = anyOf(materials);
        std::vector<Command> commands;
        switch (step % 17) {
        case 0: commands = editor::duplicateEntity(f.world, entity, false).commands; break;
        case 1: commands = editor::duplicateEntity(f.world, entity, true).commands; break;
        case 2: commands = {SetComponent{entity, editor::movedTo(f.world, entity, {float(rng() % 99) + 0.4f, 3, -7})}}; break;
        case 3: commands = editor::makeIndependent(f.world, entity).commands; break;
        case 4:
        case 5: {
            editor::VoxelChanges changes(f.world);
            for (int i = 0; i < 9; ++i) CHECK(changes.set(i % 2 ? entity : kLooseVoxels, {int(rng() % 60) - 30, int(rng() % 40), int(rng() % 60) - 30}, material, 7));
            commands = changes.take();
            break;
        }
        case 6: commands = editor::makeMaterialUnique(f.world, entity, material).commands; break;
        case 7:
        case 8: commands = editor::groupVoxels(f.world, someCells(step % 2 ? kLooseVoxels : entity), step % 3 == 0).commands; grouped += !commands.empty(); break;
        case 9: commands = {SetMaterial{material, {.albedo = {float(step) / 90.0f, 0, 0}}}}; break;
        case 10: commands = editor::deleteMaterial(f.world, material); break;
        case 11: commands = editor::moveVoxels(f.world, someCells(entity), other == entity ? kLooseVoxels : other).commands; moved += !commands.empty(); break;
        case 12: commands = editor::shiftVoxels(f.world, someCells(kLooseVoxels), {3, 1, -2}).commands; break;
        case 13: commands = editor::ungroup(f.world, entity).commands; ungrouped += !commands.empty(); break;
        case 14: commands = {SetVoxelSize{0.05f * float(step + 1)}}; break;
        case 15: commands = editor::paintVoxels(f.world, someCells(entity), material).commands; break;
        default: commands = editor::deleteEntity(f.world, entity); break;
        }
        if (commands.empty()) commands = {CreateEntity{generateUuid(), {Name{"filler"}, Transform{}}}};
        f.perform("step", std::move(commands));
        states.push_back(capture(f.world));
        // Voxels are never out of reach: every model is shown by some entity.
        f.world.assets().models.forEach([&](auto, const AssetInfo& info, const VoxelModel&) {
            CHECK_MSG(!entitiesUsing(f.world, info.id).empty(), "step {} leaves the model {} without an entity", step, info.name);
        });
    }
    CHECK_MSG(grouped >= 5 && moved >= 2 && ungrouped >= 2, "{} {} {}", grouped, moved, ungrouped);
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
