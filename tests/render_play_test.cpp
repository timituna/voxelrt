// What only happens during play, on a real Vulkan device: groups that are turned, and things that change all the
// time (design v3 5). See render_test.cpp.
#include "render_stage.h"

#include "app/script_library.h"
#include "app/session.h"

#include "core/raycast.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <format>
#include <random>

using namespace vx;
using namespace vxtest;

namespace {

Transform pose(glm::vec3 position, float degrees = 0.0f, glm::vec3 axis = {0, 1, 0}) {
    return {position, glm::angleAxis(glm::radians(degrees), glm::normalize(axis))};
}

double meanDifference(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    CHECK(a.size() == b.size());
    double sum = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) sum += std::abs(int(a[i]) - int(b[i]));
    return sum / double(a.size());
}

const uint8_t* pixel(const std::vector<uint8_t>& image, uint32_t x, uint32_t y) {
    return &image[(y * kSmall.width + x) * 4];
}

} // namespace

VX_TEST("render.turned_groups_agree_with_rays_on_the_cpu") {
    withGpu([](gpu::Context& context) {
        Stage stage;
        std::mt19937 rng(78);
        const auto number = [&](int range) { return float(int(rng() % uint32_t(2 * range)) - range); };
        std::vector<Uuid> definitions;
        for (int i = 0; i < 6; ++i) definitions.push_back(stage.box({2 + int(rng() % 9), 2 + int(rng() % 9), 2 + int(rng() % 40)}, stage.materials[std::size_t(i % 3)]));
        addGroup(stage.world, definitions[0], {0, 9, 0}, definitions[1]); // some have others in them
        addGroup(stage.world, definitions[1], {9, 0, 0}, definitions[2]);
        std::vector<Uuid> groups;
        for (int i = 0; i < 60; ++i) groups.push_back(stage.place(definitions[rng() % 6], {}));
        setVoxels(stage.world, {}, {runAt({-90, -30, -60}, 1, 180), runAt({-90, 0, -60}, 1, 180)});
        updateDerived(stage.world);
        const std::unique_ptr<World> play = stage.world.playCopy();
        constexpr VkExtent2D kExtent{401, 225};
        Session session(context, kExtent);
        int hits = 0, differences = 0, turned = 0;
        for (int round = 0; round < 2; ++round) { // they move, and so does the tree over them
            for (const Uuid group : groups)
                mustApply(*play, SetComponent{group, pose({number(65), number(40), number(25) - 25.0f}, rng() % 8 ? number(180) : 0.0f, {number(9) + 0.5f, number(9), number(9)})});
            updateDerived(*play);
            const render::SceneView view = render::extract(*play);
            for (const render::InstanceView& instance : view.instances) turned += !instance.isOnGrid;
            std::vector<glm::uvec2> pixels;
            for (uint32_t y = 10; y < kExtent.height; y += 25)
                for (uint32_t x = 10; x < kExtent.width; x += 32) pixels.push_back({x, y});
            for (const render::Pick& pick : session.picks(*play, pixels)) {
                bool agrees = false; // the image is jittered within a pixel: one of these rays has to agree
                for (const glm::vec2 jitter : {glm::vec2(0.5f), {0.05f, 0.05f}, {0.95f, 0.05f}, {0.05f, 0.95f}, {0.95f, 0.95f}}) {
                    const Ray ray = cameraRay(glm::translate(glm::mat4(1.0f), glm::vec3(0, 0, 60)), Camera{}.fovY, float(kExtent.width) / float(kExtent.height),
                                              (glm::vec2(pick.request.pixel) + jitter) / glm::vec2(kExtent.width, kExtent.height));
                    float nearest = 1e9f;
                    Uuid seen;
                    glm::ivec3 cell(0);
                    for (const render::InstanceView& instance : view.instances) {
                        const glm::mat4 local = glm::inverse(instance.worldFromLocal);
                        const auto hit = raycast(*view.volumes[instance.volume].volume, {glm::vec3(local * glm::vec4(ray.origin, 1.0f)), glm::mat3(local) * ray.direction});
                        if (!hit || hit->distance >= nearest) continue;
                        nearest = hit->distance;
                        seen = instance.entity;
                        cell = instance.isOnGrid ? hit->cell + glm::ivec3(instance.worldFromLocal[3]) : hit->cell;
                    }
                    agrees |= seen == pick.entity && (seen.isNull() || cell == pick.cell);
                }
                hits += !pick.entity.isNull();
                differences += !agrees;
            }
        }
        CHECK_MSG(turned > 100 && hits > 100 && differences <= 4, "{} turned, {} hits, {} differences", turned, hits, differences); // 234 rays
        CHECK(session.image(*play, 2) == Session(context, kExtent).image(*play, 2)); // the same as a new renderer
    });
}

