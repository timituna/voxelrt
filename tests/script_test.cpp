// Scripts: what they can do, when they run, and that bad ones do no harm (design v3 4 and 12.2).
#include "play_stage.h"

#include "core/reflect.h"
#include "script/fields.h"
#include "script/reference.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>

using namespace vx;
using namespace vxtest;
using script::Event;
using script::ScriptValue;

// ---- one small script per function (design v3 12.2) ------------------------------------------------------

namespace {

struct ApiTest {
    std::string_view entry; // "object.turn"
    std::string_view text;  // the body of update(self, dt) in frame 1, of a script on the group "Lamp"
};
// The scene: "Tower", a group at (10, 0, 0), contains the group "Lamp" at (0, 20, 0) with this script and the entity
// "Bulb" in the tower. There are two cameras, "Camera" at (0, 5, 30) and "Second", and the blueprint "Crate". At
// (100, 0, 0) the character "Walker" stands on loose voxels. In the first frame the user has just pressed W, Space and
// Shift and moved the mouse up and to the right; then Shift is released. "Sea" is calm water up to 5 around (200, 5, 0).
// "Fountain" at (0, 0, 300) makes particles.
constexpr ApiTest kApiTests[] = {
    {"object.name", R"(assert(self.object.name == "Lamp"))"},
    {"object.exists", R"(assert(self.object.exists and scene.find("Bulb").exists))"},
    {"object.position", R"(assert(self.object.position == vec3(10, 20, 0)); self.object.position = vec3(1, 2, 3)
                           assert(self.object.position == vec3(1, 2, 3) and self.object.local_position == vec3(-9, 2, 3)))"},
    {"object.local_position", R"(self.object.local_position = vec3(0, 5, 0); assert(self.object.position == vec3(10, 5, 0)))"},
    {"object.rotation", R"(self.object.rotation = vec3(10, 170, 20); near(self.object.rotation, vec3(10, 170, 20)))"},
    {"object.forward", R"(near(self.object.forward, vec3(0, 0, -1)); self.object:turn(90); near(self.object.forward, vec3(-1, 0, 0)))"},
    {"object.visible", R"(assert(self.object.visible); self.object.visible = false; assert(not self.object.visible); self.object.visible = true; assert(self.object.visible))"},
    {"object.parent", R"(assert(self.object.parent.name == "Tower" and self.object.parent.parent == nil))"},
    {"object.children", R"(local all = scene.find("Tower").children; assert(#all == 2 and all[1] == self.object and all[2].name == "Bulb"))"},
    {"object.find", R"(assert(scene.find("Tower"):find("Bulb") and not self.object:find("Bulb")))"},
    {"object.move", R"(self.object:move(vec3(0, 1, 0)); assert(self.object.position.y == 21))"},
    {"object.turn", R"(for i = 1, 8 do self.object:turn(100) end; near(self.object.rotation, vec3(0, 80, 0)); near(self.object.position, vec3(10, 20, 0))
                       self.object:turn(-80); self.object:turn(30, vec3(2, 0, 0)); near(self.object.rotation, vec3(30, 0, 0)))"},
    {"object.rotate_around", R"(self.object:rotate_around(vec3(0, 0, 0), 90); near(self.object.position, vec3(0, 20, -10)); near(self.object.rotation, vec3(0, 90, 0)))"},
    {"object.look_at", R"(self.object:look_at(vec3(20, 30, 0)); near(self.object.forward, vec3(1, 1, 0):normalized()))"},
    {"object.show", R"(self.object.visible = false; self.object:show(); assert(self.object.visible))"},
    {"object.hide", R"(self.object:hide(); assert(not self.object.visible))"},
    {"object.remove", R"(local bulb = scene.find("Bulb"); bulb:remove(); assert(bulb.exists); later(function() assert(not bulb.exists and not scene.find("Bulb")) end))"},
    {"object.send", R"(self.object:send("hello", { 1, "two", { x = vec3(1, 2, 3) } }); later(function()
                         assert(self.message == "hello" and self.value[1] == 1 and self.value[2] == "two" and self.value[3].x.z == 3) end))"},
    {"scene.find", R"(assert(scene.find("Lamp") == self.object and scene.find("nothing") == nil))"},
    {"scene.create", R"(local crate = scene.create("Crate", vec3(5, 6, 7), 90); assert(crate.name == "Crate" and crate.position == vec3(5, 6, 7))
                        near(crate.rotation, vec3(0, 90, 0)); assert(crate ~= scene.create("Crate", vec3(5, 6, 7))); later(function() assert(crate.exists and #crate.children == 1) end))"},
    {"scene.time", R"(assert(scene.time > 0 and scene.time < 0.1))"},
    {"scene.raycast", R"(local lamp = self.object
                         local hit = scene.raycast(vec3(11, 60, 1), vec3(0, -2, 0)); assert(hit.object == lamp and hit.distance == 38 and hit.cell == vec3(1, 1, 1) and hit.normal == vec3(0, 1, 0))
                         hit = scene.raycast(vec3(11, 60, 1), vec3(0, -1, 0), 100, lamp); assert(hit.object.name == "Tower" and hit.distance == 40)
                         assert(scene.raycast(vec3(11, 60, 1), vec3(0, -1, 0), 30) == nil and scene.raycast(vec3(11, 60, 1), vec3(0, 1, 0)) == nil)
                         hit = scene.raycast(vec3(110, 5, 0), vec3(0, -1, 0)); assert(hit.object.name == "Loose voxels" and hit.cell == vec3(110, -1, 0)))"},
    {"input.axis2", R"(assert(input.axis2("move") == vec2(0, 1)); local look = input.axis2("look"); assert(look.x > 0 and look.y > 0 and look.x == look.y))"},
    {"input.held", R"(assert(input.held("jump") and not input.held("use")); later(function() assert(input.held("jump") and not input.held("run")) end))"},
    {"input.pressed", R"(assert(input.pressed("jump") and not input.pressed("use")); later(function() assert(not input.pressed("jump")) end))"},
    {"input.released", R"(assert(not input.released("run")); later(function() assert(input.released("run") and not input.released("jump")) end))"},
    {"character.walk", R"(local w = scene.find("Walker"); w.character:walk(vec3(6, 100, 0)); later(function()
                             assert(w.position.x > 97.99 and w.character.on_ground); later(function() assert(w.position.x > 98.09) end) end))"},
    {"character.jump", R"(local w = scene.find("Walker"); later(function() w.character:jump(); later(function() assert(not w.character.on_ground and w.character.velocity.y > 20) end) end))"},
    {"character.push", R"(local w = scene.find("Walker"); w.character:push(vec3(0, 50, 0)); w.character:push(vec3(30, 0, 0)); later(function() near(w.character.velocity, vec3(30, 49.18, 0), 0.05) end))"},
    {"character.face", R"(local w = scene.find("Walker"); w.character:face(vec3(0, 9, 0)); w.character:face(vec3(5, 3, 0)); later(function()
                             near(w.forward, vec3(1, 0, 0)); w.character:face(vec3(0, 0, 1), 60); later(function() near(w.rotation, vec3(0, -91, 0), 0.01) end) end))"},
    {"character.on_ground", R"(local w = scene.find("Walker"); assert(not w.character.on_ground); later(function() assert(w.character.on_ground) end))"},
    {"character.standing_on", R"(local w = scene.find("Walker"); later(function() assert(w.character.on_ground and w.character.standing_on == nil); w.position = vec3(11, 22, 1)
                                    later(function() assert(w.character.standing_on == self.object) end) end))"},
    {"character.velocity", R"(local w = scene.find("Walker"); assert(w.character.velocity == vec3(0, 0, 0)); w.character:walk(vec3(0, 0, -7)); later(function() near(w.character.velocity, vec3(0, 0, -7), 0.01) end))"},
    {"character.in_water", R"(local w = scene.find("Walker"); later(function() assert(not w.character.in_water); scene.find("Sea").position = vec3(100, 3, 0)
                                 later(function() assert(w.character.in_water); scene.find("Sea").position = vec3(100, -1, 0); later(function() assert(not w.character.in_water) end) end) end))"},
    {"particles.start", R"(local p = scene.find("Fountain").particles; p.emitting = false; p:start(); assert(p.emitting and p.rate == 40 and p.source == "point"))"},
    {"particles.stop", R"(local p = scene.find("Fountain").particles; p:stop(); assert(not p.emitting))"},
    {"particles.emit", R"(local p = scene.find("Fountain").particles; p:emit(100); p:emit(); p.source = "shore"; assert(not pcall(function() p:emit(1) end)); p.source = "box"
                          assert(not pcall(function() p:emit(-1) end) and not pcall(function() p:emit(1e6) end)))"},
    {"voxels.get", R"(assert(voxels.get(vec3(100, -1, 0)) == "Default" and voxels.get(vec3(100.7, -0.2, 19.9)) == "Default" and voxels.get(vec3(100, 0, 0)) == nil and voxels.get(vec3(1e9, 0, 0)) == nil)
                      assert(voxels.get(vec3(0, 19, 0), scene.find("Tower")) == "Default" and voxels.get(vec3(0, 20, 0), scene.find("Tower")) == nil))"},
    {"voxels.place", R"(voxels.place(vec3(0, 50, 0), "Default"); assert(voxels.get(vec3(0, 50, 0)) == "Default"); assert(scene.raycast(vec3(0.5, 60, 0.5), vec3(0, -1, 0)).cell == vec3(0, 50, 0))
                        voxels.place(vec3(3, 5, 3), "Default", self.object); assert(voxels.get(vec3(3, 5, 3), self.object) == "Default")
                        assert(scene.raycast(vec3(13.5, 60, 3.5), vec3(0, -1, 0)).object == self.object))"},
    {"voxels.remove", R"(voxels.remove(vec3(100, -1, 0)); voxels.remove(vec3(0, 90, 0)); assert(voxels.get(vec3(100, -1, 0)) == nil and voxels.get(vec3(101, -1, 0)) == "Default")
                         voxels.remove(vec3(0, 0, 0), self.object); later(function() assert(voxels.get(vec3(0, 0, 0), self.object) == nil and voxels.get(vec3(1, 0, 0), self.object)) end))"},
    {"voxels.fill", R"(voxels.fill(vec3(40, 80, -40), vec3(-41, 20, 41), "Default"); assert(voxels.get(vec3(40, 80, 41)) and voxels.get(vec3(-41, 20, -40)) and not voxels.get(vec3(41, 80, 0)) and not voxels.get(vec3(0, 19, 0)))
                       later(function() assert(voxels.get(vec3(0, 50, 0)) == "Default" and scene.raycast(vec3(0, 100, 0), vec3(0, -1, 0)).distance == 19) end))"},
    {"voxels.clear", R"(voxels.clear(vec3(90, -1, -20), vec3(95, 5, 19)); assert(not voxels.get(vec3(95, -1, 19)) and voxels.get(vec3(96, -1, 19)))
                        voxels.clear(vec3(0, 0, 0), vec3(1, 1, 1), self.object); later(function() assert(not voxels.get(vec3(1, 1, 1), self.object)) end))"},
    {"water.height", R"(assert(water.height(vec3(200, 100, 0)) == 5 and water.height(vec3(190, -100, -10)) == 5 and water.height(vec3(189, 0, 0)) == nil))"},
    {"camera.active", R"(assert(camera.active.name == "Camera"); camera.active = scene.find("Second"); assert(camera.active.name == "Second"))"},
    {"camera.direction", R"(near(camera.direction, vec3(0, 0, -1)); camera.active:turn(-90); near(camera.direction, vec3(1, 0, 0)))"},
    {"camera.ground_direction", R"(near(camera.ground_direction(vec2(1, 2)), vec3(1, 0, -2)); camera.active.rotation = vec3(-90, 90, 0); near(camera.ground_direction(vec2(0, 1)), vec3(-1, 0, 0))
                                   camera.active.rotation = vec3(60, 90, 0); near(camera.ground_direction(vec2(0, 1)), vec3(-1, 0, 0)))"},
    {"timer.start", R"(timer.start("soon", 0); timer.start("later", 100); later(function() assert(self.timer == "soon") end))"},
    {"timer.stop", R"(timer.start("soon", 0); timer.stop("soon"); timer.stop("unknown"); later(function() assert(self.timer == nil) end))"},
    {"random.number", R"(for i = 1, 100 do local a, b = random.number(), random.number(5, 7); assert(a >= 0 and a < 1 and b >= 5 and b < 7) end)"},
    {"random.whole", R"(local seen = {}; for i = 1, 200 do seen[random.whole(1, 6)] = true end; assert(#seen == 6 and seen[0] == nil and seen[7] == nil))"},
    {"console.print", R"(console.print("hello"))"},
    {"console.warn", R"(console.warn("careful"))"},
};
constexpr const char* kAround = R"(
function near(a, b, tolerance) assert((a - b):length() < (tolerance or 0.001), tostring(a) .. " is not " .. tostring(b)) end
local waiting
function later(f) waiting = f end
function on_message(self, name, value) self.message, self.value = name, value end
function on_timer(self, name) self.timer = name end
function update(self, dt)
    if waiting then
        local now = waiting
        waiting = nil
        now()
        if not waiting then print("done") end
    end
    if self.ran then return end
    self.ran = true
    BODY
    if not waiting then print("done") end
