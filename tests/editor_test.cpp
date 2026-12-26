// The editor driven through ImGui's input queue, without a window or a renderer.
#include "world_state.h"

#include "app/game.h"
#include "app/scenes.h"
#include "app/script_library.h"
#include "core/cell_set.h"
#include "core/raycast.h"
#include "core/systems.h"
#include "editor/actions.h"
#include "editor/editor.h"
#include "editor/field_editor.h"
#include "editor/launcher.h"
#include "editor/panels.h"
#include "io/project_file.h"
#include "temp_dir.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <map>
#include <random>
#include <string>
#include <tuple>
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
    void press(ImGuiKey key, std::initializer_list<ImGuiKey> modifiers = {}) {
        ImGuiIO& io = ImGui::GetIO();
        for (const ImGuiKey modifier : modifiers) io.AddKeyEvent(modifier, true);
        io.AddKeyEvent(key, true);
        frame();
        io.AddKeyEvent(key, false);
        for (const ImGuiKey modifier : modifiers) io.AddKeyEvent(modifier, false);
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
        updateDerived(world);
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
        info.input = &input;
        info.settings = settings;
        info.capture = capture;
        output = editor.draw(world, info);
        input.nextFrame();
    }
    void afterFrame() override {
        if (output.importImage) imageChoice = output.importImage;
        if (output.settings) settings = *output.settings;
        if (output.capture) captureRequest = output.capture;
        for (const Edit& edit : output.edits) CHECK(history.perform(world, edit).empty());
        for (const editor::Request request : output.requests) {
            if (request == editor::Request::Undo) history.undo(world);
            if (request == editor::Request::Redo) history.redo(world);
        }
        world.events().update();
        updateDerived(world);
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
    std::optional<editor::ImageChoice> imageChoice; // the last one
    GraphicsSettings settings;
    editor::CaptureInfo capture;
    std::optional<editor::CaptureRequest> captureRequest; // the last one
    InputState input;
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
    CHECK(!session.editor.state().selection.empty());
    session.press(ImGuiKey_Delete);
    CHECK(names().size() == before.size() - 1);
    CHECK(session.editor.state().selection.empty());
    session.press(ImGuiKey_Z, {ImGuiMod_Ctrl});
    CHECK(names() == before);
    session.press(ImGuiKey_Y, {ImGuiMod_Ctrl});
    CHECK(names().size() == before.size() - 1);
}

// The places are those of the Materials panel's fields at the size of the test's window.
VX_TEST("editor.materials_get_images") {
    EditorSession s;
    const Uuid material = s.world.materialId(s.editor.state().tools.material);
    const Uuid image = generateUuid();
    // Together with a material that has it: what nothing uses goes away.
    CHECK(s.history.perform(s.world, {"Image", {CreateImage{image, "wood.png", {std::make_shared<const std::vector<std::byte>>(jpegFile()), {16, 8}}},
                                                CreateMaterial{generateUuid(), "wood", s.world.nextMaterialNumber(), [&] {
                                                    MaterialAsset wood;
                                                    wood.images.fill(image);
                                                    return wood;
                                                }()}}, 0, true}).empty());
    const auto value = [&] { return *s.world.assets().materials.get(material); };
    const auto choose = [&](float row, float entry) { // of the drop-down list in this row
        s.click({200.0f, row});
        s.click({200.0f, row + 24.0f + 17.0f * entry});
    };
    choose(733, 1); // "None" is 0
    CHECK(imageOn(value(), Side::East) == image && imageOn(value(), Side::Top) == image);
    choose(710, 1);
    CHECK(value().layout == TextureLayout::TopSidesBottom);
    CHECK(imageOn(value(), Side::Top) == image && imageOn(value(), Side::Bottom) == image && imageOn(value(), Side::North) == image); // as before
    choose(756, 0);
    CHECK(imageOn(value(), Side::Bottom).isNull() && imageOn(value(), Side::North) == image);
    choose(710, 2);
    CHECK(value().layout == TextureLayout::SixSides && imageOn(value(), Side::Bottom).isNull() && imageOn(value(), Side::West) == image);
    choose(779, 0); // north
    CHECK(imageOn(value(), Side::North).isNull() && imageOn(value(), Side::East) == image);

    // A new one, from a file: the app reads it.
    s.click({200.0f, 756.0f}); // bottom
    s.click({200.0f, 756.0f + 24.0f + 17.0f * 2.0f + 6.0f});
    s.type("/some"); // the dialog waits for a path
    s.type("where/rock.jpg");
    s.press(ImGuiKey_Enter);
    const auto& asked = s.imageChoice;
    CHECK(asked && asked->path == "/somewhere/rock.jpg" && asked->material == material && asked->side == Side::Bottom);

    while (s.history.canUndo()) s.history.undo(s.world);
    CHECK(value() == MaterialAsset{} && s.world.assets().images.count() == 0);
}

// Likewise, of the Input panel.
VX_TEST("editor.keys_can_be_changed") {
    EditorSession s;
    const auto action = [&](std::size_t i) { return s.world.input().at(i); };
    ImGui::SetWindowFocus(editor::kInputWindow);
    s.frames(3);
    ImGuiWindow* const window = ImGui::FindWindowByName(editor::kInputWindow);
    CHECK(window && !window->Hidden);
    const float left = window->Pos.x;
    // Where the widgets are is found by trying: a click on a key opens the dialog.
    const auto waits = [&] { return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId); };
    std::vector<ImVec2> keys; // of the first column
    for (float y = window->Pos.y + 60.0f; keys.size() < 4 && y < window->Pos.y + 420.0f; y += 8.0f) {
        s.click({left + 37.0f, y});
        if (!waits()) continue;
        keys.push_back({left + 37.0f, y});
        s.press(ImGuiKey_Escape);
        CHECK(!waits());
        y += 16.0f;
    }
    CHECK_MSG(keys.size() == 4 && s.world.input() == defaultInput(), "{} keys", keys.size()); // move, jump, run and use; look has none
    s.click(keys[0]);
    s.frames(2);
    s.input.press(Key::Up);
    s.frames(3);
    CHECK(!waits() && action(0).keys == (std::vector{Key::Up, Key::A, Key::S, Key::D}));
    s.click(keys[1]);
    s.frames(2);
    s.input.press(Key::MouseRight);
    s.frames(3);
    CHECK(action(2).keys == std::vector{Key::MouseRight} && s.history.undoName() == "Change keys");
    s.click(keys[1], ImGuiMouseButton_Right); // away with it
    CHECK(action(2).keys.empty());
    s.click(keys[0], ImGuiMouseButton_Right);
    CHECK(action(0).keys == (std::vector{Key::None, Key::A, Key::S, Key::D}));

    // Another name; one that exists already is refused.
    const ImVec2 name(left + 37.0f, keys[3].y - 23.0f);
    s.click(name);
    s.press(ImGuiKey_A, {ImGuiMod_Ctrl});
    s.type("jump");
    s.press(ImGuiKey_Enter);
    CHECK(action(4).name == "use" && s.editor.state().notice.text.find("already") != std::string::npos);
    s.click(name);
    s.press(ImGuiKey_A, {ImGuiMod_Ctrl});
    s.type("open");
    s.press(ImGuiKey_Enter);
    CHECK_MSG(action(4).name == "open" && s.history.undoName() == "Rename action", "{}", action(4).name);

    while (s.history.canUndo()) s.history.undo(s.world);
    CHECK(s.world.input() == defaultInput());
}

VX_TEST("editor.new_components_begin_with_what_the_scene_says") {
    World world;
    const Uuid body = addGroup(world, addDefinition(world, solidBox({7, 19, 5}), "body"), {40, 0, 0});
    const Uuid camera = addEntity(world, "camera", {Transform{}, Camera{}, ActiveCamera{}});
    updateDerived(world);
    const auto first = [&](Uuid entity, std::size_t type) { return editor::firstValue(world, world.find(entity), type); };
    const Character character = std::get<Character>(first(body, componentIndex<Character>()));
    CHECK(character.width == 7.0f && character.height == 19.0f);
    CHECK(std::get<FollowCamera>(first(camera, componentIndex<FollowCamera>())).target.isNull());
    const Uuid definition = world.registry().get<GroupRef>(world.find(body)).definition;
    mustApply(world, SetComponent{definition, character, definition});
    updateDerived(world);
    const FollowCamera follow = std::get<FollowCamera>(first(camera, componentIndex<FollowCamera>()));
    CHECK(follow.target == body && follow.height == 17.0f);
    CHECK(std::get<PointLight>(first(body, componentIndex<PointLight>())).falloff == Falloff::Physical);
    CHECK(first(body, componentIndex<Collision>()) == defaultComponent(componentIndex<Collision>()));
}

VX_TEST("editor.large_pictures_have_a_dialog") {
    EditorSession s;
    const auto isOpen = [] { return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel); };
    s.click({25, 10}); // File
    s.click({60, 82}); // Capture...
    s.frames(3);
    CHECK(isOpen());
    s.click({330, 169}); // the list of qualities
    s.click({200, 189}); // its first entry
    CHECK_MSG(s.settings.capture.samples == 64, "{}", s.settings.capture.samples);
    s.click({48, 345});
    CHECK(s.captureRequest == editor::CaptureRequest::Start);

    s.capture = {.isRunning = true, .samples = 3, .wanted = 64, .part = 0.05, .seconds = 4.0, .secondsLeft = 80.0};
    s.frames(3);
    s.press(ImGuiKey_Escape); // too easy to press for something that takes hours
    s.press(ImGuiKey_Delete);
    CHECK(isOpen() && s.captureRequest == editor::CaptureRequest::Start && !s.history.canUndo());
    s.click({60, 144});
    CHECK(s.captureRequest == editor::CaptureRequest::Save);
    s.click({118, 144});
    CHECK(s.captureRequest == editor::CaptureRequest::Stop);
    s.capture = {};
    s.frames(3);
    s.press(ImGuiKey_Escape);
    CHECK(!isOpen());
}

// ---- play ----------------------------------------------------------------------------------------------

namespace {
// The editor and the game together, as the window loop does it.
class PlaySession : public GuiSession {
public:
    PlaySession() {
        const Uuid definition = addDefinition(world, solidBox({4, 4, 4}), "crate");
        crate = addGroup(world, definition, {10, 0, 0});
        other = addGroup(world, definition, {30, 0, 0});
        const Uuid script = generateUuid();
        mustApply(world, CreateScript{script, "move.lua"});
        mustApply(world, SetComponent{definition, Scripts{{{script, {}}}}, definition});
        addEntity(world, "camera", {Transform{{0, 5, 60}, {1, 0, 0, 0}}, Camera{}, ActiveCamera{}});
        CHECK(history.perform(world, {"Move", {SetComponent{crate, Transform{{20, 0, 0}, {1, 0, 0, 0}}}}, 0, true}).empty());
        updateDerived(world);
        scripts = {{"move.lua", script::inspectScript(app::scriptLanguages(), "move.lua", [](const std::string&) { return std::optional(kScript); })}};
        frames(5);
    }

    void draw() override {
        editor::FrameInfo info;
        info.sceneTexture = 1;
        info.renderSize = {1280, 720};
        info.project = {.name = "Test", .path = "/test", .unsaved = history.hasUnsavedChanges(), .undo = {}, .redo = {}};
        if (history.canUndo()) info.project.undo = history.undoName();
        info.play = state;
        info.gameHasInput = gameHasInput;
        if (output.pick) info.pick = editor::PickAnswer{.id = output.pick->id, .pixel = output.pick->pixel}; // there is nothing anywhere
        info.scripts = &scripts;
        if (game) {
            info.console = &game->console();
            info.consoleLines = game->linesWritten();
            game->showProperties(editor.selectedEntity());
        }
        output = editor.draw(game ? game->world() : world, info);
    }
    void afterFrame() override {
        for (const Edit& edit : output.edits) CHECK((game ? game->change(edit) : history.perform(world, edit)) == "");
        if (output.cameraMove) state == PlayState::Paused ? game->moveFreeCamera(*output.cameraMove) : game->moveCamera(*output.cameraMove);
        gameHasInput |= output.giveInputToGame;
        bool steps = false;
        for (const editor::Request request : output.requests) {
            if (request == editor::Request::Undo) history.undo(world);
            if (request == editor::Request::Play && !game) {
                updateDerived(world);
                game = std::make_unique<app::Game>(world, app::Game::Desc{.scripts = {{"move.lua", kScript}}, .graphics = {}});
                editor.beginPlay();
            } else if (request == editor::Request::Play) game->dropFreeCamera();
            if (request == editor::Request::Play) state = PlayState::Playing;
            if (request == editor::Request::Pause) state = PlayState::Paused;
            if (request == editor::Request::Step) steps = true;
            if (request == editor::Request::Stop) {
                game.reset();
                editor.endPlay();
                state = PlayState::Edit;
            }
        }
        if (state == PlayState::Playing || steps) game->advance(app::Game::kStep);
        else if (game) game->play().updateDerived();
        else updateDerived(world);
    }
    glm::vec3 played(Uuid id) const { return game->world().registry().get<Transform>(game->world().find(id)).position; }