// A quarter turn of a group shows the same as its voxels turned by a quarter, with light, shadow, glass and
// reflections.
VX_TEST("render.a_quarter_turn_looks_like_turned_voxels") {
    withGpu([](gpu::Context& context) {
        Stage still, moving;
        const Uuid group = generateUuid();
        const std::vector<glm::ivec3> cells = [] { // an uneven shape
            std::vector<glm::ivec3> all;
            for (int y = 0; y < 12; ++y)
                for (int z = 0; z < 9; ++z)
                    for (int x = 0; x < 20 - y; ++x)
                        if ((x / 3 + y / 4 + z / 3) % 3 != 0) all.push_back({x, y, z});
            return all;
        }();
        for (Stage* stage : {&still, &moving}) {
            stage->set(stage->materials[1], {.albedo = {0.4f, 0.9f, 0.6f}, .roughness = 0.1f, .transmission = 0.9f, .tintDistance = 6.0f});
            stage->set(stage->materials[2], {.albedo = {0.8f, 0.8f, 0.8f}, .roughness = 0.05f});
            VoxelVolume floor;
            fillBox(floor, {-40, -14, -40}, {40, -12, 40}, stage->materials[2]);
            setVoxels(stage->world, {}, allRuns(floor));
            addEntity(stage->world, "Sun", {pose({}, -50.0f, {1, 0.5f, 0}), SunLight{{1, 1, 1}, 2.0f}});
            addEntity(stage->world, "Lamp", {pose({15, 10, 25}), PointLight{{1.0f, 0.6f, 0.3f}, 8.0f, 60.0f}});
            std::vector<VoxelRun> runs;
            for (const glm::ivec3 c : cells) {
                const MaterialNumber material = stage->materials[c.x < 8 ? 1 : 0];
                // A quarter turn about y maps x to -z and z to x, so the cell [z, z+1) lies at the same place.
                runs.push_back(runAt(stage == &still ? glm::ivec3(c.z, c.y, -c.x - 1) : c, material));
            }
            const Uuid shape = addDefinition(stage->world, {}, "shape");
            setVoxels(stage->world, shape, runs);
            mustApply(stage->world, CreateEntity{group, {Name{"shape"}, Transform{{-6, -8, 10}, {1, 0, 0, 0}}, GroupRef{shape}}});
        }
        updateDerived(moving.world);
        const std::unique_ptr<World> play = moving.world.playCopy();
        Session session(context, kSmall);
        session.settings.reflections = true;
        const std::vector<uint8_t> before = session.image(*play, 4);
        mustApply(*play, SetComponent{group, pose({-6, -8, 10}, 90.0f)});
        const std::vector<uint8_t> expected = session.image(still.world, 4), turned = session.image(*play, 4);
        CHECK_MSG(meanDifference(expected, before) > 1.0, "{}", meanDifference(expected, before));
        CHECK_MSG(meanDifference(expected, turned) < 0.3, "{}", meanDifference(expected, turned)); // rays that graze an edge
    });
}