end
)";

void buildApiScene(PlayStage& stage) {
    const Uuid lamp = addDefinition(stage.world, solidBox({2, 2, 2}), "Lamp"), tower = addDefinition(stage.world, solidBox({4, 20, 4}), "Tower");
    mustApply(stage.world, CreateEntity{generateUuid(), {Name{"Lamp"}, Transform{{0, 20, 0}, {1, 0, 0, 0}}, GroupRef{lamp}}, tower});
    addEntity(stage.world, "Bulb", {Transform{{0, 22, 0}, {1, 0, 0, 0}}, PointLight{}}, tower);
    mustApply(stage.world, SetComponent{lamp, SpotLight{}, lamp});
    mustApply(stage.world, CreateEntity{generateUuid(), {Name{"Tower"}, Transform{{10, 0, 0}, {1, 0, 0, 0}}, GroupRef{tower}}});
    addEntity(stage.world, "Camera", {Transform{{0, 5, 30}, {1, 0, 0, 0}}, Camera{}, ActiveCamera{}});
    addEntity(stage.world, "Second", {Transform{}, Camera{}});
    const Uuid walker = addDefinition(stage.world, solidBox({4, 10, 4}), "Walker");
    mustApply(stage.world, SetComponent{walker, Character{.width = 4.0f, .height = 10.0f}, walker});
    addEntity(stage.world, "Walker", {Transform{{98, 0, -2}, {1, 0, 0, 0}}, GroupRef{walker}});
    std::vector<VoxelRun> floor;
    for (int z = -20; z < 20; ++z) floor.push_back(runAt({80, -1, z}, kDefaultNumber, 40));
    setVoxels(stage.world, {}, floor);
    addEntity(stage.world, "Fountain", {Transform{{0, 0, 300}, {1, 0, 0, 0}}, ParticleEmitter{}});
    addEntity(stage.world, "Sea", {Transform{{200, 5, 0}, {1, 0, 0, 0}}, Water{.width = 20, .length = 20, .depth = 5, .material = {}, .waves = {}}});
    const Uuid crate = addDefinition(stage.world, solidBox({3, 3, 3}), "Crate");
    addEntity(stage.world, "Label", {Transform{}, PointLight{}}, crate);
    mustApply(stage.world, SaveBlueprint{crate, true});
}