    static inline const std::string kScript = "properties = { step = 1 }\nfunction update(self) self.object:move(vec3(self.step, 0, 0)) end";
    World world;
    UndoStack history;
    editor::Editor editor;
    editor::Output output;
    std::unique_ptr<app::Game> game;
    PlayState state = PlayState::Edit;
    bool gameHasInput = false;
    ScriptFiles scripts;
    Uuid crate, other;
};
} // namespace

// Design v3 12.2: change values in the inspector during play, then stop.
VX_TEST("editor.play_changes_a_copy_and_stop_brings_everything_back") {
    PlaySession session;
    ImGuiIO& io = ImGui::GetIO();
    session.editor.select(session.crate);
    session.frames(3);
    const WorldState before = capture(session.world);
    const uint64_t state = session.history.state();

    session.press(ImGuiKey_F5);
    CHECK(session.game && session.state == PlayState::Playing);
    CHECK(session.editor.selectedEntity() == session.crate); // still
    const float x = session.played(session.crate).x;
    session.frames(10);
    CHECK(std::abs(session.played(session.crate).x - x - 10.0f) < 0.01f);

    // The first number of the inspector: x. While it is dragged, it is what the user makes of it, although the script goes on.
    const ImVec2 field(1376, 152);
    session.moveTo(field);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    session.frames(2);
    const float start = session.played(session.crate).x;
    for (int i = 1; i <= 10; ++i) {
        io.AddMousePosEvent(field.x - float(i) * 40.0f, field.y);
        session.frame();
    }
    const float held = session.played(session.crate).x;
    CHECK_MSG(held < start - 5.0f, "{} after dragging, {} before", held, start);
    session.frames(20);
    CHECK_MSG(std::abs(session.played(session.crate).x - held) < 1.5f, "{} was held, now it is {}", held, session.played(session.crate).x);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    session.frames(22);
    CHECK(session.played(session.crate).x > held + 15.0f); // the script goes on from there
    CHECK(session.played(session.other).x > 60.0f);         // the other copy was not changed

    // Nothing else is possible.
    session.press(ImGuiKey_Delete);
    session.press(ImGuiKey_Z, {ImGuiMod_Ctrl});
    session.press(ImGuiKey_D, {ImGuiMod_Ctrl});
    session.press(ImGuiKey_G, {ImGuiMod_Ctrl});
    session.press(ImGuiKey_2);
    CHECK(session.game->world().find(session.crate) != entt::null);

    // Pause, one frame at a time, and flying around.
    session.press(ImGuiKey_F6);
    CHECK(session.state == PlayState::Paused);
    const float paused = session.played(session.crate).x;
    session.frames(5);
    CHECK(session.played(session.crate).x == paused);
    session.press(ImGuiKey_F7);
    CHECK(std::abs(session.played(session.crate).x - paused - 1.0f) < 0.01f);
    session.moveTo({kDisplay.x * 0.5f, kDisplay.y * 0.55f});
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    session.frames(3);
    io.AddKeyEvent(ImGuiKey_W, true);
    session.frames(20);
    io.AddKeyEvent(ImGuiKey_W, false);
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    session.frames(2);
    CHECK(session.game->hasFreeCamera());
    session.press(ImGuiKey_F6);
    CHECK(session.state == PlayState::Playing && !session.game->hasFreeCamera());

    session.press(ImGuiKey_F5);
    CHECK(!session.game && session.state == PlayState::Edit);
    CHECK(capture(session.world) == before);
    CHECK(session.history.state() == state && session.history.undoName() == "Move");
    CHECK(session.editor.selectedEntity() == session.crate);
    CHECK(session.editor.state().tools.active == editor::Tool::Select);
    session.press(ImGuiKey_Z, {ImGuiMod_Ctrl}); // and undo works again
    CHECK(session.world.registry().get<Transform>(session.world.find(session.crate)).position == glm::vec3(10, 0, 0));
}

// Design v3 7.1: a click on the running game gives it the keyboard and the mouse; while it is paused, a click selects.
VX_TEST("editor.a_click_on_the_running_game_gives_it_the_input") {
    PlaySession session;
    const ImVec2 middle{kDisplay.x * 0.5f, kDisplay.y * 0.45f};
    session.press(ImGuiKey_F5);
    session.press(ImGuiKey_F6);
    session.click(middle);
    CHECK_MSG(!session.gameHasInput && session.state == PlayState::Paused, "{} {}", session.gameHasInput, int(session.state));
    session.press(ImGuiKey_F6);
    session.click(middle);
    CHECK(session.gameHasInput && !session.output.pick);
    const glm::mat4 before = session.game->play().pose(session.game->play().findByName("camera"));
    ImGui::GetIO().AddKeyEvent(ImGuiKey_W, true); // even if the GUI knew about it, nobody flies around
    session.frames(10);
    CHECK(session.game->play().pose(session.game->play().findByName("camera")) == before);
}

VX_TEST("editor.voxels_that_float_are_put_down_before_play") {
    PlaySession session;
    setVoxels(session.world, {}, std::vector{runAt({0, 0, 0}, kDefaultNumber, 3)});
    updateDerived(session.world);
    session.moveTo({kDisplay.x * 0.5f, kDisplay.y * 0.55f});
    session.press(ImGuiKey_A, {ImGuiMod_Ctrl});
    session.press(ImGuiKey_D, {ImGuiMod_Ctrl}); // the copy floats
    CHECK(session.editor.state().floating.has_value());
    session.press(ImGuiKey_F5);
    session.frames(3);
    CHECK(session.game && countVoxels(session.game->world().looseVoxels()) == 6);
    session.press(ImGuiKey_F5);
    session.frames(3);
    CHECK(countVoxels(session.world.looseVoxels()) == 6 && !session.editor.state().floating);
    CHECK(session.editor.state().selection.cells.count() == 3); // still selected
}

