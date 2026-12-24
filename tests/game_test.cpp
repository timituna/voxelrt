// Play as a whole, without a window: from Play to Stop, and the scripts in the folder of a project (design v3 3, 4.2).
#include "temp_dir.h"
#include "test.h"
#include "world_state.h"

#include "app/game.h"
#include "app/scenes.h"
#include "app/script_library.h"
#include "app/session.h"
#include "script/fields.h"

#include <fstream>

using namespace vx;
using namespace vxtest;

namespace {

void writeText(const std::filesystem::path& file, const std::string& text) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

Uuid attach(World& world, Uuid entity, const std::string& path) {
    const Uuid script = generateUuid();
    mustApply(world, CreateScript{script, path});
    mustApply(world, SetComponent{entity, Scripts{{{script, {}}}}});
    return script;
}

std::string errorsOf(const app::Game& game) {
    std::string all;
    for (const ConsoleLine& line : game.console())
        if (line.kind == ConsoleLine::Kind::Error) all += line.file + ":" + std::to_string(line.line) + ": " + line.text + "\n";
    return all;
}

glm::vec3 positionOf(const World& world, Uuid id) {
    return world.registry().get<Transform>(world.find(id)).position;
}

} // namespace

// Design v3 12.2: play, change everything possible, stop, compare.
VX_TEST("play.stop_leaves_the_project_untouched") {
    World world;
    app::buildScene(world, app::SceneKind::Test);
    const Uuid material = world.materialId(addMaterial(world, "Paint"));
    const Uuid inner = addDefinition(world, solidBox({3, 3, 3}), "inner"), outer = addDefinition(world, solidBox({40, 4, 4}), "outer");
    addGroup(world, inner, {0, 10, 0}, outer);
    mustApply(world, SaveBlueprint{outer, true});
    addGroup(world, outer, {100, 0, 0});
    addGroup(world, outer, {200, 0, 0});
    addEntity(world, "everything", {Transform{}, PointLight{}, SpotLight{}, SunLight{}, Camera{}, Collision{}});
    std::string names;
    for (const Uuid id : world.sceneEntities()) names += "\"" + nameOf(world.registry(), world.find(id)) + "\", ";
    std::string script = "local names = { " + names + "}\n" + R"(
        function each(object, action)
            action(object)
            for _, child in ipairs(object.children) do each(child, action) end
        end
        function update(self, dt)
            for _, name in ipairs(names) do
                local object = scene.find(name)
                if object then each(object, function(o)
                    if o.environment then return end -- it is nowhere
                    o.position = o.position + vec3(1, 2, 3)
                    o:turn(10, vec3(1, 1, 0))
)";
    for (const script::ComponentInfo& component : script::components()) {
        script += "                    if o." + std::string(component.name) + " then\n";
        for (const script::FieldInfo& field : component.fields) {
            const std::string place = "o." + std::string(component.name) + "." + std::string(field.name);
            if (field.type == script::ApiType::YesNo) script += place + " = not " + place + "\n";
            if (field.type == script::ApiType::Number) script += place + " = " + place + " * 0.99 + 0.02\n"; // stays within its limits
            if (field.type == script::ApiType::Vec3) script += place + " = " + place + " * 0.5\n";
        }
        script += "                    end\n";
    }
    script += R"(
                end) end
            end
            scene.create("outer", vec3(0, 50, 0))
            if scene.time > 0.1 then
                for _, name in ipairs(names) do
                    local object = scene.find(name)
                    if object and object ~= camera.active then object:hide() object:remove() end
                end
            end
            graphics.reflections = true
            graphics.max_steps = 100
        end
    )";
    const Uuid runner = addEntity(world, "runner", {Transform{}});
    attach(world, runner, "all.lua");
    updateDerived(world);

    UndoStack history;
    CHECK(history.perform(world, {"Move", {SetComponent{runner, Transform{{1, 2, 3}, {1, 0, 0, 0}}}}, 0, true}).empty());
    updateDerived(world);
    const WorldState before = capture(world);
    const uint64_t state = history.state();
    const RenderSettings settings;
    {
        app::Game game(world, {.scripts = {{"all.lua", script}}, .graphics = settings});
        const std::size_t atFirst = game.play().objectCount();
        for (int i = 0; i < 3; ++i) game.advance(app::Game::kStep);
        CHECK_MSG(errorsOf(game).empty(), "{}", errorsOf(game));
        CHECK(game.play().objectCount() > atFirst);
        CHECK(game.graphics().reflections && game.graphics().maxSteps == 100);
        const MaterialAsset changed{.albedo = {1, 0, 0}, .emission = 5.0f};
        CHECK(game.change({"", {SetMaterial{material, changed}}, 0, true}).empty());
        CHECK(*game.world().assets().materials.get(material) == changed);
        for (int i = 0; i < 10; ++i) game.advance(app::Game::kStep);
        CHECK_MSG(errorsOf(game).empty(), "{}", errorsOf(game));
        CHECK(game.play().findByName("everything") == entt::null);
        CHECK(capture(world) == before); // also in the middle of it
        game.stop();
    }
    updateDerived(world);
    CHECK(capture(world) == before);
    CHECK(history.state() == state && history.undoName() == "Move" && !history.canRedo());
}