Uuid contentsOf(const World& world, std::string_view name) {
    Uuid found;
    world.assets().groups.forEach([&](auto, const AssetInfo& info, const GroupDefinition&) { if (info.name == name) found = info.id; });
    return found;
}

} // namespace

VX_TEST("script.every_function_works") {
    std::set<std::string> tested;
    for (const ApiTest& test : kApiTests) {
        CHECK_MSG(tested.insert(std::string(test.entry)).second, "{} twice", test.entry);
        PlayStage stage;
        buildApiScene(stage);
        std::string text = kAround;
        text.replace(text.find("BODY"), 4, test.text);
        const Uuid lamp = contentsOf(stage.world, "Lamp");
        mustApply(stage.world, SetComponent{lamp, Scripts{{{stage.addScript("test.lua", text), {}}}}, lamp});
        stage.start();
        for (const Key key : {Key::W, Key::Space, Key::LeftShift}) stage.input.press(key);
        stage.input.mouse = {5, -5};
        stage.step();
        stage.input.release(Key::LeftShift);
        stage.step(4);
        for (const ConsoleLine& line : stage.host->console()) CHECK_MSG(line.kind != ConsoleLine::Kind::Error, "{}: line {}: {}", test.entry, line.line, line.text);
        CHECK_MSG(stage.printed().ends_with("done"), "{} did not finish", test.entry);
    }
    for (const script::ApiEntry& entry : script::api()) CHECK_MSG(tested.contains(std::format("{}.{}", entry.area, entry.name)), "there is no test for {}.{}", entry.area, entry.name);
}

VX_TEST("script.every_field_of_a_component_can_be_read_and_written") {
    for (const script::ComponentInfo& component : script::components()) {
        PlayStage stage;
        AnyComponent value = defaultComponent(component.type);
        const Uuid entity = addEntity(stage.world, "subject", {Transform{}, value});
        const Uuid other = addEntity(stage.world, "other", {Transform{}});
        stage.start();
        World& played = stage.play->world();
        const Entity subject = stage.play->find(entity);
        for (const script::FieldInfo& field : component.fields) {
            const std::string where = std::format("{}.{}", component.name, field.name);
            CHECK_MSG(script::readField(played, subject, component, field.name) == field.value, "{}", where);
            CHECK_MSG(!script::fieldDescription(component.name, field.name).empty() || field.name == "color", "{} has no description", where);
            ScriptValue changed;
            if (const bool* yes = field.value.as<bool>()) changed = !*yes;
            else if (const double* number = field.value.as<double>()) changed = *number > 0.5 ? std::floor(*number / 2) + 1 : 1.0;
            else if (field.value.as<glm::vec3>()) changed = glm::vec3(0.25f, 0.5f, 0.75f);
            else if (field.type == script::ApiType::Object) changed = other;
            else continue; // a choice
            script::writeField(played, subject, component, field.name, changed);
            CHECK_MSG(script::readField(played, subject, component, field.name) == changed, "{}", where);
            const auto refuses = [&](const ScriptValue& wrong) {
                try {
                    script::writeField(played, subject, component, field.name, wrong);
                } catch (const script::ScriptError& error) {
                    return std::string(error.what()).starts_with(field.name);
                }
                return false;
            };
            CHECK_MSG(refuses(std::string("wrong")) && (field.type != script::ApiType::Number || refuses(-1e30)), "{}", where);
            CHECK_MSG(script::readField(played, subject, component, field.name) == changed, "{}", where);
        }
    }
    // Every component is there, or it is known why not.
    const std::set<std::string_view> not_for_scripts{"Name", "Transform", "Disabled", "GroupRef", "ActiveCamera", "Scripts"};
    for (std::size_t type = 0; type < kComponentTypeCount; ++type) {
        const bool known = std::any_of(script::components().begin(), script::components().end(), [&](const script::ComponentInfo& c) { return c.type == type; });
        CHECK_MSG(known != not_for_scripts.contains(componentName(type)), "{}", componentName(type));
    }
}

VX_TEST("script.parts_and_graphics") {
    PlayStage stage;
    buildApiScene(stage);
    stage.run("test", R"(
        function start(self)
            local lamp = scene.find("Lamp")
            lamp.spotlight.intensity = 5
            lamp.spotlight.inner_angle = 15
            assert(lamp.spotlight.intensity == 5 and lamp.spotlight.inner_angle == 15 and lamp.spotlight.outer_angle == 30)
            assert(lamp.pointlight == nil and scene.find("Bulb").pointlight.range == 10)
            assert(not pcall(function() lamp.spotlight.intensity = -1 end))
            assert(not pcall(function() lamp.spotlight.sizes = 1 end))
            graphics.reflections = true
            graphics.max_lights = 4
            graphics.samples_per_pixel = 8
            assert(graphics.samples_per_pixel == 8 and not pcall(function() graphics.samples_per_pixel = 3 end))
            assert(graphics.reflections and graphics.max_lights == 4 and graphics.resolution == "1080p")
            graphics.resolution = "1440p"
            local ok, why = pcall(function() graphics.max_lights = 1000 end)
            assert(not ok and why:find("between 1 and 64"), why)
            assert(not pcall(function() graphics.resolution = "8k" end))
            print("done")
        end)");
    stage.start();
    stage.step();
    stage.checkNoErrors();
    CHECK(stage.printed() == "done");
    CHECK(stage.host->graphics() == (RenderSettings{.resolution = RenderResolution::R1440p, .samplesPerPixel = 8, .maxLights = 4, .reflections = true}));
}

VX_TEST("script.vectors") {
    PlayStage stage;
    stage.run("test", R"(
        function start(self)
            local a, b = vec3(1, 2, 3), vec3(4, 5, 6)
            assert(a + b == vec3(5, 7, 9) and b - a == vec3(3, 3, 3) and a * 2 == vec3(2, 4, 6) and 2 * a == a * 2 and a * b == vec3(4, 10, 18))
            assert(b / 2 == vec3(2, 2.5, 3) and -a == vec3(-1, -2, -3) and a ~= b and tostring(a) == 'vec3(1, 2, 3)' and vec3() == vec3(0, 0, 0))
            assert(a:dot(b) == 32 and a:cross(b) == vec3(-3, 6, -3) and vec3(3, 4, 0):length() == 5 and vec3(0, 7, 0):normalized() == vec3(0, 1, 0))
            assert(vec3():normalized() == vec3() and a:distance(b) == b:distance(a) and a:lerp(b, 0.5) == vec3(2.5, 3.5, 4.5))
            assert(vec2(3, 4):length() == 5 and vec2(1, 2) + vec2(1, 1) == vec2(2, 3) and vec2(1, 2).y == 2)
            for _, wrong in ipairs({ function() return a + 1 end, function() return a + vec2(1, 2) end, function() a.x = 5 end, function() return a.w end,
                                     function() return vec3(1, 2) end, function() return vec3("a", 1, 2) end, function() return vec2(1, 2):cross(a) end }) do
                assert(not pcall(wrong))
            end
            print(a, vec2(0.5, -1))
        end)");
    stage.start();
    stage.step();
    stage.checkNoErrors();
    CHECK_MSG(stage.printed() == "vec3(1, 2, 3)  vec2(0.5, -1)", "{}", stage.printed());
}