VX_TEST("editor.scripts_are_attached_and_their_values_saved") {
    PlaySession session;
    // As the menu does it.
    editor::Output out;
    session.editor.select(session.crate);
    session.frames(3);
    const auto scripts = [&] { return session.world.registry().get<Scripts>(session.world.find(session.crate)).list; };
    CHECK(scripts().size() == 1 && scripts()[0].properties.empty());
    // Find the property in the inspector by dragging along its column.
    const auto isChanged = [&] { return !scripts()[0].properties.empty(); };
    for (float y = 350; y < 480 && !isChanged(); y += 5.0f) {
        session.moveTo({1480, y});
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        session.frames(2);
        ImGui::GetIO().AddMousePosEvent(1560, y);
        session.frames(3);
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        session.frames(2);
    }
    CHECK(isChanged() && scripts()[0].properties[0].name == "step" && std::get<double>(scripts()[0].properties[0].value) > 1.0);
    CHECK(session.world.registry().get<Scripts>(session.world.find(session.other)).list == scripts()); // linked copies share it
    session.press(ImGuiKey_Z, {ImGuiMod_Ctrl});
    CHECK(scripts()[0].properties.empty());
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
        updateDerived(world);
        world.events().sink<EntityDestroyed>().connect<&editor::Editor::onEntityDestroyed>(editor);
        grey = addMaterial(world, "Grey");
        wood = addMaterial(world, "Wood");
        VoxelVolume plate;
        fillBox(plate, {-20, -8, -20}, {20, -4, 20}, grey); // its surface is at y = -4
        setVoxels(world, {}, allRuns(plate));
        VoxelVolume box;
        fillBox(box, {-2, 0, -2}, {2, 3, 2}, wood);
        crateDefinition = addDefinition(world, box, "Crate");
        addEntity(world, "Camera", {Transform{{0, 60, 0}, glm::angleAxis(glm::radians(-90.0f), glm::vec3(1, 0, 0))}, Camera{1.0f, 1000.0f}, ActiveCamera{}});
        crate = addEntity(world, "Crate", {at({12, -4, -12}), GroupRef{crateDefinition}});
        light = addEntity(world, "Light", {at({-15, 5, 15}), PointLight{}});
        updateDerived(world);
        frames(5);
        findImage();
        start = capture(world);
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
    void afterFrame() override { // the same order as in the app
        for (const Edit& edit : output.edits) {
            if (refuses) {
                editor.onEditRefused(edit, "test");
                continue;
            }
            const std::string error = history.perform(world, edit);
            CHECK_MSG(error.empty(), "{}: {}", edit.name, error);
        }
        for (const editor::Request request : output.requests) {
            if (request == editor::Request::Undo) history.undo(world);
            if (request == editor::Request::Redo) history.redo(world);
            if (request == editor::Request::Save) saved = capture(world);
        }
        world.events().update();
        updateDerived(world);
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
    void clickAt(glm::vec3 p, ImGuiKey modifier = ImGuiKey_None) {
        if (modifier) ImGui::GetIO().AddKeyEvent(modifier, true);
        click(screen(p));
        frames(4);
        if (modifier) ImGui::GetIO().AddKeyEvent(modifier, false);
        frames(40); // so that the next click is not a double-click
    }
    void clickSky() {
        click({imageMin.x + 5, imageMin.y + 5});
        frames(44);
    }
    void doubleClickAt(glm::vec3 p) {
        click(screen(p));
        click(screen(p));
        frames(44);
    }
    // Drags a rectangle from one cell to another on a surface; then the mouse goes `layers` up or down from there.
    void dragBox(glm::vec3 from, glm::vec3 to, int layers = 0, ImGuiKey modifier = ImGuiKey_None) {
        ImGuiIO& io = ImGui::GetIO();
        moveTo(screen(from));
        if (modifier) io.AddKeyEvent(modifier, true);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frames(4);
        moveTo(screen(to));
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        if (modifier) io.AddKeyEvent(modifier, false);
        frames(2);
        if (layers != 0) moveTo(screen(to + glm::vec3(0, layers, 0)));
    }
    void finishBox() {
        frames(40);
        ImGuiIO& io = ImGui::GetIO();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frames(2);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frames(44);
    }
    // Grabs the x arrow at this place and pulls it to the right.
    void dragArrow(glm::vec3 middle, float voxels) {
        ImGuiIO& io = ImGui::GetIO();
        const ImVec2 from = screen(middle);
        const float grab = (imageMax.x - imageMin.x) * 0.03f, pixels = (screen(middle + glm::vec3(1, 0, 0)).x - from.x) * voxels;
        moveTo({from.x + grab, from.y});
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frames(2);
        for (int i = 1; i <= 10; ++i) {
            io.AddMousePosEvent(from.x + grab + pixels * float(i) / 10.0f, from.y + 2.0f);
            frame();
        }
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frames(44);
    }
    void build(glm::ivec3 lo, glm::ivec3 hi) { // loose voxels of the Default material, as one step
        std::vector<VoxelRun> runs;
        for (int z = lo.z; z < hi.z; ++z)
            for (int y = lo.y; y < hi.y; ++y) runs.push_back(runAt({lo.x, y, z}, kDefaultNumber, hi.x - lo.x));
        CHECK(history.perform(world, {"Build", {voxelEdit(world, {}, runs)}, 0, true}).empty());
        updateAndDraw();
    }
    void updateAndDraw() { // after a change that did not go through the editor
        updateDerived(world);
        frame();
    }
    void undoAll() {
        while (history.canUndo()) press(ImGuiKey_Z, {ImGuiMod_Ctrl});
    }

    const editor::Editor::State& state() const { return editor.state(); }
    std::size_t selectedVoxels() const { return state().selection.cells.count(); }
    bool isOnlySelected(Uuid entity) const { return state().selection == editor::Selection{{}, {entity}}; }
    const VoxelVolume& loose() const { return world.looseVoxels(); }
    uint64_t looseCount() const { return countVoxels(loose()); }
    const VoxelVolume& crateVoxels() const { return *world.volume(crateDefinition); }
    uint64_t crateCount() const { return countVoxels(crateVoxels()); }
    Uuid definitionOf(Uuid group) const { return world.registry().get<GroupRef>(world.find(group)).definition; }
    glm::vec3 positionOf(Uuid id) const { return world.registry().get<Transform>(world.find(id)).position; }
    Uuid entityNamed(std::string_view name) const {
        for (const auto [e, id, n] : world.registry().view<const PersistentId, const Name>().each())
            if (n.value == name) return id.value;
        return {};
    }

    World world;
    UndoStack history;
    editor::Editor editor;
    editor::Output output;
    MaterialNumber grey = 0, wood = 0;
    Uuid crateDefinition, crate, light;
    WorldState start;
    std::optional<WorldState> saved;
    bool refuses = false; // the app cannot perform edits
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
    editor::PickAnswer answer(const editor::PickQuestion& question) {
        glm::mat4 camera(1.0f);
        for (const auto [e, pose] : world.registry().view<const WorldTransform, const ActiveCamera>().each()) camera = pose.worldFromLocal;
        const Ray ray = cameraRay(camera, 1.0f, float(kRender.x) / float(kRender.y), (glm::vec2(question.pixel) + 0.5f) / glm::vec2(kRender));
        const editor::ViewAdditions additions = editor.additions(world);
        std::vector<PlacedVolume> volumes = placedVolumes(world, additions.openGroup);
        if (additions.selection) volumes.push_back({{}, {}, additions.selection, additions.selectionOrigin, 0});
        editor::PickAnswer result{.id = question.id, .pixel = question.pixel};
        float nearest = 1e9f;
        for (const PlacedVolume& placed : volumes) { // the last one wins where several have a voxel
            const std::optional<VoxelHit> hit = raycast(*placed.volume, {ray.origin - glm::vec3(placed.origin), ray.direction});
            if (!hit || hit->distance > nearest + 1e-3f) continue;
            nearest = hit->distance;
            result.hit = true;
            result.entity = placed.entity;
            result.cell = hit->cell + placed.origin;
            result.normal = hit->normal;
        }
        for (const auto [entity, id, water] : world.registry().view<const PersistentId, const WaterSurface>().each()) { // calm
            const float distance = (float(water.corner.y + water.highest) - ray.origin.y) / ray.direction.y;
            const glm::ivec3 cell = glm::floor(ray.origin + ray.direction * distance - glm::vec3(0, 0.5f, 0));
            if (distance <= 0.0f || distance > nearest || !water.has({cell.x, cell.z})) continue;
            nearest = distance;
            result.hit = true;
            result.entity = id.value;
            result.cell = cell;
            result.normal = {0, 1, 0};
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
constexpr uint64_t kPlate = 40 * 40 * 4, kCrate = 4 * 3 * 4;
} // namespace

VX_TEST("editor.click_selects") {
    ToolSession s;
    s.clickAt(kCrateTop);
    CHECK(s.isOnlySelected(s.crate));
    s.clickAt({-15, 5, 15}); // the light's icon is in front of the plate
    CHECK(s.isOnlySelected(s.light));
    s.clickAt(onPlate(3, 4)); // a loose voxel
    CHECK(s.selectedVoxels() == 1 && s.state().selection.entities.empty() && s.state().selection.cells.contains({3, -5, 4}));
    s.clickAt(onPlate(5, 4), ImGuiMod_Shift); // Shift adds ...
    CHECK(s.selectedVoxels() == 2);
    s.clickAt(kCrateTop, ImGuiMod_Shift);
    CHECK(s.selectedVoxels() == 2 && s.state().selection.entities == std::vector{s.crate}); // ... of all kinds ...
    s.clickAt(onPlate(3, 4), ImGuiMod_Alt); // ... and Alt takes away
    CHECK(s.selectedVoxels() == 1 && s.state().selection.cells.contains({5, -5, 4}));
    s.clickAt(kCrateTop, ImGuiMod_Ctrl); // Ctrl as well: some desktops keep Alt for themselves
    CHECK(s.selectedVoxels() == 1 && s.state().selection.entities.empty());
    s.clickSky();
    CHECK(s.state().selection.empty());
    CHECK(s.history.stepCount() == 0 && capture(s.world) == s.start);
}

VX_TEST("editor.brushes") {
    ToolSession s;
    // Place: one stroke is one layer and one undo step, without gaps although the mouse jumps.
    s.press(ImGuiKey_2);
    s.drag({onPlate(-15, -10), onPlate(10, -10), onPlate(10, 0)});
    for (int x = -15; x <= 10; ++x) CHECK_MSG(cellAt(s.loose(), {x, -4, -10}) == kDefaultNumber, "gap at {}", x);
    for (int z = -10; z <= 0; ++z) CHECK(cellAt(s.loose(), {10, -4, z}) != kAir);
    CHECK(s.looseCount() == kPlate + 26 + 10); // and nothing on top of itself
    CHECK(s.history.stepCount() == 1 && s.history.undoName() == "Place voxels");

    // Erase: removes one layer, does not drill down.
    s.press(ImGuiKey_3);
    s.drag({onPlate(-10, 10), onPlate(-8, 10), onPlate(-10, 10)});
    for (int x = -10; x <= -8; ++x) CHECK(cellAt(s.loose(), {x, -5, 10}) == kAir && cellAt(s.loose(), {x, -6, 10}) != kAir);

    // Pick a material, then use it: the shape stays.
    s.press(ImGuiKey_5);
    s.clickAt(kCrateTop);
    CHECK(s.state().tools.material == s.wood);
    const uint64_t solid = s.looseCount();
    s.press(ImGuiKey_4);
    s.drag({onPlate(-18, -18), onPlate(0, -18)});
    CHECK(s.looseCount() == solid);
    for (int x = -18; x <= 0; ++x) CHECK(cellAt(s.loose(), {x, -5, -18}) == s.wood && cellAt(s.loose(), {x, -6, -18}) == s.grey);
    CHECK(s.history.undoName() == "Paint voxels");

    s.undoAll();
    CHECK(capture(s.world) == s.start);
}

VX_TEST("editor.closed_groups_are_protected") { // design v2.5 3.1
    ToolSession s;
    s.press(ImGuiKey_3);
    s.clickAt(kCrateTop);
    CHECK(s.state().notice.text.find("\"Crate\"") != std::string::npos); // it says why
    s.press(ImGuiKey_4);
    s.drag({onPlate(6, -12), kCrateTop, onPlate(18, -12)}); // over the crate: only what is loose changes
    CHECK(cellAt(s.loose(), {6, -5, -12}) == kDefaultNumber && s.crateCount() == kCrate);
    CHECK(s.crateVoxels().usage == (std::map<MaterialNumber, uint64_t>{{s.wood, kCrate}}));
    s.press(ImGuiKey_7);
    s.dragBox({11.5f, -1.0f, -10.5f}, {13.5f, -1.0f, -13.5f}, -6); // from its top through it into the plate
    s.finishBox();
    CHECK(s.crateCount() == kCrate && s.looseCount() == kPlate - 3 * 4 * 3);
    s.undoAll();
    CHECK(capture(s.world) == s.start);
}

VX_TEST("editor.voxels_can_be_placed_anywhere") {
    ToolSession s;
    s.press(ImGuiKey_2);
    s.clickAt(kCrateTop); // on a closed group: it stays as it is, the new voxel is loose
    CHECK(s.crateCount() == kCrate && cellAt(s.loose(), {12, -1, -12}) != kAir);
    s.drag({{18.5f, -4.0f, 5.5f}, {24.5f, -4.0f, 5.5f}}); // past the edge of the plate
    for (int x = 18; x <= 24; ++x) CHECK(cellAt(s.loose(), {x, -4, 5}) != kAir);
    s.clickAt({30.5f, 0.0f, 12.5f}); // where nothing is, the floor is at y = 0
    CHECK(cellAt(s.loose(), {30, 0, 12}) != kAir);
    s.press(ImGuiKey_6);
    s.dragBox({-40.5f, 0.0f, 0.5f}, {-30.5f, 0.0f, 3.5f}, 6);
    CHECK(s.history.stepCount() == 3); // nothing happens until the last click
    s.finishBox();
    CHECK(cellAt(s.loose(), {-35, 5, 2}) != kAir && cellAt(s.loose(), {-35, 6, 2}) == kAir);
    s.undoAll();
    CHECK(capture(s.world) == s.start);
}

VX_TEST("editor.only_empty_places_are_filled") { // design v2.5 3.1: no voxels inside of others that nobody sees
    ToolSession s;
    s.press(ImGuiKey_2);
    s.drag({onPlate(6, -12), onPlate(17, -12)}); // straight through the crate
    CHECK(cellAt(s.loose(), {9, -4, -12}) != kAir && cellAt(s.loose(), {14, -4, -12}) != kAir);
    for (int x = 10; x < 14; ++x) CHECK(cellAt(s.loose(), {x, -4, -12}) == kAir);
    s.press(ImGuiKey_Z, {ImGuiMod_Ctrl});
    s.press(ImGuiKey_6);
    s.dragBox(onPlate(8, -8), onPlate(16, -17), 4); // over all of it
    s.finishBox();
    CHECK(s.looseCount() == kPlate + 9 * 10 * 4 - kCrate && s.crateCount() == kCrate);
    s.undoAll();
    CHECK(capture(s.world) == s.start);
}

VX_TEST("editor.box_tools") { // drag a rectangle, move for the depth, click
    ToolSession s;
    s.press(ImGuiKey_6);
    s.dragBox(onPlate(-5, 8), onPlate(-19, 18), 4); // backwards is fine, too
    CHECK(capture(s.world) == s.start);
    s.finishBox();
    CHECK_MSG(s.looseCount() == kPlate + 15 * 11 * 4, "{} new voxels", s.looseCount() - kPlate);
    CHECK(cellAt(s.loose(), {-19, -4, 8}) != kAir && cellAt(s.loose(), {-5, -1, 18}) != kAir);
    CHECK(s.history.stepCount() == 1 && s.history.undoName() == "Fill box");

    s.press(ImGuiKey_7);
    s.dragBox(onPlate(9, 15), onPlate(19, 19), -3);
    s.finishBox();
    CHECK(s.looseCount() == kPlate + 15 * 11 * 4 - 11 * 5 * 3);
    CHECK(cellAt(s.loose(), {9, -7, 15}) == kAir && cellAt(s.loose(), {9, -8, 15}) != kAir);
    CHECK(s.history.stepCount() == 2 && s.history.undoName() == "Erase box");

    s.dragBox(onPlate(-18, -18), onPlate(-12, -12)); // without moving it is one layer; the wheel adds more
    ImGui::GetIO().AddMouseWheelEvent(0.0f, -1.0f);
    s.frames(2);
    s.finishBox();
    CHECK(s.looseCount() == kPlate + 15 * 11 * 4 - 11 * 5 * 3 - 7 * 7 * 2);

    const WorldState now = capture(s.world);
    s.dragBox(onPlate(0, 0), onPlate(5, 5)); // Esc gives up
    s.press(ImGuiKey_Escape);
    CHECK(!s.state().tools.stroke && s.state().tools.active == editor::Tool::BoxErase);
    s.frames(44);
    CHECK(capture(s.world) == now);
    s.undoAll();
    CHECK(capture(s.world) == s.start);
}

VX_TEST("editor.box_select") {
    ToolSession s;
    s.press(ImGuiKey_8);
    s.dragBox(onPlate(-10, 5), onPlate(-6, 7)); // the surface itself
    s.finishBox();
    CHECK(s.selectedVoxels() == 5 * 3 && s.state().selection.cells.contains({-10, -5, 5}));
    s.dragBox(onPlate(17, 15), onPlate(18, 15), -3, ImGuiMod_Shift); // adds
    s.finishBox();
    CHECK(s.selectedVoxels() == 5 * 3 + 2 * 3 && s.state().selection.cells.contains({18, -7, 15}));
    s.dragBox(onPlate(-10, 5), onPlate(-9, 7), 0, ImGuiMod_Alt); // takes away
    s.finishBox();
    CHECK(s.selectedVoxels() == 3 * 3 + 2 * 3);

    s.dragBox(onPlate(8, -16), onPlate(16, -9), 4); // a group that is completely inside; the box starts above the plate
    s.finishBox();
    CHECK(s.isOnlySelected(s.crate));
    s.dragBox(onPlate(8, -16), onPlate(12, -9), 4); // only a part of it: groups are not taken apart
    s.finishBox();
    CHECK(s.state().selection.empty() && !s.state().notice.text.empty());
    s.dragBox(onPlate(-18, 13), onPlate(-12, 18), 14); // lights as well
    s.finishBox();
    CHECK(s.isOnlySelected(s.light));

    s.press(ImGuiKey_A, {ImGuiMod_Ctrl});
    CHECK(s.selectedVoxels() == kPlate && s.state().selection.entities.empty());
    CHECK(s.history.stepCount() == 0 && capture(s.world) == s.start);
}

VX_TEST("editor.brush_select") {
    ToolSession s;
    s.press(ImGuiKey_9);
    s.drag({onPlate(-10, 0), onPlate(-1, 0)});
    CHECK(s.selectedVoxels() == 10 && s.state().selection.cells.contains({-5, -5, 0}));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    s.drag({onPlate(6, -12), kCrateTop, onPlate(18, -12)}); // the crate is not on this level
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    CHECK(s.selectedVoxels() > 10 && s.state().selection.cells.contains({6, -5, -12}) && s.state().selection.entities.empty());
    const std::size_t before = s.selectedVoxels();
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, true);
    s.drag({onPlate(-10, 0), onPlate(-9, 0)});
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, false);
    CHECK(s.selectedVoxels() == before - 2);
    s.drag({onPlate(0, 10), onPlate(0, 12)});
    CHECK(s.selectedVoxels() == 3 && s.history.stepCount() == 0);
}

VX_TEST("editor.select_connected") {
    ToolSession s;
    s.build({-10, -4, 0}, {-4, -1, 3}); // 6 x 3 x 3 voxels of another material
    s.press(ImGuiKey_0);
    s.clickAt({-7.5f, -1.0f, 1.5f});
    CHECK(s.selectedVoxels() == 6 * 3 * 3);
    s.clickAt(onPlate(5, 5), ImGuiMod_Shift);
    CHECK(s.selectedVoxels() == kPlate + 6 * 3 * 3);
    s.clickAt({-7.5f, -1.0f, 1.5f}, ImGuiMod_Alt);
    CHECK(s.selectedVoxels() == kPlate);
    s.clickAt(kCrateTop); // in a group that is not open: the selection stays
    CHECK(s.selectedVoxels() == kPlate && !s.state().notice.text.empty());
    s.press(ImGuiKey_Delete);
    CHECK(s.looseCount() == 6 * 3 * 3 && s.state().selection.empty());
    s.undoAll();
    CHECK(capture(s.world) == s.start);
}

// ---- floating voxels: nothing on the way is damaged (design v2.5 4)

VX_TEST("editor.moved_voxels_float_until_they_are_deselected") {
    ToolSession s;
    s.build({-10, -4, 0}, {-6, -1, 1}); // 4 x 3 x 1
    s.build({-3, -4, 0}, {-2, 0, 1});   // a pole of 4 voxels in the way
    const WorldState built = capture(s.world);
    s.press(ImGuiKey_0);
    s.clickAt({-8.5f, -1.0f, 0.5f});
    CHECK(s.selectedVoxels() == 12);
    s.dragArrow({-8.0f, -2.5f, 0.5f}, 6.2f); // over the pole
    CHECK(s.history.stepCount() == 3 && s.history.undoName() == "Move voxels");
    CHECK(s.state().floating && s.looseCount() == kPlate + 4); // not in the world for now
    CHECK(s.editor.additions(s.world).selectionOrigin == glm::ivec3(6, 0, 0));
    s.dragArrow({-2.0f, -2.5f, 0.5f}, 5.1f); // and past it
    CHECK(s.history.stepCount() == 3 && s.editor.additions(s.world).selectionOrigin == glm::ivec3(11, 0, 0));
    s.clickSky();
    CHECK(!s.state().floating && s.state().selection.empty() && s.history.stepCount() == 3); // all of it is one step
    CHECK(s.looseCount() == kPlate + 4 + 12 && cellAt(s.loose(), {-3, -4, 0}) != kAir && cellAt(s.loose(), {1, -4, 0}) != kAir && cellAt(s.loose(), {4, -2, 0}) != kAir);
    s.press(ImGuiKey_Z, {ImGuiMod_Ctrl});
    CHECK(capture(s.world) == built);

    // Put down on the pole: only what is there now is replaced.
    s.press(ImGuiKey_0);
    s.clickAt({-8.5f, -1.0f, 0.5f});
    s.dragArrow({-8.0f, -2.5f, 0.5f}, 6.2f);
    s.press(ImGuiKey_3); // another tool puts them down as well
    CHECK(!s.state().floating && s.state().tools.active == editor::Tool::Erase);
    CHECK(s.looseCount() == kPlate + 1 + 12 && s.selectedVoxels() == 12 && s.state().selection.cells.contains({-4, -4, 0})); // still selected, at the new place
    s.undoAll();
    CHECK(capture(s.world) == s.start);
}

VX_TEST("editor.undo_while_voxels_float") {
    ToolSession s;
    s.build({-10, -4, 0}, {-6, -1, 1});
    const WorldState built = capture(s.world);
    s.press(ImGuiKey_0);
    s.clickAt({-8.5f, -1.0f, 0.5f});
    s.dragArrow({-8.0f, -2.5f, 0.5f}, 6.2f);
    CHECK(s.state().floating);
    s.press(ImGuiKey_Z, {ImGuiMod_Ctrl});
    CHECK(!s.state().floating && capture(s.world) == built && s.selectedVoxels() == 12); // as before the move
    CHECK(s.state().selection.cells.contains({-10, -4, 0}));
    s.press(ImGuiKey_Y, {ImGuiMod_Ctrl}); // redo puts them where they were floating
    CHECK(s.looseCount() == kPlate + 12 && cellAt(s.loose(), {-4, -4, 0}) != kAir && cellAt(s.loose(), {-10, -4, 0}) == kAir);
    s.press(ImGuiKey_Z, {ImGuiMod_Ctrl});
    CHECK(capture(s.world) == built);
    s.press(ImGuiKey_0);
    s.clickAt({-8.5f, -1.0f, 0.5f});

    // Saving includes them.
    s.dragArrow({-8.0f, -2.5f, 0.5f}, 6.2f);
    s.press(ImGuiKey_S, {ImGuiMod_Ctrl});
    CHECK(s.saved && !s.state().floating && s.looseCount() == kPlate + 12 && *s.saved == capture(s.world));

    // An automatic copy as well, without putting them down.
    s.dragArrow({-2.0f, -2.5f, 0.5f}, 3.2f);
    CHECK(s.state().floating && s.looseCount() == kPlate);
    const std::optional<Edit> landing = s.editor.unfinishedMove(s.world);
    CHECK(landing && s.state().floating);
    mustApply(s.world, landing->commands[0]);
    CHECK(s.looseCount() == kPlate + 12 && cellAt(s.loose(), {-1, -4, 0}) != kAir);
}

VX_TEST("editor.nothing_is_lost_when_an_edit_is_refused") {
    ToolSession s;
    s.build({-10, -4, 0}, {-6, -1, 1});
    const WorldState built = capture(s.world);
    s.press(ImGuiKey_0);
    s.clickAt({-8.5f, -1.0f, 0.5f});
    s.refuses = true;
    s.dragArrow({-8.0f, -2.5f, 0.5f}, 6.2f);
    CHECK(!s.state().floating && capture(s.world) == built && s.selectedVoxels() == 12);
    s.refuses = false;
    s.dragArrow({-8.0f, -2.5f, 0.5f}, 6.2f);
    CHECK(s.state().floating);
    s.refuses = true;
    s.clickSky();
    CHECK(s.state().floating && s.selectedVoxels() == 12); // they float on
    s.refuses = false;
    s.clickSky();
    CHECK(!s.state().floating && s.looseCount() == kPlate + 12);
    s.undoAll();
    CHECK(capture(s.world) == s.start);
}

VX_TEST("editor.copied_voxels_float") {
    ToolSession s;
    s.build({-10, -4, 0}, {-6, -1, 1});
    s.press(ImGuiKey_0);
    s.clickAt({-8.5f, -1.0f, 0.5f});
    s.press(ImGuiKey_D, {ImGuiMod_Ctrl});
    CHECK(s.state().floating && s.looseCount() == kPlate + 12 && s.history.stepCount() == 1);
    CHECK(s.editor.additions(s.world).selectionOrigin == glm::ivec3(5, 0, 0)); // next to the original
    s.press(ImGuiKey_Z, {ImGuiMod_Ctrl}); // it was never put down: nothing else is undone
    CHECK(!s.state().floating && s.history.stepCount() == 1 && s.looseCount() == kPlate + 12 && s.state().selection.empty());

    s.press(ImGuiKey_0);
    s.clickAt({-8.5f, -1.0f, 0.5f});
    s.clickAt(kCrateTop, ImGuiMod_Shift); // refused by this tool
    s.press(ImGuiKey_1);
    s.clickAt(kCrateTop, ImGuiMod_Shift);
    CHECK(s.selectedVoxels() == 12 && s.state().selection.entities.size() == 1);
    s.press(ImGuiKey_D, {ImGuiMod_Ctrl});
    s.clickSky();
    CHECK(s.history.stepCount() == 2 && s.history.undoName() == "Duplicate selection"); // both kinds in one step
    CHECK(s.looseCount() == kPlate + 24 && s.world.find(s.entityNamed("Crate 2")) != entt::null);
    s.undoAll();
    CHECK(capture(s.world) == s.start);
}

// ---- groups

// In a slow frame, the mouse can leave a button and be pressed on the image at once.
VX_TEST("editor.click_right_after_a_button") {
    ToolSession s;
    s.build({-10, -4, 0}, {-4, 0, 1});
    s.press(ImGuiKey_0);
    ImVec2 button(s.imageMin.x + 30.0f, s.imageMin.y - 4.0f);
    s.moveTo(button);
    while (!ImGui::IsAnyItemHovered() && button.y > 0.0f) s.moveTo({button.x, button.y -= 4.0f});
    CHECK(button.y > 0.0f);

    ImGuiIO& io = ImGui::GetIO();
    const ImVec2 wall = s.screen({-6.5f, 0.0f, 0.5f});
    io.AddMousePosEvent(wall.x, wall.y);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    s.frame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    s.frames(44);
    CHECK_MSG(s.selectedVoxels() > 0, "the click was lost");

    // Clicks between the buttons over the image do not reach the voxels behind them.
    const std::size_t selected = s.selectedVoxels();
    s.click({s.imageMin.x + 10.0f, s.imageMin.y + 10.0f});
    s.frames(44);
    CHECK(s.selectedVoxels() == selected);
}

VX_TEST("editor.select_and_group") { // what the redesign is about (ADR-0032)
    ToolSession s;
    s.build({-10, -4, 0}, {-4, 0, 1}); // a small wall
    const WorldState built = capture(s.world);
    s.press(ImGuiKey_8);
    s.dragBox(onPlate(-1, 4), onPlate(-13, -3), 6);
    s.finishBox();
    CHECK(s.selectedVoxels() == 6 * 4 && capture(s.world) == built);

    s.press(ImGuiKey_G, {ImGuiMod_Ctrl});
    const Uuid group = s.entityNamed("Group");
    CHECK(s.isOnlySelected(group) && s.state().tools.active == editor::Tool::Select);
    const VoxelVolume& volume = *s.world.volume(s.definitionOf(group));
    CHECK(countVoxels(volume) == 24 && s.looseCount() == kPlate);
    CHECK((solidBounds(volume) == CellBox{{-3, 0, 0}, {3, 4, 1}}) && s.positionOf(group) == glm::vec3(-7, -4, 0)); // it stands on its position
    CHECK(s.history.undoName() == "Group voxels" && s.world.sceneEntities().front() == group); // loose voxels were behind everything

    // It moves as one, over other voxels without harming them.
    s.dragArrow({-7.0f, -2.0f, 0.5f}, 19.3f);
    CHECK_MSG(s.positionOf(group) == glm::vec3(12, -4, 0), "{}", s.positionOf(group).x);
    CHECK(s.looseCount() == kPlate && !s.state().floating);
    s.press(ImGuiKey_Z, {ImGuiMod_Ctrl});

    s.press(ImGuiKey_G, {ImGuiMod_Ctrl, ImGuiMod_Shift}); // the same voxels as before, loose again and selected
    CHECK(s.world.find(group) == entt::null && s.history.undoName() == "Ungroup \"Group\"" && s.selectedVoxels() == 24);
    CHECK(capture(s.world).looseVoxels == built.looseVoxels && capture(s.world).entities == built.entities);
    s.undoAll();
    CHECK(capture(s.world) == s.start);
}

VX_TEST("editor.an_open_group_owns_what_is_drawn") {
    ToolSession s;
    s.doubleClickAt(kCrateTop);
    CHECK(s.state().openGroup == s.crate && s.state().selection.empty() && s.editor.additions(s.world).openGroup == s.crate);
    s.press(ImGuiKey_2);
    s.clickAt(onPlate(0, 0)); // far from the others: a group has no size
    CHECK(s.crateCount() == kCrate + 1 && s.looseCount() == kPlate && cellAt(s.crateVoxels(), {0 - 12, 0, 0 + 12}) != kAir);

    // Everything else is out of reach meanwhile, also loose voxels.
    const WorldState now = capture(s.world);
    s.press(ImGuiKey_3);
    s.clickAt(onPlate(-10, 10));
    s.press(ImGuiKey_4);
    s.clickAt(onPlate(-10, 10));
    s.press(ImGuiKey_7);
    s.dragBox(onPlate(-10, 10), onPlate(-8, 12), -2);
    s.finishBox();
    CHECK(capture(s.world) == now && s.state().openGroup == s.crate);

    // Some of its voxels leave the group.
    s.press(ImGuiKey_1);
    s.clickAt({0.5f, -3.0f, 0.5f});
    CHECK(s.selectedVoxels() == 1 && s.state().selection.cells.contains({-12, 0, 12}));
    s.press(ImGuiKey_G, {ImGuiMod_Ctrl, ImGuiMod_Shift});
    CHECK(s.crateCount() == kCrate && cellAt(s.loose(), {0, -4, 0}) != kAir && s.state().openGroup.isNull() && s.selectedVoxels() == 1);

    s.doubleClickAt(kCrateTop);
    CHECK(s.state().openGroup == s.crate);
    s.clickAt(onPlate(-10, 10)); // a click outside only deselects ...
    CHECK(s.state().openGroup == s.crate && s.state().selection.empty());
    s.doubleClickAt(onPlate(-10, 10)); // ... a double-click closes
    CHECK(s.state().openGroup.isNull());
    s.doubleClickAt(kCrateTop);
    s.press(ImGuiKey_Escape); // as does Esc
    CHECK(s.state().openGroup.isNull() && s.isOnlySelected(s.crate));
    CHECK(s.history.stepCount() == 2); // opening and closing are not steps
    s.undoAll();
    CHECK(capture(s.world) == s.start);
}

VX_TEST("editor.voxels_join_an_existing_group") {
    ToolSession s;
    s.press(ImGuiKey_2);
    s.drag({onPlate(5, -12), onPlate(8, -12)});
    s.press(ImGuiKey_0);
    s.clickAt({6.5f, -3.0f, -11.5f});
    CHECK(s.selectedVoxels() == 4);
    s.clickAt(kCrateTop); // refused, and the selection stays
    editor::Editor::State& state = const_cast<editor::Editor::State&>(s.state());
    state.tools.active = editor::Tool::Select; // the button "Add to group..."
    state.tools.choosesGroup = true;
    s.clickAt(onPlate(-5, 5)); // that is no group
    CHECK(s.state().tools.choosesGroup && s.selectedVoxels() == 4);
    s.clickAt(kCrateTop);
    CHECK(s.looseCount() == kPlate && s.crateCount() == kCrate + 4 && !s.state().tools.choosesGroup);
    CHECK(cellAt(s.crateVoxels(), {5 - 12, 0, 0}) == kDefaultNumber && cellAt(s.crateVoxels(), {0, 0, 0}) == s.wood);
    CHECK(s.isOnlySelected(s.crate) && s.history.undoName() == "Add voxels to \"Crate\"");
    s.undoAll();
    CHECK(capture(s.world) == s.start);
}

VX_TEST("editor.duplicate_and_duplicate_linked") {
    ToolSession s;
    s.clickAt(kCrateTop);
    s.press(ImGuiKey_D, {ImGuiMod_Ctrl});
    const Uuid copy = s.entityNamed("Crate 2");
    CHECK(s.isOnlySelected(copy) && s.definitionOf(copy) != s.crateDefinition && s.positionOf(copy) == glm::vec3(17, -4, -12)); // next to it
    s.press(ImGuiKey_Delete);
    CHECK(capture(s.world).entities == s.start.entities);

    s.clickAt(kCrateTop);
    s.press(ImGuiKey_D, {ImGuiMod_Ctrl, ImGuiMod_Shift});
    const Uuid linked = s.entityNamed("Crate 2");
    CHECK(s.isOnlySelected(linked) && s.definitionOf(linked) == s.crateDefinition);
    s.doubleClickAt({17.5f, -1.0f, -11.5f});
    CHECK(s.state().openGroup == linked);
    s.press(ImGuiKey_3);
    s.clickAt({17.5f, -1.0f, -11.5f}); // one edit changes both
    CHECK(s.crateCount() == kCrate - 1);
    s.press(ImGuiKey_1);
    s.press(ImGuiKey_Escape);
    s.press(ImGuiKey_Delete); // the other one still needs the voxels
    CHECK(s.world.find(linked) == entt::null && s.crateCount() == kCrate - 1);
    s.undoAll();
    CHECK(capture(s.world) == s.start);
}

// What an action makes exists only in the next frame. In 0.5.0 the Inspector asked for the names of several such
// things in the same frame, and the program ended.
VX_TEST("editor.actions_on_several_things_at_once") {
    ToolSession s;
    s.clickAt(kCrateTop);
    s.press(ImGuiKey_D, {ImGuiMod_Ctrl});
    const Uuid second = s.entityNamed("Crate 2");
    constexpr glm::vec3 kSecondTop{17.5f, -1.0f, -11.5f};
    const std::vector<Uuid> crates{s.crate, second};
    const auto selectBoth = [&] {
        s.clickAt(kCrateTop);
        s.clickAt(kSecondTop, ImGuiMod_Shift);
        CHECK(s.state().selection == editor::Selection({}, crates));
    };
    const auto areNewAndSelected = [&](std::size_t count) {
        const std::vector<Uuid>& now = s.state().selection.entities;
        return now.size() == count && std::none_of(now.begin(), now.end(), [&](Uuid id) { return s.world.find(id) == entt::null || id == s.crate || id == second; });
    };
    const WorldState before = capture(s.world);
    selectBoth();
    s.press(ImGuiKey_D, {ImGuiMod_Ctrl});
    CHECK(areNewAndSelected(2) && s.history.undoName() == "Duplicate selection");
    s.press(ImGuiKey_Z, {ImGuiMod_Ctrl});
    selectBoth();
    s.press(ImGuiKey_D, {ImGuiMod_Ctrl, ImGuiMod_Shift});
    CHECK(areNewAndSelected(2) && s.definitionOf(s.state().selection.entities[0]) == s.crateDefinition);
    s.press(ImGuiKey_Z, {ImGuiMod_Ctrl});
    CHECK(capture(s.world) == before);

    selectBoth();
    s.press(ImGuiKey_G, {ImGuiMod_Ctrl});
    const Uuid group = s.entityNamed("Group");
    CHECK(s.isOnlySelected(group));
    s.press(ImGuiKey_D, {ImGuiMod_Ctrl});
    const Uuid copy = s.state().selection.entities.at(0);
    CHECK(copy != group && s.world.find(copy) != entt::null);
    s.press(ImGuiKey_G, {ImGuiMod_Ctrl, ImGuiMod_Shift});
    CHECK(s.world.find(copy) == entt::null && s.state().selection.entities.size() == 2 && s.world.sceneEntities().size() == before.entities.size() + 1);
    s.press(ImGuiKey_Delete);
    s.editor.select(group);
    s.frames(2);
    s.press(ImGuiKey_G, {ImGuiMod_Ctrl, ImGuiMod_Shift});
    CHECK((std::set<Uuid>(s.state().selection.entities.begin(), s.state().selection.entities.end()) == std::set<Uuid>(crates.begin(), crates.end())));
    CHECK(capture(s.world).entities == before.entities);

    // Together with voxels, whose copy floats.
    s.build({-10, -4, 0}, {-4, 0, 1});
    const uint64_t loose = s.looseCount();
    selectBoth();
    s.press(ImGuiKey_0);
    s.clickAt({-7.5f, 0.0f, 0.5f}, ImGuiMod_Shift);
    CHECK(s.selectedVoxels() > 0 && s.state().selection.entities == crates);
    const std::size_t voxels = s.selectedVoxels();
    s.press(ImGuiKey_D, {ImGuiMod_Ctrl});
    CHECK(s.state().floating && areNewAndSelected(2) && s.selectedVoxels() == voxels);
    s.press(ImGuiKey_Escape);
    CHECK(s.looseCount() > loose && !s.state().floating && s.state().selection.empty());

    // An action that the world refuses leaves the selection as it is.
    selectBoth();
    s.refuses = true;
    s.press(ImGuiKey_D, {ImGuiMod_Ctrl});
    CHECK(s.state().selection == editor::Selection({}, crates));
    s.refuses = false;

    s.undoAll();
    CHECK(capture(s.world) == s.start);
}

// The same keys as in the image. ImGui's tree nodes ignore clicks with a key, so in 0.5.0 nothing happened.
VX_TEST("editor.the_scene_panel_selects_several") {
    ToolSession s;
    const auto row = [&](Uuid id) { // "Loose voxels" is the first one, at the size of the test's window
        const std::vector<Uuid>& all = s.world.sceneEntities();
        return ImVec2(100.0f, 101.0f + 19.0f * float(std::find(all.begin(), all.end(), id) - all.begin()));
    };
    const auto click = [&](Uuid id, ImGuiKey key = ImGuiKey_None) {
        if (key) ImGui::GetIO().AddKeyEvent(key, true);
        s.click(row(id));
        if (key) ImGui::GetIO().AddKeyEvent(key, false);
        s.frames(40);
        return s.state().selection.entities;
    };
    using Ids = std::vector<Uuid>;
    CHECK(click(s.crate) == Ids{s.crate});
    CHECK((click(s.light, ImGuiMod_Shift) == Ids{s.crate, s.light}));
    CHECK((click(s.light, ImGuiMod_Shift) == Ids{s.crate, s.light})); // it stays
    CHECK(click(s.crate, ImGuiMod_Ctrl) == Ids{s.light});
    CHECK((click(s.crate, ImGuiMod_Shift) == Ids{s.light, s.crate}));
    CHECK(click(s.light, ImGuiMod_Alt) == Ids{s.crate});
    CHECK(click(s.light) == Ids{s.light});
    // Twice in a row with the key: still only selected, not opened.
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    s.click(row(s.crate));
    s.click(row(s.crate));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    s.frames(40);
    CHECK(s.state().openGroup.isNull() && (s.state().selection.entities == Ids{s.light, s.crate}));
    s.click(row(s.crate));
    s.click(row(s.crate));
    s.frames(40);
    CHECK(s.state().openGroup == s.crate);
}

VX_TEST("editor.nested_groups") {
    ToolSession s;
    mustApply(s.world, DestroyEntity{s.crate});
    const Uuid outerDefinition = addDefinition(s.world, {}, "Outer", {{s.crate, {Name{"Crate"}, at({11, -6, -15}), GroupRef{s.crateDefinition}}}});
    const Uuid outer = addGroup(s.world, outerDefinition, {1, 2, 3}); // the crate is in the same place as before
    s.updateAndDraw();
    const WorldState start = capture(s.world);
    s.clickAt(kCrateTop);
    CHECK(s.isOnlySelected(outer)); // the outermost group first ...
    s.dragArrow(kCrateMiddle, -4.1f);
    CHECK(s.positionOf(outer) == glm::vec3(-3, 2, 3));
    s.press(ImGuiKey_Z, {ImGuiMod_Ctrl});
    s.doubleClickAt(kCrateTop);
    CHECK(s.state().openGroup == outer);
    s.clickAt(kCrateTop);
    const Uuid inner = combine(outer, s.crate);
    CHECK(s.isOnlySelected(inner)); // ... then what is inside
    s.dragArrow(kCrateMiddle, 2.0f); // its place in the definition
    CHECK(componentOf<Transform>(s.world.assets().groups.get(outerDefinition)->children[0])->position == glm::vec3(13, -6, -15));
    s.press(ImGuiKey_Z, {ImGuiMod_Ctrl});
    s.doubleClickAt(kCrateTop);
    CHECK(s.state().openGroup == inner);
    s.press(ImGuiKey_Escape);
    CHECK(s.state().openGroup == outer && s.isOnlySelected(inner)); // one level at a time
    s.press(ImGuiKey_Escape);
    CHECK(s.state().openGroup.isNull() && s.isOnlySelected(outer));

    s.press(ImGuiKey_G, {ImGuiMod_Ctrl, ImGuiMod_Shift}); // the group inside moves up and stays where it is
    CHECK(s.world.find(outer) == entt::null && s.isOnlySelected(s.crate) && s.positionOf(s.crate) == glm::vec3(12, -4, -12));

    // Undo takes away the group that is open.
    s.press(ImGuiKey_G, {ImGuiMod_Ctrl});
    s.doubleClickAt(kCrateTop);
    CHECK(!s.state().openGroup.isNull());
    s.press(ImGuiKey_Z, {ImGuiMod_Ctrl});
    CHECK(s.state().openGroup.isNull());
    s.undoAll();
    CHECK(capture(s.world) == start);
}

VX_TEST("editor.gizmo_moves_by_whole_voxels") {
    ToolSession s;
    s.clickAt(kCrateTop);
    s.dragArrow(kCrateMiddle, -7.2f); // the arrows are in the middle of the voxels, not at the position
    CHECK_MSG(s.positionOf(s.crate) == glm::vec3(5, -4, -12), "{}", s.positionOf(s.crate).x);
    CHECK(s.history.stepCount() == 1 && s.isOnlySelected(s.crate)); // the drag did not count as a click
    s.press(ImGuiKey_Z, {ImGuiMod_Ctrl});
    CHECK(capture(s.world) == s.start);

    s.clickAt({-15, 5, 15}); // a light goes anywhere
    s.dragArrow({-15, 5, 15}, 3.3f);
    CHECK(std::abs(s.positionOf(s.light).x - -11.7f) < 0.3f && s.positionOf(s.light).x != std::round(s.positionOf(s.light).x));
    s.press(ImGuiKey_Z, {ImGuiMod_Ctrl});

    // Several kinds at once, as one step; the voxels float until they are deselected.
    s.clickAt(onPlate(11, -7));
    s.clickAt(kCrateTop, ImGuiMod_Shift);
    s.clickAt({-15, 5, 15}, ImGuiMod_Shift);
    const editor::Selection selection = s.state().selection;
    const std::optional<CellBox> box = editor::boundsOf(s.world, *editor::levelOf(s.world, {}), selection);
    s.dragArrow(glm::vec3(box->lo + box->hi) * 0.5f, 3.0f);
    CHECK(s.positionOf(s.crate) == glm::vec3(15, -4, -12) && s.positionOf(s.light) == glm::vec3(-12, 5, 15) && s.looseCount() == kPlate - 1);
    s.clickSky();
    CHECK(s.history.stepCount() == 1 && s.looseCount() == kPlate - 1 && cellAt(s.loose(), {11, -5, -7}) == kAir); // it replaced another one
    s.undoAll();
    CHECK(capture(s.world) == s.start);
}

VX_TEST("editor.water_is_selected_and_reached_through") { // design v3 8.1
    ToolSession s;
    const auto add = [&] {
        editor::Plan plan = editor::newWater(s.world);
        CHECK(plan.problem.empty() && plan.result.entities.size() == 1);
        CHECK(s.history.perform(s.world, {"Add water", std::move(plan.commands), 0, true}).empty());
        s.updateAndDraw();
        return plan.result.entities[0];
    };
    const Uuid sea = add(), second = add();
    const auto waterOf = [&](Uuid id) { return s.world.registry().get<Water>(s.world.find(id)); };
    CHECK(waterOf(sea).material == s.world.materialNamed("Water") && waterOf(second).material == waterOf(sea).material); // one material for both
    CHECK(s.world.material(s.world.materialNumber(waterOf(sea).material))->transmission > 0.5f);
    CHECK(s.positionOf(sea) == glm::vec3(0, -4, 0)); // four above the lowest voxels
    s.press(ImGuiKey_Z, {ImGuiMod_Ctrl});
    CHECK(s.world.find(second) == entt::null);

    // A calm pool two voxels above the plate.
    mustApply(s.world, SetComponent{sea, Water{.width = 30, .length = 30, .depth = 6, .material = waterOf(sea).material, .waves = {}}});
    mustApply(s.world, SetComponent{sea, at({0, -2, 0})});
    s.updateAndDraw();
    s.clickAt({3.5f, -2.0f, 4.5f});
    CHECK(s.isOnlySelected(sea));
    s.dragArrow({0, -2, 0}, 4.3f);
    CHECK_MSG(s.positionOf(sea) == glm::vec3(4, -2, 0), "{}", s.positionOf(sea).x);
    s.press(ImGuiKey_G, {ImGuiMod_Ctrl});
    CHECK_MSG(s.state().notice.text.find("water") != std::string::npos && s.world.find(sea) != entt::null, "{}", s.state().notice.text);

    // Voxels are drawn on the ground, as if there were no water.
    s.press(ImGuiKey_2);
    s.clickAt(onPlate(3, 4));
    CHECK(cellAt(s.loose(), {3, -4, 4}) == kDefaultNumber && s.looseCount() == kPlate + 1);
    s.press(ImGuiKey_5);
    s.clickAt(onPlate(6, 4));
    CHECK(s.state().tools.material == s.grey);
    s.press(ImGuiKey_3);
    s.clickAt(onPlate(8, 4));
    CHECK(cellAt(s.loose(), {8, -5, 4}) == kAir && s.looseCount() == kPlate);
    CHECK(!s.output.previewWaves);
}

VX_TEST("editor.emitters_have_an_icon") { // design v3 9
    ToolSession s;
    const Uuid emitter = addEntity(s.world, "Smoke", {at({8, 5, 9}), ParticleEmitter{.source = ParticleSource::Box}});
    s.updateAndDraw();
    s.clickAt({8, 5, 9});
    CHECK(s.isOnlySelected(emitter));
    s.dragArrow({8, 5, 9}, 3.3f); // it goes anywhere, not only to whole voxels
    CHECK_MSG(std::abs(s.positionOf(emitter).x - 11.3f) < 0.3f, "{}", s.positionOf(emitter).x);
    // It can be in a group, or belong to one.
    CHECK(isUseful(componentIndex<ParticleEmitter>(), true, false) && isUseful(componentIndex<ParticleEmitter>(), false, false));
    s.press(ImGuiKey_G, {ImGuiMod_Ctrl});
    CHECK(s.world.find(emitter) == entt::null && s.state().selection.entities.size() == 1);
    s.undoAll();
}

VX_TEST("editor.the_world_ends_somewhere") {
    ToolSession s;
    mustApply(s.world, SetComponent{s.crate, at({kWorldHi.x - 4, -4, -12})});
    s.updateAndDraw();
    s.editor.select(s.crate);
    s.frames(2);
    CHECK(editor::movementWithinWorld(*editor::boundsOf(s.world, s.crate), {100, 0, 0}) == glm::ivec3(2, 0, 0));
    CHECK(editor::movementWithinWorld(*editor::boundsOf(s.world, s.crate), {0, -9999, 9999}) == glm::ivec3(0, kWorldLo.y + 4, kWorldHi.z + 10));
}

VX_TEST("editor.hidden_voxels_are_left_alone") {
    ToolSession s;
    mustApply(s.world, SetComponent{kLooseVoxels, Disabled{}});
    s.updateAndDraw();
    const WorldState before = capture(s.world);
    s.press(ImGuiKey_2); // they would be invisible
    s.clickAt(onPlate(0, 0));
    CHECK(!s.state().notice.text.empty());
    s.press(ImGuiKey_8);
    s.dragBox({0.5f, 0.0f, 0.5f}, {5.5f, 0.0f, 5.5f}, -9);
    s.finishBox();
    CHECK(s.state().selection.empty() && capture(s.world) == before);
}

// ---- actions -----------------------------------------------------------------------------------------

namespace {
struct CellLess {
    bool operator()(glm::ivec3 a, glm::ivec3 b) const { return std::tie(a.z, a.y, a.x) < std::tie(b.z, b.y, b.x); }
};
// What a user sees, whatever it consists of.
struct Picture {
    std::map<glm::ivec3, Uuid, CellLess> cells; // material
    std::vector<std::string> lights;
    bool operator==(const Picture&) const = default;
};
Picture pictureOf(const World& world) {
    Picture picture;
    for (const editor::VisibleVolume& placed : editor::visibleVolumes(world, {})) // later ones are in front
        for (const VoxelRun& run : allRuns(*placed.volume))
            for (int i = 0; i < run.length; ++i) picture.cells[run.cell() + placed.origin + glm::ivec3(i, 0, 0)] = world.materialId(run.material);
    for (const auto [entity, pose, light] : world.registry().view<const WorldTransform, const PointLight>(entt::exclude<Hidden>).each()) {
        const glm::vec3 p(pose.worldFromLocal[3]);
        picture.lights.push_back(std::format("{} {} {} {}", p.x, p.y, p.z, light.intensity));
    }
    std::sort(picture.lights.begin(), picture.lights.end());
    return picture;
}

// Some loose ground, four linked trees, and two linked houses with a lamp and a tree inside.
struct ActionFixture {
    ActionFixture() {
        stone = addMaterial(world, "Stone");
        wood = addMaterial(world, "Wood");
        leaves = addMaterial(world, "Leaves");
        VoxelVolume ground, treeVoxels, walls;
        fillBox(ground, {-12, -2, -12}, {12, 0, 12}, stone);
        fillBox(treeVoxels, {-2, 3, -2}, {3, 6, 3}, leaves);
        fillBox(treeVoxels, {0, 0, 0}, {1, 4, 1}, wood);
        fillBox(walls, {-4, 0, -4}, {4, 5, 4}, wood);
        fillBox(walls, {-3, 1, -3}, {3, 4, 3}, kAir);
        setVoxels(world, {}, allRuns(ground));
        treeDefinition = addDefinition(world, treeVoxels, "Tree");
        lamp = generateUuid();
        innerTree = generateUuid();
        houseDefinition = addDefinition(world, walls, "House",
                                        {{lamp, {Name{"Lamp"}, at({0, 3, 0}), PointLight{}}}, {innerTree, {Name{"Plant"}, at({1, 1, 1}), GroupRef{treeDefinition}}}});
        addEntity(world, "Camera", {at({0, 5, 40}), Camera{}, ActiveCamera{}});
        for (int i = 0; i < 4; ++i) trees.push_back(addEntity(world, "Tree", {at({i * 6 - 10, 0, -6}), GroupRef{treeDefinition}}));
        for (int i = 0; i < 2; ++i) houses.push_back(addEntity(world, "House", {at({i * 11 - 6, 0, 5}), GroupRef{houseDefinition}}));
        updateDerived(world);
    }
    void perform(const char* name, std::vector<Command> commands) {
        const std::string error = history.perform(world, {name, std::move(commands), 0, true});
        CHECK_MSG(error.empty(), "{}: {}", name, error);
        updateDerived(world);
    }
    editor::Selection perform(const char* name, editor::Plan plan) {
        CHECK_MSG(plan.problem.empty(), "{}: {}", name, plan.problem);
        perform(name, std::move(plan.commands));
        for (const Uuid entity : plan.result.entities) CHECK_MSG(world.find(entity) != entt::null, "{}: the result does not exist", name);
        return plan.result;
    }
    editor::Level level(Uuid group = {}) const { return *editor::levelOf(world, group); }
    Uuid definitionOf(Uuid group) const { return world.registry().get<GroupRef>(world.find(group)).definition; }
    static editor::Selection only(Uuid entity) { return {{}, {entity}}; }
    editor::Selection cells(Uuid group, CellBox box) const { return {solidCells(*level(group).voxels, box), {}}; }

    World world;
    UndoStack history;
    MaterialNumber stone = 0, wood = 0, leaves = 0;
    Uuid treeDefinition, houseDefinition, lamp, innerTree;
    std::vector<Uuid> trees, houses;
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
}

// The sun has no position: the rings in the middle of the scene turn it, wherever the entity is.
VX_TEST("editor.sun_is_turned_not_moved") {
    ToolSession session;
    const Transform before{{500, 0, 0}, editor::sunRotation({45.0f, 50.0f})}; // far outside the image
    const Uuid sun = addEntity(session.world, "Sun", {before, SunLight{}});
    session.updateAndDraw();
    session.editor.select(sun);
    session.frames(3);
    const auto now = [&] { return session.world.registry().get<Transform>(session.world.find(sun)); };

    // The ring around the vertical axis is a circle in this view from above.
    for (float radius = 2.0f; radius < 30.0f && now() == before; radius += 0.4f) {
        const auto onRing = [&](float degrees) { return glm::vec3(std::cos(glm::radians(degrees)), 0, std::sin(glm::radians(degrees))) * radius; };
        session.drag({onRing(200), onRing(205), onRing(210), onRing(215), onRing(220), onRing(225), onRing(230)});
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

// ---- design v2.5 9.2

VX_TEST("editor.group_and_ungroup_change_nothing_that_is_seen") {
    ActionFixture f;
    const WorldState start = capture(f.world);
    const Picture picture = pictureOf(f.world);
    // Voxels together with groups and a part of the ground that a tree stands on.
    editor::Selection selection = f.cells({}, {{-12, -1, -12}, {0, 0, 0}});
    selection.entities = {f.trees[2], f.trees[1]};
    const editor::Selection group = f.perform("group", editor::groupSelection(f.world, f.level(), selection));
    CHECK(pictureOf(f.world) == picture && group.entities.size() == 1 && group.cells.empty());
    const Uuid made = group.entities[0];
    const GroupDefinition& contents = *f.world.assets().groups.get(f.definitionOf(made));
    CHECK(contents.children.size() == 2 && countVoxels(contents.voxels) == 12 * 12);
    CHECK(contents.children[0].id == f.trees[1]); // the order stays
    const std::optional<CellBox> box = editor::boundsOf(f.world, made);
    CHECK(box && f.world.registry().get<Transform>(f.world.find(made)).position == glm::vec3(bottomCentre(*box))); // where one takes hold of it

    // Moved over other voxels and back: nothing is lost.
    const glm::vec3 place = f.world.registry().get<Transform>(f.world.find(made)).position;
    f.perform("move", {SetComponent{made, Transform{place + glm::vec3(9, -1, 3), {1, 0, 0, 0}}}});
    CHECK(pictureOf(f.world) != picture);
    f.perform("move back", {SetComponent{made, Transform{place, {1, 0, 0, 0}}}});
    CHECK(pictureOf(f.world) == picture);

    const editor::Selection parts = f.perform("ungroup", editor::ungroup(f.world, f.level(), std::array{made}));
    CHECK(pictureOf(f.world) == picture && parts.cells == selection.cells && parts.entities.size() == 2);
    const WorldState now = capture(f.world);
    CHECK(now.entities == start.entities && now.looseVoxels == start.looseVoxels);
}

// What the group itself has, such as a light or a script, stays as an entry of its own.
VX_TEST("editor.ungrouping_keeps_the_lights_of_the_group") {
    ActionFixture f;
    const Uuid tree = f.trees[1], definition = f.definitionOf(tree);
    f.perform("light", {SetComponent{definition, SpotLight{.intensity = 7.0f}, definition}, SetComponent{definition, Collision{false}, definition}, SetComponent{tree, PointLight{}}});
    const WorldState before = capture(f.world);
    const Transform place = f.world.registry().get<Transform>(f.world.find(tree));
    f.perform("ungroup", editor::ungroup(f.world, f.level(), std::array{tree}));
    const Entity rest = f.world.find(tree);
    CHECK((rest != entt::null && f.world.registry().all_of<PointLight, SpotLight>(rest) && !f.world.registry().any_of<GroupRef, Collision>(rest)));
    CHECK(f.world.registry().get<SpotLight>(rest).intensity == 7.0f && f.world.registry().get<Transform>(rest) == place);
    f.history.undo(f.world);
    CHECK(capture(f.world) == before);
}

// Where groups overlap, the order decides what is seen. A new group goes where the picture stays the same if there
// is such a place at all; there is none if something is between the selected parts.
VX_TEST("editor.grouping_finds_the_place_in_the_order") {
    std::mt19937 rng(7);
    int possible = 0, impossible = 0;
    for (int round = 0; round < 60; ++round) {
        World world;
        std::vector<Uuid> groups;
        std::vector<MaterialNumber> materials;
        for (int i = 0; i < 6; ++i) materials.push_back(addMaterial(world, "m"));
        setVoxels(world, {}, allRuns(solidBox({8, 2, 8}, materials[5])));
        for (std::size_t i = 0; i < 5; ++i)
            groups.push_back(addGroup(world, addDefinition(world, solidBox({3, 2, 3}, materials[i])), {int(rng() % 6), int(rng() % 2), int(rng() % 6)}));
        updateDerived(world);
        const Picture before = pictureOf(world);
        editor::Selection selection;
        for (const Uuid group : groups)
            if (rng() % 2) selection.entities.push_back(group);
        if (rng() % 2) selection.cells.add(CellBox{{0, 0, 0}, {1 + int(rng() % 8), 2, 1 + int(rng() % 8)}});
        if (selection.empty()) continue;
        const editor::Plan plan = editor::groupSelection(world, *editor::levelOf(world, {}), selection);
        for (const Command& command : plan.commands) mustApply(world, command);
        updateDerived(world);
        const bool isSame = pictureOf(world) == before;
        bool canBeSame = false;
        for (uint32_t index = 0; index < world.sceneEntities().size() && !canBeSame && !isSame; ++index) {
            mustApply(world, MoveEntity{plan.result.entities[0], index});
            updateDerived(world);
            canBeSame = pictureOf(world) == before;
        }
        CHECK_MSG(isSame || !canBeSame, "round {}", round);
        ++(isSame ? possible : impossible);
    }
    CHECK_MSG(possible > 25 && impossible > 3, "{} {}", possible, impossible);
}

VX_TEST("editor.linked_and_independent_copies") {
    ActionFixture f;
    const auto seenCells = [&](Uuid group) { return countVoxels(*f.level(group).voxels); };
    CHECK(editor::linkedCopies(f.world, f.treeDefinition) == 6); // four, and one in each house
    const uint64_t before = seenCells(f.trees[0]);
    CellSet leaf;
    leaf.add({2, 5, 2});
    f.perform("edit one", {editor::setCells(f.world, f.definitionOf(f.trees[0]), leaf, kAir)});
    for (const Uuid tree : f.trees) CHECK(seenCells(tree) == before - 1);
    CHECK(seenCells(combine(f.houses[1], f.innerTree)) == before - 1);

    const Picture picture = pictureOf(f.world);
    CHECK(editor::isShared(f.world, f.trees[0]));
    CHECK(editor::isAnyShared(f.world, std::array{f.trees[0], f.houses[0]}) && !editor::isAnyShared(f.world, {}));
    f.perform("independent", editor::makeIndependent(f.world, std::array{f.trees[0]}));
    CHECK(!editor::isShared(f.world, f.trees[0]) && pictureOf(f.world) == picture && editor::linkedCopies(f.world, f.treeDefinition) == 5);
    leaf.add({-2, 5, -2});
    f.perform("edit it", {editor::setCells(f.world, f.definitionOf(f.trees[0]), leaf, kAir)});
    CHECK(seenCells(f.trees[0]) == before - 2 && seenCells(f.trees[1]) == before - 1);

    // With the groups inside: an independent house has a plant of its own.
    const editor::Selection copy = f.perform("copy", editor::duplicateEntities(f.world, f.level(), f.only(f.houses[0]), false));
    const Uuid plant = combine(copy.entities[0], f.innerTree);
    CHECK(f.definitionOf(copy.entities[0]) != f.houseDefinition && f.definitionOf(plant) != f.treeDefinition && !editor::isShared(f.world, copy.entities[0]));
    const editor::Selection linked = f.perform("linked", editor::duplicateEntities(f.world, f.level(), f.only(f.houses[0]), true));
    CHECK(f.definitionOf(linked.entities[0]) == f.houseDefinition);

    // A change in an open group is a change to the definition: seen in every copy, also of lights.
    const editor::Level inside = f.level(f.houses[0]);
    f.perform("delete the lamp", editor::deleteSelection(f.world, inside, f.only(editor::memberId(inside, f.lamp))));
    CHECK(f.world.assets().groups.get(f.houseDefinition)->children.size() == 1 && f.world.find(combine(f.houses[1], f.lamp)) == entt::null);
    CHECK(f.world.find(combine(copy.entities[0], f.lamp)) != entt::null);
}

VX_TEST("editor.overlaps_look_the_same_after_saving") {
    ActionFixture f;
    for (std::size_t i = 0; i < 4; ++i) f.perform("together", {SetComponent{f.trees[i], at({int(i) - 2, -1, int(i) - 6})}});
    const editor::Selection painted = f.perform("independent", editor::makeIndependent(f.world, std::array{f.trees[2]}));
    f.perform("paint", editor::makeMaterialUnique(f.world, f.definitionOf(f.trees[2]), f.leaves));
    f.perform("to the back", editor::moveInTree(f.world, std::array{f.trees[2]}, {}, 0));
    const Picture picture = pictureOf(f.world);
    TempDir folder;
    io::Storage storage;
    io::SavedFiles saved;
    io::saveProject(folder.path() / "p", f.world, "p", saved, storage);
    const io::LoadedProject loaded = io::loadProject(folder.path() / "p");
    updateDerived(*loaded.world);
    CHECK(loaded.warnings.empty() && pictureOf(*loaded.world) == picture);
}

VX_TEST("editor.adding_to_a_group_keeps_what_is_seen") {
    ActionFixture f;
    // Loose voxels where the house has some, too: those of the house were seen, so they are kept (design v2.5 3.4).
    setVoxels(f.world, {}, {runAt({-10, 0, 5}, f.stone, 8)});
    updateDerived(f.world);
    const Picture picture = pictureOf(f.world);
    f.perform("add", editor::addToGroup(f.world, f.level(), f.cells({}, {{-10, 0, 5}, {-2, 1, 6}}), f.houses[0]));
    const editor::Level house = f.level(f.houses[0]);
    CHECK(cellAt(*house.voxels, glm::ivec3(-10, 0, 5) - house.origin) == f.wood); // its wall
    Picture now = pictureOf(f.world); // the other house shows the same
    CHECK(now.cells.at({-10, 0, 5}) == picture.cells.at({-10, 0, 5}) && now.cells.at({-9, 0, 5}) == picture.cells.at({-9, 0, 5}));
    CHECK(countVoxels(f.world.looseVoxels()) == 24 * 24 * 2);

    // Groups and lights as well; they stay where they are.
    const Uuid light = addEntity(f.world, "Light", {at({1.5f, 7, 2}), PointLight{}});
    updateDerived(f.world);
    f.perform("add more", editor::addToGroup(f.world, f.level(), {{}, {f.trees[3], light}}, f.houses[0]));
    CHECK(f.world.find(f.trees[3]) == entt::null);
    CHECK(editor::boundsOf(f.world, combine(f.houses[0], f.trees[3])) == CellBox({{6, 0, -8}, {11, 6, -3}}));

    // And back out.
    const editor::Level inside = f.level(f.houses[0]);
    const editor::Selection out = f.perform("take out", editor::takeOut(f.world, inside, {{}, {combine(f.houses[0], f.trees[3]), combine(f.houses[0], light)}}));
    CHECK(out.entities.size() == 2 && editor::boundsOf(f.world, f.trees[3]) == CellBox({{6, 0, -8}, {11, 6, -3}}));
    while (f.history.canUndo()) f.history.undo(f.world);
    updateDerived(f.world);
    now = pictureOf(f.world);
    now.lights = picture.lights; // that one was not added by a step
    CHECK(now == picture);
}

// Only an edited file can have groups outside of the world. In 0.5.0, ungrouping one at x = 70,000 put its voxels at 4,464.
VX_TEST("editor.groups_outside_of_the_world") {
    ActionFixture f;
    const auto put = [&](int x) {
        mustApply(f.world, SetComponent{f.trees[0], Transform{{float(x), 0, 0}, {1, 0, 0, 0}}});
        updateDerived(f.world);
    };
    const auto refused = [](const editor::Plan& plan, std::string_view why) { return plan.commands.empty() && plan.problem.find(why) != std::string::npos; };
    CellSet cell;
    cell.add({0, 0, 0});
    for (const int x : {70'000, -70'000, 1'000'000, 40'000}) {
        put(x);
        CHECK(!editor::levelOf(f.world, f.trees[0]) && !editor::whyClosed(f.world, f.trees[0]).empty());
        CHECK(refused(editor::ungroup(f.world, f.level(), std::array{f.trees[0]}), "outside of the world"));
        CHECK(refused(editor::addToGroup(f.world, f.level(), f.only(f.trees[1]), f.trees[0]), "outside of the world"));
        CHECK(refused(editor::moveInTree(f.world, std::array{f.trees[1]}, f.trees[0], 0), "outside of the world"));
    }
    put(4095); // it sticks out
    CHECK(editor::levelOf(f.world, f.trees[0]) && refused(editor::ungroup(f.world, f.level(), std::array{f.trees[0]}), "edge of the world"));
    const editor::Level inside = f.level(f.trees[0]);
    CHECK(refused(editor::takeOut(f.world, inside, {solidCells(*inside.voxels, *solidBounds(*inside.voxels)), {}}), "edge of the world"));
    put(4000);
    const uint64_t before = countVoxels(f.world.looseVoxels()), tree = countVoxels(*f.world.volume(f.treeDefinition));
    f.perform("ungroup", editor::ungroup(f.world, f.level(), std::array{f.trees[0]}));
    CHECK(countVoxels(f.world.looseVoxels()) == before + tree);
}

VX_TEST("editor.a_group_cannot_contain_itself") {
    ActionFixture f;
    const Uuid house = f.houses[0], other = f.houses[1];
    CHECK(!editor::addToGroup(f.world, f.level(), f.only(other), house).problem.empty());
    CHECK(!editor::placeBlueprint(f.world, f.level(house), f.houseDefinition, {0, 0, 0}).problem.empty());
    CHECK(!editor::moveInTree(f.world, std::array{other}, house, 0).problem.empty());
    CHECK(!editor::placeBlueprint(f.world, f.level(combine(house, f.innerTree)), f.houseDefinition, {0, 0, 0}).problem.empty()); // not deeper, either
    CHECK(editor::placeBlueprint(f.world, f.level(house), f.treeDefinition, {0, 0, 0}).problem.empty());

    // What belongs to the scene stays there.
    const Uuid camera = f.world.sceneEntities()[0];
    const editor::Plan plan = editor::groupSelection(f.world, f.level(), {{}, {camera, f.trees[0]}});
    CHECK(plan.commands.empty() && plan.problem.find("camera") != std::string::npos);
}

VX_TEST("editor.move_in_tree") { // dragging entries in the Scene panel
    ActionFixture f;
    const auto order = [&] { return f.world.sceneEntities(); };
    const std::vector<Uuid> start = order(); // camera, 4 trees, 2 houses
    const Picture picture = pictureOf(f.world);
    f.perform("to the front", editor::moveInTree(f.world, std::array{start[1], start[2]}, {}, 7));
    CHECK((order() == std::vector{start[0], start[3], start[4], start[5], start[6], start[1], start[2]}));
    f.perform("in between", editor::moveInTree(f.world, std::array{start[2]}, {}, 2)); // before the entry that is there now
    CHECK((order() == std::vector{start[0], start[3], start[2], start[4], start[5], start[6], start[1]}));
    CHECK(editor::moveInTree(f.world, std::array{start[2]}, {}, 3).commands.empty()); // it is there already

    // Into a group, where it stays in the same place of the world, and out of it again.
    f.perform("into", editor::moveInTree(f.world, std::array{f.trees[0]}, f.houses[0], kAtTheEnd));
    CHECK(f.world.find(f.trees[0]) == entt::null && f.world.assets().groups.get(f.houseDefinition)->children.back().id == f.trees[0]);
    CHECK(editor::boundsOf(f.world, combine(f.houses[0], f.trees[0])) == CellBox({{-12, 0, -8}, {-7, 6, -3}}));
    f.perform("out", editor::moveInTree(f.world, std::array{combine(f.houses[0], f.trees[0])}, {}, 0));
    CHECK(order()[0] == f.trees[0] && pictureOf(f.world) == picture);
    CHECK(!editor::moveInTree(f.world, std::array{f.houses[0]}, combine(f.houses[0], f.innerTree), 0).problem.empty());
    CHECK(!editor::moveInTree(f.world, std::array{start[0]}, f.houses[0], 0).problem.empty()); // the active camera
    while (f.history.canUndo()) f.history.undo(f.world);
    CHECK(order() == start);
}

VX_TEST("editor.blueprints") { // design v2.5 5.2
    ActionFixture f;
    std::vector<editor::Blueprint> list = editor::blueprints(f.world);
    CHECK(list.size() == 2 && list[0].name == "House" && list[0].uses == 2 && list[1].name == "Tree" && list[1].uses == 5);
    CHECK(editor::boundsOfContents(f.world, f.houseDefinition) == CellBox({{-4, 0, -4}, {4, 7, 4}})); // with the plant

    const editor::Selection placed = f.perform("place", editor::placeBlueprint(f.world, f.level(), f.treeDefinition, {50, 3, 0}));
    CHECK(editor::boundsOf(f.world, placed.entities[0]) == CellBox({{48, 3, -2}, {53, 9, 3}}));

    // Deleted, but every copy stays as a group of its own.
    const Picture picture = pictureOf(f.world);
    f.perform("save", {SaveBlueprint{f.treeDefinition, true}});
    f.perform("delete", editor::deleteBlueprint(f.world, f.treeDefinition, false));
    CHECK(pictureOf(f.world) == picture && groupsUsing(f.world, f.treeDefinition).size() == 1);
    list = editor::blueprints(f.world);
    CHECK(list.size() == 1 && list[0].name == "House"); // that one still has two copies; the plant in it is one group
    f.history.undo(f.world);
    f.history.undo(f.world);
    updateDerived(f.world);

    // Deleted with all copies, also those in other groups; a saved one stays without any.
    f.perform("save", {SaveBlueprint{f.houseDefinition, true}});
    f.perform("delete", editor::deleteBlueprint(f.world, f.treeDefinition, true));
    CHECK(groupsUsing(f.world, f.treeDefinition).empty() && f.world.assets().groups.get(f.houseDefinition)->children.size() == 1);
    for (const Uuid house : f.houses) f.perform("delete house", editor::deleteSelection(f.world, f.level(), f.only(house)));
    list = editor::blueprints(f.world);
    CHECK(list.size() == 1 && list[0].name == "House" && list[0].uses == 0 && list[0].isSaved);
}

VX_TEST("editor.names_of_groups") {
    ActionFixture f;
    f.perform("rename", editor::renameEntity(f.world, f.trees[0], "Oak")); // one of several copies: only its own name
    CHECK(f.world.assets().groups.info(f.treeDefinition)->name == "Tree");
    f.perform("independent", editor::makeIndependent(f.world, std::array{f.trees[0]}));
    f.perform("rename", editor::renameEntity(f.world, f.trees[0], "Birch"));
    CHECK(f.world.assets().groups.info(f.definitionOf(f.trees[0]))->name == "Birch");
    const editor::Selection copy = f.perform("copy", editor::duplicateEntities(f.world, f.level(), f.only(f.trees[0]), true));
    CHECK(nameOf(f.world.registry(), f.world.find(copy.entities[0])) == "Birch 2");
}

VX_TEST("editor.make_unique") { // design v2.5 6.2
    ActionFixture f;
    const Uuid tree = f.definitionOf(f.trees[0]);
    // For a group: all of its voxels follow, others do not.
    const editor::Plan forGroup = editor::makeMaterialUnique(f.world, tree, f.wood);
    f.perform("for the group", forGroup);
    CHECK(voxelsWith(f.world, forGroup.material) == 4 && f.world.volume(f.houseDefinition)->usage.contains(f.wood));
    CHECK(!f.world.volume(tree)->usage.contains(f.wood));
    // For some voxels.
    CellSet cells;
    cells.add({0, 0, 0});
    const editor::Plan forVoxel = editor::makeMaterialUnique(f.world, tree, forGroup.material, &cells);
    f.perform("for a voxel", forVoxel);
    CHECK(cellAt(*f.world.volume(tree), {0, 0, 0}) == forVoxel.material && voxelsWith(f.world, forVoxel.material) == 1);
    CHECK(*f.world.material(forVoxel.material) == *f.world.material(f.wood));
    CHECK(!editor::makeMaterialUnique(f.world, tree, forGroup.material, &cells).problem.empty()); // not any more

    f.perform("delete", editor::deleteMaterial(f.world, f.leaves)); // everywhere at once
    CHECK(!f.world.material(f.leaves) && f.world.volume(tree)->usage.at(kDefaultNumber) == 5 * 5 * 3 - 1);
}

VX_TEST("editor.rays_agree_with_what_is_seen") { // several groups in one place: the same order as in the image
    World world;
    const Uuid definition = addDefinition(world, solidBox({4, 4, 4}));
    std::vector<Uuid> groups;
    for (int i = 0; i < 4; ++i) groups.push_back(addGroup(world, definition));
    setVoxels(world, {}, allRuns(solidBox({4, 5, 4})));
    updateDerived(world);
    const Ray ray{{1.5f, 1.5f, 50.0f}, {0, 0, -1}};
    CHECK(editor::raycast(editor::visibleVolumes(world, {}), ray)->entity == groups[3]); // the last one is in front
    CHECK(editor::raycast(editor::visibleVolumes(world, groups[1]), ray)->entity == groups[1]);
    CHECK(editor::seenAt(editor::visibleVolumes(world, groups[2]), {1, 1, 1})->entity == groups[2]);
    CHECK(editor::seenAt(editor::visibleVolumes(world, {}), {1, 4, 1})->entity == kLooseVoxels);
    CHECK(!editor::seenAt(editor::visibleVolumes(world, {}), {1, 5, 1}));
}

VX_TEST("editor.many_mixed_steps_can_be_undone_and_redone") { // design v2.5 9.2
    ActionFixture f;
    f.perform("smaller ground", {editor::setCells(f.world, {}, solidCells(f.world.looseVoxels(), {{-12, -2, -12}, {-4, 0, 12}}), kAir)});
    std::vector<WorldState> states{capture(f.world)};
    std::vector<Picture> pictures{pictureOf(f.world)};
    std::mt19937 rng(50);
    std::map<int, int> done;
    for (int step = 0; step < 84; ++step) {
        const int action = step % 14;
        editor::Plan plan;
        for (int attempt = 0; attempt < 30 && plan.commands.empty(); ++attempt) { // until the choices fit the action
            // On a random level, with a random selection.
            std::vector<Uuid> groups{{}};
            for (const SceneTree::Node& node : f.world.tree().nodes)
                if (f.world.registry().all_of<GroupRef>(node.entity)) groups.push_back(idOf(f.world.registry(), node.entity));
            const editor::Level level = f.level(rng() % 3 ? Uuid{} : groups[rng() % groups.size()]);
            editor::Selection selection;
            std::vector<Uuid> groupsHere;
            for (const Uuid member : editor::membersOf(f.world, level)) {
                if (editor::isGroup(f.world, member)) groupsHere.push_back(member);
                if (rng() % 4 == 0 && !f.world.registry().all_of<ActiveCamera>(f.world.find(member))) selection.entities.push_back(member);
            }
            const std::optional<CellBox> box = solidBounds(*level.voxels);
            if (box && rng() % 2) selection.cells = solidCells(*level.voxels, {box->lo, box->lo + glm::max(glm::ivec3(1), box->size() / 2)});
            const Uuid group = groupsHere.empty() ? Uuid{} : groupsHere[rng() % groupsHere.size()];
            const MaterialNumber material = std::array{f.stone, f.wood, f.leaves}[rng() % 3];

            switch (action) {
            case 0:
            case 1: plan = editor::groupSelection(f.world, level, selection); break;
            case 2: plan = editor::ungroup(f.world, level, std::array{group}); break;
            case 3: plan = editor::addToGroup(f.world, level, selection, group); break;
            case 4: plan = editor::takeOut(f.world, level, selection); break;
            case 5: plan = editor::duplicateEntities(f.world, level, selection, rng() % 2 == 0); break;
            case 6: if (rng() % 2) plan = editor::deleteSelection(f.world, level, selection); break;
            case 7: if (!group.isNull()) plan = editor::makeIndependent(f.world, std::array{group}); break;
            case 8: // draw
            case 9: {
                std::vector<VoxelRun> runs;
                for (int i = 0; i < 5; ++i) runs.push_back(runAt({int(rng() % 30) - 15, int(rng() % 9), int(rng() % 30) - 15}, material, 4));
                plan.commands = {voxelEdit(f.world, level.owner, runs)};
                break;
            }
            case 10: if (!group.isNull()) { // move
                const EntityKey key = keyOf(f.world.registry(), f.world.find(group));
                plan.commands = {SetComponent{key.id, at({int(rng() % 20) - 10, 0, int(rng() % 20) - 10}), key.owner}};
                break;
            }
            [[fallthrough]];
            case 11: plan = editor::makeMaterialUnique(f.world, level.owner, material, selection.cells.empty() ? nullptr : &selection.cells); break;
            case 12: if (!selection.entities.empty()) {
                const Uuid target = rng() % 2 ? group : level.group; // not in the call: compilers differ in the order of arguments
                plan = editor::moveInTree(f.world, selection.entities, target, uint32_t(rng() % 5));
            }
            break;
            default: if (!group.isNull()) plan = editor::placeBlueprint(f.world, level, f.definitionOf(group), {int(rng() % 20), 0, 0}); break;
            }
        }
        if (plan.commands.empty()) plan.commands = {CreateEntity{generateUuid(), {Name{"filler"}, Transform{}}}};
        else ++done[action];
        f.perform("step", std::move(plan.commands));
        states.push_back(capture(f.world));
        pictures.push_back(pictureOf(f.world));
    }
    CHECK_MSG(done.size() == 14, "only {} kinds of actions were possible", done.size());
    for (std::size_t i = states.size() - 1; i-- > 0;) {
        f.history.undo(f.world);
        updateDerived(f.world);
        CHECK_MSG(capture(f.world) == states[i] && pictureOf(f.world) == pictures[i], "undo to step {}", i);
    }
    CHECK(f.history.canUndo() && f.history.undoName() == "smaller ground");
    for (std::size_t i = 1; i < states.size(); ++i) {
        f.history.redo(f.world);
        updateDerived(f.world);
        CHECK_MSG(capture(f.world) == states[i] && pictureOf(f.world) == pictures[i], "redo to step {}", i);
    }
}

VX_TEST("editor.names") {
    CHECK(editor::displayName("run_speed") == "Run speed" && editor::displayName("jumpHeight") == "Jump height" && editor::displayName("fovY") == "Fov Y");
    EditorSession s;
    const Uuid entity = s.world.sceneEntities().back();
    s.click({kDisplay.x * 0.5f, kDisplay.y * 0.2f}); // the image has the focus, not the Scene panel
    s.editor.select(entity);
    s.press(ImGuiKey_F2);
    s.type("Hut");
    s.press(ImGuiKey_Enter);
    CHECK_MSG(s.world.registry().get<Name>(s.world.find(entity)).value == "Hut", "it is called \"{}\"; last step: {}", s.world.registry().get<Name>(s.world.find(entity)).value, s.history.canUndo() ? s.history.undoName() : "none");
}