VX_TEST("play.the_inspector_changes_values_only") { // design v3 3.4
    World world;
    const Uuid definition = addDefinition(world, solidBox({2, 2, 2}), "crate");
    const Uuid a = addGroup(world, definition, {0, 0, 0}), b = addGroup(world, definition, {10, 0, 0});
    const Uuid lamp = addEntity(world, "lamp", {Transform{}, PointLight{}});
    const Uuid script = generateUuid();
    mustApply(world, CreateScript{script, "count.lua"});
    mustApply(world, SetComponent{definition, Scripts{{{script, {}}}}, definition}); // on both copies
    updateDerived(world);
    app::Game game(world, {.scripts = {{"count.lua", "properties = { step = 1, sum = 0 }\nfunction update(self) self.sum = self.sum + self.step end"}}, .graphics = {}});
    game.advance(app::Game::kStep);
    const auto edit = [&](Command command) { return game.change({"", {std::move(command)}, 0, true}); };

    CHECK(edit(SetComponent{lamp, PointLight{.intensity = 7.0f}}).empty());
    CHECK(game.world().registry().get<PointLight>(game.world().find(lamp)).intensity == 7.0f);
    CHECK(!edit(SetComponent{lamp, SpotLight{}}).empty() && !edit(RemoveComponent{lamp, componentIndex<PointLight>()}).empty());
    CHECK(!edit(DestroyEntity{lamp}).empty() && !edit(SetVoxelSize{1.0f}).empty());
    CHECK(!edit(SetComponent{lamp, PointLight{.intensity = -1.0f}}).empty()); // the same rules as in the editor

    // Both ways: the inspector sees what the script has made of its properties, and the script gets what is typed.
    const auto sumOf = [&](Uuid id) {
        game.showProperties(id);
        const Scripts& scripts = game.world().registry().get<Scripts>(game.world().find(id));
        for (const ScriptProperty& property : scripts.list[0].properties)
            if (property.name == "sum") return std::get<double>(property.value);
        return 0.0;
    };
    CHECK(sumOf(a) == 1.0 && sumOf(b) == 1.0);
    CHECK(edit(SetComponent{a, Scripts{{{script, {{"step", 5.0}, {"sum", 100.0}}}}}}).empty()); // on this copy only
    game.advance(app::Game::kStep);
    CHECK(sumOf(a) == 105.0 && sumOf(b) == 2.0);

    // Hiding and showing.
    CHECK(edit(SetComponent{a, Disabled{}}).empty());
    game.play().updateDerived();
    CHECK(game.world().registry().all_of<Hidden>(game.world().find(a)));
    CHECK(edit(RemoveComponent{a, componentIndex<Disabled>()}).empty());
    game.play().updateDerived();
    CHECK(!game.world().registry().all_of<Hidden>(game.world().find(a)));
}