VX_TEST("script.input_and_characters_say_what_is_wrong") {
    PlayStage stage;
    stage.run("test", R"(
        local function why(f, part)
            local ok, message = pcall(f)
            assert(not ok and message:find(part, 1, true), tostring(message))
        end
        function start(self)
            why(function() input.pressed("fire") end, 'there is no action "fire". The Input panel has: move, look, jump, run, use')
            why(function() input.pressed("move") end, 'Use input.axis2')
            why(function() input.axis2("jump") end, 'is a button')
            why(function() self.object.character:walk(vec3(1, 0, 0)) end, "nil value") -- it is none
            why(function() scene.raycast(vec3(), vec3()) end, "must not be zero")
            print("ok")
        end)");
    stage.start();
    stage.step();
    stage.checkNoErrors();
    CHECK(stage.printed() == "ok");
}

// ---- when they run -----------------------------------------------------------------------------------------

VX_TEST("script.events_come_in_order") { // design v3 3.3
    PlayStage stage;
    const char* const text = R"(
        properties = { tag = "?" }
        function start(self) print(self.tag .. "s") end
        function update(self, dt)
            print(self.tag .. "u")
            if self.tag == "a" and not self.sent then
                self.sent = true
                scene.find("b"):send("x", 1)
                timer.start("t", 0.02)
            end
        end
        function on_message(self, name, value) print(self.tag .. name .. value) end
        function on_timer(self, name) print(self.tag .. name) end
        function stop(self) print(self.tag .. "e") end)";
    const Uuid script = stage.addScript("order.lua", text);
    const Uuid second = addEntity(stage.world, "b", {Transform{}}), first = addEntity(stage.world, "a", {Transform{}});
    mustApply(stage.world, MoveEntity{first, 0}); // the order of the Scene panel counts
    stage.attach(first, script, {{"tag", std::string("a")}});
    stage.attach(second, script, {{"tag", std::string("b")}});
    stage.start();
    CHECK(stage.printed().empty());
    stage.step();
    CHECK_MSG(stage.printed() == "as bs au bu", "{}", stage.printed());
    stage.step();
    CHECK_MSG(stage.printed() == "as bs au bu bx1 au bu", "{}", stage.printed());
    stage.step();
    CHECK_MSG(stage.printed() == "as bs au bu bx1 au bu at au bu", "{}", stage.printed());
    stage.host->stop();
    CHECK_MSG(stage.printed().ends_with("au bu ae be"), "{}", stage.printed());
    CHECK(std::abs(stage.host->time() - 0.05) < 1e-6);
}