VX_TEST("render.play_uploads_only_what_changes") { // design v3 3.1
    withGpu([](gpu::Context& context) {
        Stage stage;
        const Uuid box = stage.box({40, 20, 20}, stage.materials[0]);
        const Uuid left = stage.place(box, {-25, 0, 0}), right = stage.place(box, {25, 0, 0});
        Session session(context, kSmall);
        const std::vector<uint8_t> image = session.image(stage.world, 2);
        const uint64_t uploaded = session.renderer().chunksUploaded();
        CHECK(uploaded > 0);
        const std::unique_ptr<World> play = stage.world.playCopy();
        CHECK(session.image(*play, 2) == image && session.renderer().chunksUploaded() == uploaded);
        for (int i = 1; i <= 5; ++i) {
            mustApply(*play, SetComponent{left, pose({-25, 0, 0}, 10.0f * float(i))});
            session.frame(*play);
        }
        CHECK(session.renderer().chunksUploaded() == uploaded);
        updateDerived(*play);
        const Uuid own = play->ownDefinition(play->find(right));
        play->setChunk(own, {0, 0, 0}, {});
        CHECK(session.image(*play, 2) != image);
        CHECK(session.renderer().chunksUploaded() == uploaded); // removing one takes no upload, copying the others neither
        CHECK(session.image(stage.world, 2) == image && session.renderer().chunksUploaded() == uploaded); // Stop
    });
}

VX_TEST("render.spotlights") { // design v3 5.2
    withGpu([](gpu::Context& context) {
        Stage stage;
        stage.darken();
        VoxelVolume wall;
        fillBox(wall, {-60, -40, -2}, {60, 40, 0}, stage.materials[0]);
        setVoxels(stage.world, {}, allRuns(wall));
        const SpotLight light{.intensity = 3.0f, .range = 200.0f, .innerAngle = glm::radians(10.0f), .outerAngle = glm::radians(15.0f)};
        const Uuid lamp = addEntity(stage.world, "Lamp", {pose({0, 0, 40}), light}); // towards the wall
        Session session(context, kSmall);
        const auto red = [&](const std::vector<uint8_t>& image, uint32_t x) { return int(pixel(image, x, 45)[0]); };
        const std::vector<uint8_t> image = session.image(stage.world, 4);
        CHECK_MSG(red(image, 80) > 100 && red(image, 50) == 0 && red(image, 110) == 0, "{} {} {}", red(image, 80), red(image, 50), red(image, 110));
        const std::unique_ptr<World> play = stage.world.playCopy();
        mustApply(*play, SetComponent{lamp, pose({0, 0, 40}, 25.0f)}); // turned to the left
        const std::vector<uint8_t> turned = session.image(*play, 4);
        CHECK_MSG(red(turned, 80) == 0 && red(turned, 52) > 50, "{} {}", red(turned, 80), red(turned, 52));
        mustApply(*play, SetComponent{lamp, pose({0, 0, 40}, 180.0f)});
        CHECK(red(session.image(*play, 4), 80) == 0);

        // Only so many lights count, and those marked as important come first.
        for (int i = 0; i < 9; ++i) addEntity(stage.world, "Near", {pose({float(i) - 4.0f, 5, 58}, 180.0f), light}); // they shine away from the wall
        CHECK(session.image(stage.world, 4) != image && red(session.image(stage.world, 4), 80) == 0);
        session.settings.maxLights = 10;
        CHECK(session.image(stage.world, 4) == image);
        session.settings.maxLights = 1;
        SpotLight important = light;
        important.important = true;
        mustApply(stage.world, SetComponent{lamp, important});
        CHECK(session.image(stage.world, 4) == image);
    });
}