VX_TEST("play.the_free_camera_is_not_part_of_the_game") {
    World world;
    const Uuid camera = addEntity(world, "camera", {Transform{{0, 5, 0}, {1, 0, 0, 0}}, Camera{}, ActiveCamera{}});
    attach(world, camera, "move.lua");
    updateDerived(world);
    app::Game game(world, {.scripts = {{"move.lua", "function update(self) self.object:move(vec3(1, 0, 0)) console.print(tostring(self.object.position.x)) end"}}, .graphics = {}});
    game.advance(app::Game::kStep);
    game.moveCamera({{10, 5, 0}, {1, 0, 0, 0}}); // while the game runs, the user moves the camera itself
    game.advance(app::Game::kStep);
    CHECK(positionOf(game.world(), camera) == glm::vec3(11, 5, 0));
    const Transform free{{500, 5, 0}, {1, 0, 0, 0}};
    game.moveFreeCamera(free);
    game.advance(app::Game::kStep); // one frame at a time: the view stays, and the game goes on where it was
    CHECK(positionOf(game.world(), camera) == free.position && game.hasFreeCamera());
    CHECK(game.console().back().text == "12.0");
    game.dropFreeCamera();
    CHECK(positionOf(game.world(), camera) == glm::vec3(12, 5, 0));
    game.moveFreeCamera(free);
    CHECK(game.change({"", {SetComponent{camera, Transform{{7, 7, 7}, {1, 0, 0, 0}}}}, 0, true}).empty()); // typed in: that is meant for the game
    game.dropFreeCamera();
    CHECK(positionOf(game.world(), camera) == glm::vec3(7, 7, 7));
}

VX_TEST("play.slow_frames_slow_the_game_down") { // design v3 3.3
    World world;
    updateDerived(world);
    app::Game game(world, {});
    game.advance(5.0f);
    CHECK(std::abs(game.time() - 0.1) < 1e-6);
    game.advance(-1.0f);
    CHECK(std::abs(game.time() - 0.1) < 1e-6);
}

VX_TEST("play.scripts_are_found_in_the_folder") {
    TempDir temp;
    const std::filesystem::path scripts = temp.path() / "scripts";
    app::ScriptLibrary library(temp.path());
    CHECK(library.files().empty() && !library.refresh());
    writeText(scripts / "lamp.lua", "local help = require(\"tools/help\")\nproperties = { speed = help.speed, on = true }\n");
    writeText(scripts / "tools/help.lua", "return { speed = 12 }\n");
    writeText(scripts / "broken.lua", "properties = {\nfunction\n");
    writeText(scripts / "notes.txt", "no script");
    writeText(scripts / ".hidden/x.lua", "");
    CHECK(library.refresh() && !library.refresh());
    CHECK(library.files().size() == 3);
    const ScriptInfo& lamp = library.files().at("lamp.lua");
    CHECK(lamp.error.empty() && lamp.properties.size() == 2);
    CHECK(library.files().at("broken.lua").error.starts_with("broken.lua:"));
    CHECK(library.texts().at("tools/help.lua") == "return { speed = 12 }\n");
    writeText(scripts / "tools/help.lua", "return { speed = 12000 }\n"); // the values of another file can depend on it
    CHECK(library.refresh());
    const auto speed = std::find_if(library.files().at("lamp.lua").properties.begin(), library.files().at("lamp.lua").properties.end(), [](const PropertyInfo& p) { return p.name == "speed"; });
    CHECK(std::get<double>(speed->value) == 12000.0);

    library.create("doors/new door.lua");
    CHECK(library.files().at("doors/new door.lua").error.empty() && !library.files().at("doors/new door.lua").properties.empty());
    const auto refuses = [&](const std::string& path) {
        try {
            library.create(path);
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    };
    CHECK(refuses("lamp.lua") && refuses("../outside.lua") && refuses("/outside.lua") && refuses("") && refuses("a/../../b.lua"));
    CHECK(!std::filesystem::exists(temp.path() / "outside.lua"));
    CHECK(!io::readScript(temp.path(), "../project.vxproj"));

    World world;
    const Uuid lampId = addEntity(world, "lamp", {Transform{}});
    attach(world, lampId, "gone.lua");
    CHECK(app::missingScripts(world, library.files()) == std::vector<std::string>{"gone.lua"});
}

VX_TEST("play.projects_get_what_helps_with_scripts") {
    TempDir temp;
    io::Storage storage;
    const std::unique_ptr<app::Session> session = app::Session::create(temp.path(), "game", 0.05f, storage);
    const std::filesystem::path folder = temp.path() / "game";
    CHECK(std::filesystem::is_directory(folder / "scripts") && std::filesystem::is_regular_file(folder / ".api/api.md") && std::filesystem::is_regular_file(folder / ".api/engine.lua"));
    writeText(folder / ".luarc.json", "{ \"mine\": true }");
    writeText(folder / ".api/api.md", "old");
    session->save(storage);
    CHECK(io::readFile(folder / ".luarc.json").size() == 16); // the user's
    CHECK(io::readFile(folder / ".api/api.md").size() > 1000);
    CHECK(app::Session::open(folder)->scriptApi() == kScriptApiVersion);
}