VX_TEST("script.objects_come_and_go") {
    PlayStage stage;
    const Uuid crate = addDefinition(stage.world, solidBox({3, 3, 3}), "Crate");
    mustApply(stage.world, SaveBlueprint{crate, true});
    mustApply(stage.world, SetComponent{crate, Scripts{{{stage.addScript("crate.lua", R"(
        function start(self) print("start") end
        function update(self) self.age = (self.age or 0) + 1; if self.age == 2 then self.object:remove(); print("remove") end end
        function stop(self) print("stop"); scene.find("maker"):send("gone") end)"), {}}}}, crate});
    addEntity(stage.world, "Light", {Transform{{0, 5, 0}, {1, 0, 0, 0}}, PointLight{}}, crate);
    stage.run("maker", R"(
        function start(self) self.crate = scene.create("Crate", vec3(1, 2, 3)) end
        function update(self)
            if self.crate and not self.crate.exists then print("missing"); self.crate = nil; self.wrong = pcall(function() return self.old.name end) end
            self.old = self.crate or self.old
            if not self.crate and not self.told then self.told = true; print(self.wrong and "?" or "error"); local n = self.old.position end
        end
        function on_message(self, name) print(name) end)");
    stage.start();
    CHECK(stage.play->objectCount() == 1);
    stage.step();
    CHECK(stage.printed().empty() && stage.play->objectCount() == 3);
    CHECK(placedVolumes(stage.play->world()).back().origin == glm::ivec3(1, 2, 3));
    stage.step();
    CHECK_MSG(stage.printed() == "start", "{}", stage.printed());
    stage.step();
    CHECK_MSG(stage.printed() == "start remove stop" && stage.play->objectCount() == 1, "{}", stage.printed());
    CHECK(placedVolumes(stage.play->world()).size() == 1); // only the loose voxels
    stage.step();
    CHECK_MSG(stage.printed() == "start remove stop gone missing error", "{}", stage.printed());
    const std::vector<std::string> errors = stage.lines(ConsoleLine::Kind::Error);
    CHECK(errors.size() == 1 && errors[0].find("does not exist any more") != std::string::npos);
}

VX_TEST("script.linked_copies_run_their_own") { // design v3 4.2
    PlayStage stage;
    const Uuid house = addDefinition(stage.world, solidBox({8, 8, 8}), "House"), door = addDefinition(stage.world, solidBox({1, 4, 3}), "Door");
    mustApply(stage.world, CreateEntity{generateUuid(), {Name{"Door"}, Transform{{4, 0, 0}, {1, 0, 0, 0}}, GroupRef{door}}, house});
    const Uuid bell = addEntity(stage.world, "Bell", {Transform{{0, 9, 0}, {1, 0, 0, 0}}, PointLight{}}, house);
    const Uuid outside = addEntity(stage.world, "Outside", {Transform{{0, 0, 99}, {1, 0, 0, 0}}});
    mustApply(stage.world, SetComponent{door, Scripts{{{stage.addScript("door.lua", R"(
        properties = { bell = property.object(), outside = property.object(), nobody = property.object(), step = 1 }
        function start(self) self.count = 0 end
        function update(self)
            self.count = self.count + self.step
            self.bell:move(vec3(0, 1, 0))
            assert(self.outside.position.z == 99 and self.nobody == nil)
        end)"), {{"bell", bell}, {"outside", outside}, {"step", 2.0}}}}}, door});
    const Uuid a = addGroup(stage.world, house), b = addGroup(stage.world, house, {50, 0, 0});
    stage.start();
    stage.step(3);
    stage.checkNoErrors();
    CHECK(stage.host->scriptCount() == 2);
    for (const Uuid copy : {a, b}) CHECK(glm::vec3(stage.play->pose(stage.play->find(combine(copy, bell)))[3]) == glm::vec3(copy == a ? 0 : 50, 12, 0));
}

VX_TEST("script.properties_and_the_inspector") { // design v3 3.4 and 4.2
    PlayStage stage;
    const std::string text = R"(
        local unused = "speed"
        properties = {
            speed = 30, -- first
            open = true, label = "a", place = vec2(1, 2), way = vec3(1, 2, 3),
            height = property.number(5, { min = 0, max = 10 }),
            target = property.object(), tint = property.color(vec3(1, 0.5, 0)),
        }
        function update(self) self.speed = self.speed + 1 end)";
    const Uuid script = stage.addScript("a.lua", text);
    const ScriptInfo info = script::inspectScript(stage.languages, "a.lua", [&](const std::string&) { return std::optional(text); });
    CHECK_MSG(info.error.empty(), "{}", info.error);
    std::string names;
    for (const PropertyInfo& property : info.properties) names += property.name + " ";
    CHECK_MSG(names == "speed open label place way height target tint ", "{}", names);
    CHECK(info.properties[5].min == 0.0 && info.properties[5].max == 10.0 && !info.properties[0].min && info.properties[7].isColor);
    CHECK(info.properties[6].value == PropertyValue(Uuid{}) && info.properties[3].value == PropertyValue(glm::vec2(1, 2)));
    const auto inspect = [&](const std::string& other) { return script::inspectScript(stage.languages, "b.lua", [&](const std::string& path) { return path == "b.lua" ? std::optional(other) : std::nullopt; }).error; };
    CHECK(inspect("properties = { f = print }").find("\"f\" must be a number") != std::string::npos);
    CHECK(inspect("\n\nlocal x = nil + 1").starts_with("b.lua:3: attempt to perform arithmetic"));
    CHECK(inspect("scene.find('x')").find("only be used inside of functions") != std::string::npos);
    CHECK(inspect("x = = 2").starts_with("b.lua:1:"));

    // A value that the script no longer has, and one that has become something else.
    const Uuid entity = addEntity(stage.world, "x", {Transform{}});
    stage.attach(entity, script, {{"speed", 5.0}, {"open", std::string("no")}, {"gone", 1.0}});
    stage.start();
    stage.step(2);
    stage.checkNoErrors();
    const auto now = [&] { return stage.play->registry().get<Scripts>(stage.play->find(entity)); };
    stage.host->showProperties(entity);
    CHECK((now().list[0].properties[0] == ScriptProperty{"speed", 7.0}));

    // The inspector changes one value; the others stay what the script has made of them.
    Scripts edited = now();
    edited.list[0].properties.push_back({"label", std::string("new")});
    stage.step();
    edited.list[0].properties[0].value = 100.0;
    mustApply(stage.play->world(), SetComponent{entity, edited});
    stage.host->takeProperties(entity);
    stage.step();
    stage.host->showProperties(entity);
    const auto value = [&](const std::string& name) {
        const Scripts scripts = now();
        for (const ScriptProperty& property : scripts.list[0].properties)
            if (property.name == name) return property.value;
        return PropertyValue(false);
    };
    CHECK(value("speed") == PropertyValue(101.0) && value("label") == PropertyValue(std::string("new")));
}

// ---- bad scripts (design v3 4.6) ---------------------------------------------------------------------------

namespace {
constexpr const char* kCounter = "function update(self) self.n = (self.n or 0) + 1; if self.n == 3 then print('alive') end end";
}

VX_TEST("script.errors_stop_only_the_script_that_made_them") {
    struct Bad {
        const char* text;
        const char* message;
        int line;
    };
    const Bad all[] = {
        {"function update(self)\n  local x = nil\n  x.y = 1\nend", "attempt to index a nil value (local 'x')", 3},
        {"function update(self)\n\n  self.object:turn('left')\nend", "object:turn: \"degrees\" must be a number, not a text", 3},
        {"function update(self) self.object:turn() end", "the value \"degrees\" is missing", 1},
        {"function update(self) self.object:turn(1, vec3(0, 0, 0)) end", "the axis must not be zero", 1},
        {"function update(self) self.object:turn(0/0) end", "finite", 1},
        {"function start(self) timer.start(('x'):rep(2000), 1) end", "at most 1000 characters", 1},
        {"function update(self) self.object.turn(5) end", "has to be called with ':'", 1},
        {"function update(self) self.object:show(5) end", "takes no values", 1},
        {"function update(self) self.object:fly() end", "objects have no \"fly\"", 1},
        {"function update(self) self.object.height = 5 end", "object.height cannot be changed", 1},
        {"function update(self) self.object.name = 'x' end", "object.name can only be read", 1},
        {"function update(self) self.object.position = 5 end", "object.position must be a vec3, not a number", 1},
        {"function update(self) scene.find('Loose'):move(vec3(1, 0, 0)) end", "attempt to index a nil value", 1},
        {"function update(self) scene.create('nothing', vec3(0, 0, 0)) end", "there is no blueprint named \"nothing\"", 1},
        {"function update(self) scene.size = 5 end", "scene.size cannot be changed", 1},
        {"function update(self) local t = {}; t[1] = t; self.object:send('x', t) end", "8 levels deep", 1},
        {"function update(self) self.object:send('x', print) end", "cannot be given to the engine", 1},
        {"function update(self) self.object:send('x', { 1, a = 2 }) end", "must be a list, or have only names", 1},
        {"function update(self) error('my own') end", "my own", 1},
        {"function update(self) error({}) end", "table:", 1},
        {"function update(self) error() end", "nil", 1},
        {"local function f() f(); return 1 end\nfunction update(self) f() end", "stack overflow", 1},
        {"function update(self) ('x'):rep(100, ('y'):rep(100)):find('(x)(y') end", "unfinished capture", 1},
        {"function update(self) coroutine.wrap(function()\n error('inside') end)() end", "inside", 2},
        {"function start(self) require('missing') end", "there is no file missing.lua", 1},
        {"function start(self) require('../../etc/passwd') end", "require needs the name of a file", 1},
        {"function start(self) setmetatable({}, { __gc = print }) end", "__gc is not available", 1},
        {"update = 5", "update must be a function", 0},
        {"properties = { object = 5 }", "cannot be named \"object\"", 0},
        {"properties = { speed = property.number(5) }\nproperties.speed.kind = nil", "the kind of the property \"speed\" was changed", 0},
        {"properties = { speed = property.number(5) }\nproperties.speed.kind = {}", "the kind of the property \"speed\" was changed", 0},
        {"properties = { speed = property.number(5) }\nproperties.speed.kind = 'text'", "the kind of the property \"speed\" was changed", 0},
        {"this is not lua", "syntax error", 1},
        {"\x1bLua\x54", "attempt to load a binary chunk", 0}, // precompiled code
    };
    for (const Bad& bad : all) {
        PlayStage stage;
        stage.limits.seconds = 30.0; // so that a busy computer makes no difference
        stage.run("bad", bad.text);
        stage.run("good", kCounter);
        stage.start();
        stage.step(4);
        std::vector<ConsoleLine> errors;
        for (const ConsoleLine& line : stage.host->console())
            if (line.kind == ConsoleLine::Kind::Error) errors.push_back(line);
        CHECK_MSG(errors.size() == 1 && errors[0].count == 1, "{}: {} errors", bad.text, errors.size());
        CHECK_MSG(errors[0].text.find(bad.message) != std::string::npos, "{}\n gave: {}", bad.text, errors[0].text);
        CHECK_MSG(errors[0].file == "bad.lua" && errors[0].line == bad.line, "{}\n gave: {}:{}", bad.text, errors[0].file, errors[0].line);
        CHECK_MSG(stage.printed() == "alive", "{}", bad.text);
        stage.host->stop();
    }
}

VX_TEST("script.endless_loops_and_huge_memory_are_stopped") {
    const char* const all[] = {
        "while true do end",
        "repeat until false",
        "local function f() return f() end; f()",
        "while true do pcall(function() while true do end end) end",
        "while true do xpcall(function() while true do end end, function() while true do end end) end",
        "while true do coroutine.resume(coroutine.create(function() while true do end end)) end",
        "while true do pcall(coroutine.wrap(function() while true do end end)) end",
        "local t = setmetatable({}, { __index = function(t, k) return t[k + 1] end }); while true do pcall(function() return t[1] end) end",
        "local x <close> = setmetatable({}, { __close = function() while true do end end }); while true do end",
        "local s = 'x'; while true do s = s .. s end",
        "local t = {}; while true do t[#t + 1] = {} end",
        "local t = {}; while true do pcall(function() t[#t + 1] = ('x'):rep(1000000) end) end",
        "while true do pcall(string.rep, 'x', 1e18) end",
        "local s = ('x'):rep(30000000); while true do s:find('y') end",
        "(('a'):rep(30)):find(('a?'):rep(30) .. ('a'):rep(30) .. 'b')",
        "(('a'):rep(200000) .. 'b'):find(('.-'):rep(6) .. 'c')",
        "(('a'):rep(20000000)):find(('a'):rep(9000000) .. 'b', 1, true)",
        "table.move({}, 1, 1e15, 2)",
        "table.insert(setmetatable({}, { __len = function() return 1e15 end }), 1, 5)",
        "table.concat(setmetatable({}, { __index = function() return '' end }), '', 1, 1e15)",
        "table.unpack({}, 1, 1e7)",
        "table.sort(setmetatable({}, { __len = function() return 2e9 end, __index = function() return 1 end }))",
        "for w in (('a'):rep(1000000)):gmatch('()') do w = nil; while true do end end",
        "local t = {}; for i = 1, 1e9 do t[i] = i end",
        "local f; f = function(n) return n == 0 and 0 or f(n - 1) + f(n - 1) end; f(100)",
    };
    for (const char* const body : all) {
        PlayStage stage;
        stage.limits = {.seconds = 0.03, .memory = std::size_t(64) << 20};
        stage.run("bad", std::string("function update(self)\n") + body + "\nend");
        stage.run("good", kCounter);
        stage.start();
        const auto before = std::chrono::steady_clock::now();
        stage.step(4);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - before).count();
        const std::vector<std::string> errors = stage.lines(ConsoleLine::Kind::Error);
        CHECK_MSG(errors.size() == 1, "{}: {} errors", body, errors.size());
        CHECK_MSG(seconds < 2.0, "{}: {} s", body, seconds);
        CHECK_MSG(stage.printed() == "alive", "{}", body);
    }
    // The message says what happened.
    const auto messageOf = [](const std::string& text, script::ScriptLimits limits) {
        PlayStage stage;
        stage.limits = limits;
        stage.run("bad", text);
        stage.start();
        stage.step();
        CHECK(stage.host->console().size() == 1);
        return std::format("{}: {}", stage.host->console()[0].line, stage.host->console()[0].text);
    };
    CHECK(messageOf("function update(self)\n\n  while true do end\nend", {.seconds = 0.03}).starts_with("3: it took longer than 30 ms"));
    CHECK(messageOf("function update(self)\n  local t = {}\n  for i = 1, 1e7 do t[i] = {} end\nend", {.seconds = 10.0, .memory = std::size_t(8) << 20}).find("more than 8 MiB") != std::string::npos);
}

// What a script gives to the engine is not in the memory of Lua, and one call is only a few of Lua's instructions.
VX_TEST("script.the_engine_does_not_take_too_much_either") {
    const auto errorOf = [](const std::string& body, script::ScriptLimits limits) {
        PlayStage stage;
        stage.limits = limits;
        vxtest::addMaterial(stage.world, "Stone");
        stage.run("bad", "function start(self)\n" + body + "\nend");
        stage.run("good", kCounter);
        stage.start();
        stage.step(4);
        const std::vector<std::string> errors = stage.lines(ConsoleLine::Kind::Error);
        CHECK_MSG(errors.size() == 1 && stage.printed() == "alive", "{}: {} errors", body, errors.size());
        return errors[0];
    };
    const auto contains = [](const std::string& text, const char* part) { return text.find(part) != std::string::npos; };
    const script::ScriptLimits patient{.seconds = 60.0, .values = std::size_t(1) << 20};
    // Messages: many large ones, one text many times in one, and many small ones.
    CHECK(contains(errorOf("local s = ('x'):rep(300000); for i = 1, 10 do self.object:send('x', s) end", patient), "all messages of one frame together"));
    CHECK(contains(errorOf("local s = ('x'):rep(300000); self.object:send('x', { s, s, s, s, s })", patient), "too much for the engine at once"));
    CHECK(contains(errorOf("local s = ('x'):rep(300000); self.object:send('x', { a = { s, s }, b = { s, s } })", patient), "too much for the engine at once"));
    CHECK(contains(errorOf("local s = ('x'):rep(300000); self.object:send(s, s, s, s)", patient), "too much for the engine at once"));
    CHECK(contains(errorOf("for i = 1, 100000 do self.object:send('x') end", patient), "all messages of one frame together"));
    // Layers of voxels, each of which touches many chunks: 3 GiB would be used before the end of the frame.
    CHECK(contains(errorOf("for y = 0, 1000 do voxels.fill(vec3(0, y * 32, 0), vec3(1023, y * 32, 1023), 'Stone') end", {.seconds = 0.05}), "took longer than"));

    // What was sent in one frame does not count in the next.
    PlayStage stage;
    stage.limits = patient;
    stage.run("fine", R"(
        function start(self) self.n = 0; self.s = ("x"):rep(600000) end
        function update(self) self.object:send("x", self.s) end
        function on_message(self, name, value) self.n = self.n + #value; if self.n == 3000000 then print("all") end end)");
    stage.start();
    stage.step(6);
    stage.checkNoErrors();
    CHECK(stage.printed() == "all");
}

VX_TEST("script.nothing_leads_out_of_the_sandbox") {
    PlayStage stage;
    stage.files["tools/math2.lua"] = "local M = {}; function M.double(x) return x * 2 end; loaded = (loaded or 0) + 1; M.loaded = loaded; return M";
    stage.files["a.lua"] = "require('b')";
    stage.files["b.lua"] = "require('a')";
    stage.run("one", R"(
        function start(self)
            for _, name in ipairs({ "io", "os", "debug", "package", "load", "loadstring", "loadfile", "dofile", "collectgarbage", "warn" }) do assert(_G[name] == nil, name) end
            assert(string.dump == nil or not pcall(string.dump, nil))
            assert(getmetatable("") == false and getmetatable(self.object) == false and getmetatable(vec3()) == false and getmetatable(scene) == false)
            assert(not pcall(setmetatable, scene, {}))
            string.rep, math.pi, table = nil, 3, nil -- only for this file
            shared = 5
            local tools = require("tools.math2")
            assert(tools.double(4) == 8 and tools.loaded == 1 and require("tools/math2") == tools)
            assert(not pcall(require, "a") and not pcall(require, "/a") and not pcall(require, "tools\\math2"))
            print("one")
        end)");
    stage.run("two", R"(
        function start(self)
            assert(string.rep and math.pi > 3 and table and shared == nil and loaded == nil and ("x"):rep(2) == "xx")
            assert(require("tools.math2").loaded == 1)
            local t = {}; t[self.object] = 1; t[scene.find("two")] = 2; assert(t[self.object] == 2)
            print("two")
        end)");
    stage.start();
    stage.step();
    stage.checkNoErrors();
    CHECK_MSG(stage.printed() == "one two", "{}", stage.printed());
}

VX_TEST("script.the_same_twice") { // design v3 12.2: the same input gives the same result
    const auto run = [] {
        PlayStage stage;
        const Uuid crate = addDefinition(stage.world, solidBox({3, 3, 3}), "Crate");
        mustApply(stage.world, SaveBlueprint{crate, true});
        stage.run("test", R"(
            function update(self, dt)
                local order = {}
                for name in pairs({ one = 1, two = 2, three = 3, four = 4, five = 5 }) do order[#order + 1] = name end
                scene.create("Crate", vec3(random.number(), math.random(), math.random(1, 9)))
                print(table.concat(order), random.number(), math.random(), random.whole(1, 1000), tostring(dt))
            end)");
        stage.start();
        stage.step(20);
        stage.checkNoErrors();
        std::string result = stage.printed();
        for (const PlacedVolume& v : placedVolumes(stage.play->world())) result += std::format(" {}@{},{}", toString(v.entity), v.worldFromLocal[3].x, v.worldFromLocal[3].z);
        return result;
    };
    CHECK(run() == run());
}

// ---- another language -----------------------------------------------------------------------------------------

namespace {

// Lines such as "update object:turn speed" or "property speed 30". Values are numbers, "texts", or names of properties.
class TinyProgram final : public script::ScriptProgram {
public:
    TinyProgram(script::ApiContext* context, const std::string& path, const std::string& text) : context_(context) {
        std::istringstream lines(text);
        int number = 0;
        for (std::string line; std::getline(lines, line);) {
            ++number;
            std::istringstream words(line);
            Line parsed{.number = number, .event = {}, .words = {}};
            words >> parsed.event;
            for (std::string word; words >> word;) parsed.words.push_back(word);
            if (parsed.event == "property") properties_.push_back({parsed.words.at(0), std::stod(parsed.words.at(1)), {}, {}});
            else if (!parsed.event.empty() && parsed.words.empty()) throw script::ScriptError("nothing to do", path, number);
            else if (!parsed.event.empty()) lines_.push_back(std::move(parsed));
        }
        path_ = path;
    }
    const std::vector<PropertyInfo>& properties() const override { return properties_; }
    bool handles(Event event) const override {
        return std::any_of(lines_.begin(), lines_.end(), [&](const Line& line) { return line.event == eventInfo(event).name; });
    }
    std::unique_ptr<script::ScriptInstance> create(play::ObjectId self, std::span<const ScriptProperty> properties) override {
        struct Instance final : script::ScriptInstance {
            TinyProgram* program;
            play::ObjectId self;
            std::vector<ScriptProperty> values;
            void call(Event event, std::span<const ScriptValue>) override { program->run(event, self, values); }
            std::optional<PropertyValue> property(const PropertyInfo& info) override {
                for (const ScriptProperty& value : values)
                    if (value.name == info.name) return value.value;
                return std::nullopt;
            }
            void setProperty(const std::string& name, const PropertyValue& value) override {
                for (ScriptProperty& own : values)
                    if (own.name == name) own.value = value;
            }
        };
        auto instance = std::make_unique<Instance>();
        instance->program = this;
        instance->self = self;
        instance->values.assign(properties.begin(), properties.end());
        return instance;
    }

private:
    struct Line {
        int number;
        std::string event;
        std::vector<std::string> words;
    };
    void run(Event event, play::ObjectId self, const std::vector<ScriptProperty>& values) {
        for (const Line& line : lines_) {
            if (line.event != eventInfo(event).name) continue;
            try {
                const std::size_t dot = line.words[0].find_first_of(".:");
                const script::ApiEntry* entry = script::findEntry(line.words[0].substr(0, dot), line.words[0].substr(dot + 1), line.words[0][dot] == ':');
                if (!entry) throw script::ScriptError("there is no " + line.words[0]);
                std::vector<ScriptValue> arguments;
                if (entry->isOfObject()) arguments.push_back(self);
                for (std::size_t i = 1; i < line.words.size(); ++i) {
                    const auto property = std::find_if(values.begin(), values.end(), [&](const ScriptProperty& p) { return p.name == line.words[i]; });
                    if (property != values.end()) arguments.push_back(ScriptValue::of(property->value));
                    else if (line.words[i].starts_with('"')) arguments.push_back(line.words[i].substr(1, line.words[i].size() - 2));
                    else arguments.push_back(std::stod(line.words[i]));
                }
                script::call(*entry, *context_, arguments);
            } catch (const script::ScriptError& error) {
                throw script::ScriptError(error.what(), path_, line.number);
            }
        }
    }
    script::ApiContext* context_;
    std::string path_;
    std::vector<Line> lines_;
    std::vector<PropertyInfo> properties_;
};
struct TinyLanguage final : script::ScriptLanguage {
    explicit TinyLanguage(script::ApiContext* c) : context(c) {}
    std::unique_ptr<script::ScriptProgram> load(const std::string& path, const std::string& text) override { return std::make_unique<TinyProgram>(context, path, text); }
    script::ApiContext* context;
};

} // namespace

VX_TEST("script.a_second_language") { // the API does not depend on Lua, and scripts of both work together
    PlayStage stage;
    stage.languages.push_back({".tiny", [](script::ApiContext* context, script::ScriptSource, const script::ScriptLimits&, uint64_t) -> std::unique_ptr<script::ScriptLanguage> {
                                   return std::make_unique<TinyLanguage>(context);
                               }});
    const Uuid lamp = addEntity(stage.world, "lamp", {Transform{}});
    const Uuid tiny = stage.addScript("lamp.tiny", "property speed 30\nstart console.print \"hello\"\nupdate object:turn speed\non_message object:hide\n");
    CHECK(script::inspectScript(stage.languages, "lamp.tiny", [&](const std::string& path) { return std::optional(stage.files.at(path)); }).properties.size() == 1);
    stage.attach(lamp, tiny, {{"speed", 10.0}});
    stage.run("other", "function start(self) scene.find('lamp'):send('off') end");
    const Uuid broken = addEntity(stage.world, "broken", {Transform{}});
    stage.attach(broken, stage.addScript("broken.tiny", "start object:turn 5\n\nupdate object:turn \"fast\"\n"));
    stage.start();
    stage.step(3);
    CHECK(stage.printed() == "hello");
    const Entity entity = stage.play->find(lamp);
    CHECK(glm::distance(eulerDegrees(stage.play->registry().get<Transform>(entity).rotation), glm::vec3(0, 30, 0)) < 1e-3f);
    CHECK(stage.play->registry().all_of<Disabled>(entity));
    CHECK(stage.host->console().size() == 2 && stage.host->console()[1].file == "broken.tiny" && stage.host->console()[1].line == 3);
}

VX_TEST("script.the_reference_is_complete") {
    const std::string reference = script::referenceMarkdown(), definitions = script::luaDefinitions();
    for (const script::ApiEntry& entry : script::api()) {
        const std::string name = std::format("{}{}{}", entry.area, entry.kind == script::ApiKind::Method ? ":" : ".", entry.name);
        CHECK_MSG(reference.find(name) != std::string::npos && definitions.find(entry.name) != std::string::npos, "{}", name);
        CHECK_MSG(entry.description.ends_with('.'), "{}", name);
        bool optional = false;
        for (const script::ApiParam& param : entry.params) {
            CHECK_MSG(param.optional || !optional, "{}: values that can be left out come last", name);
            CHECK_MSG(!param.description.empty(), "{}", name);
            optional = param.optional;
        }
        const auto areas = script::apiAreas();
        const bool isArea = std::any_of(areas.begin(), areas.end(), [&](const script::ApiArea& area) { return area.name == entry.area; });
        CHECK_MSG(entry.isOfObject() ? entry.area == "object" || script::findComponent(entry.area) : isArea, "{}", name);
    }
    for (const script::FieldInfo& field : script::graphicsFields()) CHECK_MSG(!script::fieldDescription("graphics", field.name).empty(), "{}", field.name);
    // The definitions are Lua themselves.
    PlayStage stage;
    CHECK(script::inspectScript(stage.languages, "d.lua", [&](const std::string&) { return std::optional(definitions); }).error.empty());
}

VX_TEST("script.the_reference_in_the_documentation_is_current") { // VX_UPDATE_DOCS=1 writes it
    const std::filesystem::path path = std::filesystem::path(VX_SOURCE_DIR) / "docs/script-reference.md";
    if (environmentFlag("VX_UPDATE_DOCS")) std::ofstream(path, std::ios::binary) << script::referenceMarkdown();
    std::ifstream file(path, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(file), {}};
    CHECK_MSG(text == script::referenceMarkdown(), "{} is not what the engine offers now", path.string());
}

VX_TEST("script.the_examples_in_the_guide_work") { // each of them on an object that has everything they may need
    std::ifstream file(std::filesystem::path(VX_SOURCE_DIR) / "docs/scripting.md", std::ios::binary);
    const std::string guide{std::istreambuf_iterator<char>(file), {}};
    constexpr std::string_view kBegin = "```lua\n", kEnd = "\n```";
    int count = 0;
    for (std::size_t begin = guide.find(kBegin); begin != std::string::npos; begin = guide.find(kBegin, begin)) {
        begin += kBegin.size();
        const std::string text = guide.substr(begin, guide.find(kEnd, begin) + 1 - begin);
        PlayStage stage;
        VoxelVolume ground;
        fillBox(ground, {-20, -4, -20}, {20, 0, 20}, addMaterial(stage.world, "Dirt", {}));
        setVoxels(stage.world, {}, allRuns(ground));
        addEntity(stage.world, "Water", {at({0, -2, 0}), Water{}});
        const Uuid lamp = addEntity(stage.world, "Lamp", {at({5, 0, 5}), ParticleEmitter{}});
        const Uuid figure = addDefinition(stage.world, solidBox({4, 16, 4}), "Walker");
        mustApply(stage.world, SetComponent{figure, Character{}, figure});
        const Uuid script = stage.addScript("example.lua", text);
        mustApply(stage.world, SetComponent{figure, Scripts{{{script, {{"who", lamp}, {"target", lamp}}}}}, figure});
        addGroup(stage.world, figure, {0, 6, 0});
        stage.start();
        stage.step(30);
        for (const Key key : {Key::W, Key::Space, Key::E}) stage.input.press(key);
        stage.step(60);
        for (const ConsoleLine& line : stage.host->console()) CHECK_MSG(line.kind == ConsoleLine::Kind::Info, "line {}: {}, in\n{}", line.line, line.text, text);
        ++count;
    }
    CHECK(count >= 10);
}

VX_TEST("script.voxels") { // design v3 5.3
    PlayStage stage;
    const Uuid box = addDefinition(stage.world, solidBox({4, 4, 4}), "Box");
    const Uuid a = addGroup(stage.world, box, {0, 0, 0}), b = addGroup(stage.world, box, {20, 0, 0});
    addEntity(stage.world, "Light", {Transform{}, PointLight{}});
    vxtest::addMaterial(stage.world, "Stone");
    updateDerived(stage.world);
    const WorldState before = capture(stage.world);
    stage.run("test", R"(
        function fails(what, f, ...)
            local ok, why = pcall(f, ...)
            assert(not ok and why:find(what, 1, true), tostring(why))
        end
        function start(self)
            local group
            for x = 0, 20, 20 do
                local hit = scene.raycast(vec3(x + 0.5, 50, 0.5), vec3(0, -1, 0))
                group = hit.object
            end
            -- A sphere, one voxel after another: into this copy, not into the other one.
            for x = -9, 9 do for y = -9, 9 do for z = -9, 9 do
                if x * x + y * y + z * z < 81 then voxels.place(vec3(x, y, z), "Stone", group) end
            end end end
            voxels.clear(vec3(0, 0, 0), vec3(0, 0, 0), group)
            voxels.fill(vec3(100, 0, 0), vec3(163, 63, 63), "Stone")
            voxels.fill(vec3(110, 10, 10), vec3(110, 12, 10), "Default")
            assert(voxels.get(vec3(110, 11, 10)) == "Default" and voxels.get(vec3(111, 11, 10)) == "Stone")

            fails("there is no \"Gold\"", voxels.place, vec3(0, 0, 0), "Gold")
            fails("material", voxels.place, vec3(0, 0, 0), 3)
            fails("outside of the world", voxels.place, vec3(1e6, 0, 0), "Stone")
            fails("too large", voxels.fill, vec3(-4000, -1000, -4000), vec3(4000, 1000, 4000), "Stone")
            fails("not a group", voxels.get, vec3(0, 0, 0), scene.find("Light"))
            print("done")
        end)");
    stage.start();
    stage.step(2);
    stage.checkNoErrors();
    CHECK(stage.printed() == "done");
    const World& played = stage.play->world();
    const auto volumeOf = [&](Uuid group) -> const VoxelVolume& { return *played.volume(played.registry().get<GroupRef>(played.find(group)).definition); };
    CHECK(sameCells(volumeOf(a), solidBox({4, 4, 4})));
    CHECK(cellAt(volumeOf(b), {-8, 0, 0}) == played.materialNumber(played.materialNamed("Stone")) && cellAt(volumeOf(b), {0, 0, 0}) == kAir && cellAt(volumeOf(b), {9, 0, 0}) == kAir);
    CHECK(countVoxels(played.looseVoxels()) == 64 * 64 * 64);
    // The project itself is as it was.
    CHECK(capture(stage.world).looseVoxels == before.looseVoxels && capture(stage.world).definitions == before.definitions);
}

// The chunks that are changed in a frame count before they are finished, or one frame could use any amount of memory.
VX_TEST("script.voxels_of_one_frame_are_limited") {
    PlayStage stage;
    vxtest::addMaterial(stage.world, "Stone");
    updateDerived(stage.world);
    play::PlayWorld play(stage.world);
    const Entity loose = play.find(kLooseVoxels);
    const std::size_t before = play.mixedChunks();
    const auto fill = [&](glm::ivec3 lo, glm::ivec3 hi, MaterialNumber material) { play.setVoxels(loose, {lo, hi}, material); };
    fill({0, 0, 0}, {64, 1, 32}, 1); // a part of two chunks
    CHECK(play.mixedChunks() == before + 2 && play.world().mixedChunks() == before);
    fill({0, 5, 0}, {64, 6, 32}, 1); // the same ones
    CHECK(play.mixedChunks() == before + 2);
    fill({0, 0, 0}, {32, 32, 32}, 1); // all of one: this takes no memory
    CHECK(play.mixedChunks() == before + 1);
    fill({0, 0, 0}, {32, 3, 32}, kAir);
    CHECK(play.mixedChunks() == before + 2);
    play.finishEdits();
    CHECK(play.mixedChunks() == before + 2 && play.world().mixedChunks() == before + 2);
    fill({0, 9, 0}, {1, 10, 1}, kAir); // now one that exists already is open: until the end there are two of it
    CHECK(play.mixedChunks() == before + 3);
    play.finishEdits();
    CHECK(play.mixedChunks() == before + 2);
}

// Its length as a float is infinite. The object then had no position, and a character on it never stopped falling.
VX_TEST("script.very_long_directions") {
    PlayStage stage;
    const Uuid ground = addDefinition(stage.world, solidBox({20, 1, 20}));
    const Uuid floor = addEntity(stage.world, "Floor", {Transform{}, GroupRef{ground}});
    const Uuid body = addDefinition(stage.world, solidBox({2, 4, 2}), "Body");
    mustApply(stage.world, SetComponent{body, Character{}, body});
    const Uuid walker = addGroup(stage.world, body, {8, 1, 8});
    stage.run("test", R"(
        local function near(a, b) return a:distance(b) < 0.001 end
        function start(self)
            self.floor = scene.find("Floor")
            self.floor:turn(90, vec3(0, 1e30, 0))
            assert(near(self.floor.forward, vec3(-1, 0, 0)) and near(self.floor.position, vec3(0, 0, 0)))
            self.floor:rotate_around(vec3(0, 0, 0), -90, vec3(0, 3e38, 0))
            assert(near(self.floor.forward, vec3(0, 0, -1)) and near(self.floor.position, vec3(0, 0, 0)))
            local hit = scene.raycast(vec3(1.5, 50, 1.5), vec3(0, -1e30, 0))
            assert(hit and hit.object == self.floor and math.abs(hit.distance - 49) < 0.01)
            assert(not pcall(self.floor.rotate_around, self.floor, vec3(3e38, 0, 0), 180))
            print("done")
        end)");
    stage.start();
    stage.step(10);
    stage.checkNoErrors();
    CHECK(stage.printed() == "done");
    const glm::vec3 at = stage.play->registry().get<Transform>(stage.play->find(walker)).position;
    CHECK_MSG(glm::distance(at, glm::vec3(8, 1, 8)) < 0.01f, "{} {} {}", at.x, at.y, at.z);
    CHECK(stage.play->registry().get<Transform>(stage.play->find(floor)).position == glm::vec3(0.0f));
}