// Design v3 12.2: --headless --play. The last image shows where the scripts have brought everything, and it is the same each time.
// Through the eyes of a character: its own body is not in the way, but its shadow is there (design v3 7.3).
VX_TEST("render.what_the_camera_is_inside_of_only_casts_a_shadow") {
    withGpu([](gpu::Context& context) {
        Stage stage;
        VoxelVolume floor;
        fillBox(floor, {-40, -14, -40}, {40, -12, 40}, stage.materials[2]);
        setVoxels(stage.world, {}, allRuns(floor));
        addEntity(stage.world, "Sun", {pose({}, -50.0f, {1, 0.5f, 0}), SunLight{{1, 1, 1}, 2.0f}});
        const Uuid box = stage.place(stage.box({12, 12, 12}, stage.materials[0]), {-6, -6, 10});
        updateDerived(stage.world);
        const std::unique_ptr<World> play = stage.world.playCopy();
        Session session(context, kSmall);
        const std::vector<uint8_t> all = session.image(*play, 4);
        play->registryForSystems().emplace<NotForCamera>(play->find(box));
        const std::vector<uint8_t> unseen = session.image(*play, 4);
        mustApply(*play, SetComponent{box, Disabled{}});
        const std::vector<uint8_t> gone = session.image(*play, 4);
        const auto at = [&](const std::vector<uint8_t>& image, uint32_t x, uint32_t y) { return int(image[(std::size_t(y) * kSmall.width + x) * 4 + 1]); };
        std::size_t shadow = 0, body = 0;
        for (uint32_t y = 0; y < kSmall.height; ++y)
            for (uint32_t x = 0; x < kSmall.width; ++x) {
                shadow += at(unseen, x, y) < at(gone, x, y) - 40; // the floor is darker there
                body += std::abs(at(unseen, x, y) - at(all, x, y)) > 25;
            }
        CHECK_MSG(shadow > 30 && body > 100, "{} pixels in the shadow, {} of the body", shadow, body);
    });
}

VX_TEST("render.a_played_scene_is_the_same_every_time") {
    withGpu([](gpu::Context& context) {
        World world;
        app::buildScene(world, app::SceneKind::Test);
        const Uuid script = generateUuid();
        mustApply(world, CreateScript{script, "turn.lua"});
        for (const Uuid id : world.sceneEntities()) {
            const GroupRef* group = world.registry().try_get<GroupRef>(world.find(id));
            if (!group) continue;
            mustApply(world, SetComponent{group->definition, Scripts{{{script, {}}}}, group->definition});
            break;
        }
        updateDerived(world);
        const auto image = [&](uint32_t frames, float speed) {
            app::Game game(world, {.scripts = {{"turn.lua", std::format("function update(self, dt) self.object:turn({} * dt) end", speed)}}, .graphics = {}});
            const app::HeadlessResult result = app::renderHeadless(context, world, {.shaderDir = kShaderDir, .extent = kSmall, .samples = 4, .settings = game.graphics(), .game = &game, .playFrames = frames});
            CHECK(game.console().empty());
            return result.image;
        };
        const io::ImageRgba8 first = image(30, 60.0f), again = image(30, 60.0f), still = image(30, 0.0f);
        CHECK(first.pixels == again.pixels);
        const io::ImageRgba8 before = app::renderHeadless(context, world, {.shaderDir = kShaderDir, .extent = kSmall, .samples = 30}).image; // as many as the still one
        CHECK(first.pixels != before.pixels);
        CHECK(still.pixels == before.pixels); // running copies look like the edited scene
    });
}

VX_TEST("golden.lighthouse_played") { // design v3 12.2: the example after two seconds, with everything that moves in it
    const auto session = app::Session::open(std::filesystem::path(VX_SOURCE_DIR) / "examples/lighthouse");
    updateDerived(session->world());
    app::Game game(session->world(), {.scripts = app::ScriptLibrary(session->folder()).texts(), .graphics = {}});
    checkGolden(session->world(), "lighthouse_played.png", {.extent = app::kGoldenExtent, .samples = app::kGoldenSamples, .game = &game, .playFrames = 120});
    CHECK(game.console().empty());
}
