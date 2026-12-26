// The kinds of sky and what the camera makes of the light (design v4 9 and 10).
#include "images.h"
#include "render_stage.h"
#include "temp_dir.h"

#include "core/sky.h"
#include "core/undo.h"
#include "io/image_import.h"
#include "io/project_file.h"
#include "render/exposure.h"

#include <glm/gtc/packing.hpp>

#include <cmath>
#include <numeric>

using namespace vx;
using namespace vxtest;

namespace {

Environment realistic(float hour) { return {.ambient = 1.0f, .sky = SkyKind::Realistic, .timeOfDay = hour}; }

struct Outside : Stage { // a sun, and a camera that looks around
    Outside() {
        for (const auto [entity, id] : world.registry().view<const PersistentId, const ActiveCamera>().each()) camera = id.value;
        mustApply(world, CreateEntity{sun, {Name{"Sun"}, Transform{}, SunLight{.intensity = 3.0f}}});
    }
    void fill(Environment environment) { mustApply(world, SetComponent{sky, environment}); }
    void look(float yaw, float pitch) { // in degrees; 0: north, 90: west
        mustApply(world, SetComponent{camera, Transform{{0, 0, 60}, glm::angleAxis(glm::radians(yaw), glm::vec3(0, 1, 0)) * glm::angleAxis(glm::radians(pitch), glm::vec3(1, 0, 0))}});
    }
    void effects(CameraEffects value) { mustApply(world, SetComponent{camera, value}); }
    Uuid camera, sun = generateUuid();
};

// A panorama as a file: `color` for each place, from the north-west... to the right and from above to below.
std::vector<std::byte> hdrFile(const TempDir& dir, uint32_t height, const std::function<glm::vec3(float, float)>& color) {
    std::vector<uint32_t> pixels;
    for (uint32_t y = 0; y < height; ++y)
        for (uint32_t x = 0; x < 2 * height; ++x) {
            const glm::vec3 c = color((float(x) + 0.5f) / float(2 * height), (float(y) + 0.5f) / float(height));
            const float most = std::max({c.x, c.y, c.z, 1e-9f});
            const int exponent = std::ilogb(most) + 1;
            const glm::uvec3 parts(glm::min(c * std::ldexp(256.0f, -exponent), glm::vec3(255.0f)));
            pixels.push_back(parts.r | parts.g << 8 | parts.b << 16 | uint32_t(exponent + 128) << 24);
        }
    const std::filesystem::path file = dir.path() / "made.hdr";
    io::writeCapturedHdr(file, 2 * height, height, pixels);
    return io::readFile(file);
}

} // namespace

VX_TEST("sky.the_sun_follows_the_time") {
    const SkySun noon = sunOf({.timeOfDay = 12.0f, .sunHeight = 1.0f}), rising = sunOf({.timeOfDay = 6.0f}), setting = sunOf({.timeOfDay = 18.0f}), midnight = sunOf({.timeOfDay = 0.0f, .sunHeight = 1.0f});
    CHECK(glm::distance(noon.towards, glm::vec3(0.0f, std::sin(1.0f), std::cos(1.0f))) < 1e-4f); // in the south, which is +z
    CHECK(glm::distance(rising.towards, glm::vec3(1, 0, 0)) < 1e-4f && glm::distance(setting.towards, glm::vec3(-1, 0, 0)) < 1e-4f);
    CHECK(glm::distance(midnight.towards, -noon.towards * glm::vec3(1, 1, 1)) < 1e-4f && midnight.color == glm::vec3(0.0f));
    CHECK(glm::distance(sunOf({.timeOfDay = 6.0f, .north = glm::radians(90.0f)}).towards, glm::vec3(0, 0, 1)) < 1e-4f); // north is +x now
    // White at noon, red in the evening, and gone at night; more so if there is dust.
    CHECK(noon.color.r > 0.85f && noon.color.b > 0.55f && noon.color.r < 1.0f);
    CHECK(setting.color.r > 4.0f * setting.color.b && setting.color.r < 0.5f);
    CHECK(sunOf({.timeOfDay = 12.0f, .air = 1.0f}).color.r < noon.color.r);
    CHECK(nightOf(noon) == 0.0f && nightOf(midnight) == 1.0f);
    // Nothing jumps during the day.
    SkySun before = midnight;
    for (int i = 1; i <= 24 * 60; ++i) {
        const SkySun now = sunOf({.timeOfDay = float(i) / 60.0f, .sunHeight = 1.0f});
        CHECK_MSG(glm::distance(now.color, before.color) < 0.12f && std::abs(nightOf(now) - nightOf(before)) < 0.06f, "minute {}", i);
        before = now;
    }
}

VX_TEST("sky.a_day_has_its_colours") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Outside outside;
        const auto seen = [&](float hour, float yaw, float pitch) {
            outside.fill(realistic(hour));
            outside.look(yaw, pitch);
            return mean(session.image(outside.world, 1), {{70, 35}, {90, 55}});
        };
        const auto above = seen(12.0f, 0.0f, 70.0f), low = seen(12.0f, 0.0f, 4.0f);
        CHECK_MSG(above[2] > 1.3 * above[0] && above[2] > 60.0, "{} {} {}", above[0], above[1], above[2]);
        CHECK_MSG(low[0] > above[0] + 30.0, "{} at the horizon, {} above", low[0], above[0]);
        const auto west = seen(17.9f, 90.0f, 8.0f), east = seen(17.9f, -90.0f, 8.0f);
        CHECK_MSG(west[0] > 1.4 * west[2] && west[0] > 1.25 * east[0], "{} {} {}, {} in the east", west[0], west[1], west[2], east[0]);
        const auto night = seen(0.0f, 0.0f, 40.0f);
        CHECK_MSG(night[2] > 5.0 && night[2] < 60.0, "{}", night[2]);
        outside.fill([] { Environment none = realistic(0.0f); none.skyBrightness = 0.0f; return none; }());
        CHECK(mean(session.image(outside.world, 1))[2] < 1.0);
    });
}

VX_TEST("sky.both_modes_get_the_same_light_from_it") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Outside outside;
        outside.set(outside.materials[0], {.albedo = glm::vec3(0.8f), .roughness = 1.0f});
        outside.place(outside.box({400, 10, 400}, outside.materials[0]), {0, -30, 0}); // open to the whole sky
        outside.look(0.0f, -30.0f);
        for (const float hour : {12.0f, 17.7f, 0.0f}) {
            outside.fill(realistic(hour));
            session.settings = app::plainSettings();
            session.settings.shadows = Shadows::Hard;
            session.settings.ambientOcclusion = false;
            const auto fast = mean(session.image(outside.world, 4), {{0, 60}, {160, 90}});
            session.settings.bounces = 1;
            session.settings.otherLights = OtherLights::Random;
            const auto traced = mean(session.image(outside.world, 64), {{0, 60}, {160, 90}});
            for (std::size_t c = 0; c < 3; ++c) CHECK_MSG(std::abs(fast[c] - traced[c]) < 5.0, "at {}: {} and {}", hour, fast[c], traced[c]);
        }
    });
}

VX_TEST("sky.an_image_is_all_around_and_gives_light") {
    withGpu([](gpu::Context& context) {
        const TempDir dir;
        Session session(context, kSmall);
        Outside outside;
        // Red in the north, green in the east, blue in the south, dark in the west, and much brighter than white paper.
        const auto quarter = [](float x, float) {
            const int part = int(x * 4.0f + 0.5f) % 4;
            return part == 2 ? glm::vec3(4, 0, 0) : part == 3 ? glm::vec3(0, 4, 0) : part == 0 ? glm::vec3(0, 0, 4) : glm::vec3(0.0f);
        };
        const Uuid image = addImage(outside.world, io::imageFrom(hdrFile(dir, 64, quarter)), "around.hdr");
        Environment environment{.ambient = 1.0f, .sky = SkyKind::Image, .skyImage = image, .skyBrightness = 0.1f};
        mustApply(outside.world, DestroyEntity{outside.sun});
        const auto seen = [&](float yaw) {
            outside.fill(environment);
            outside.look(yaw, 0.0f);
            return mean(session.image(outside.world, 1), {{75, 40}, {85, 50}});
        };
        const auto north = seen(0.0f), east = seen(-90.0f), south = seen(180.0f), west = seen(90.0f);
        CHECK(north[0] > 100.0 && north[1] < 60.0 && east[1] > 100.0 && east[0] < 60.0 && south[2] > 100.0 && south[0] < 60.0 && west[0] + west[1] + west[2] < 5.0);
        environment.skyRotation = glm::radians(90.0f);
        const auto turned = seen(90.0f); // what was in the north is in the west now
        CHECK_MSG(turned[0] > 100.0 && turned[1] < 60.0, "{} {} {}", turned[0], turned[1], turned[2]);
        environment.skyRotation = 0.0f;
        environment.skyBrightness = 0.25f;

        // A white box gets its colours from there.
        outside.set(outside.materials[0], {.albedo = glm::vec3(0.8f), .roughness = 1.0f});
        outside.place(outside.box({30, 30, 30}, outside.materials[0]), {0, 0, 20});
        const auto south_ = seen(0.0f); // the side that the camera sees faces south
        CHECK_MSG(south_[2] > 60.0 && south_[2] > 2.0 * south_[0], "{} {} {}", south_[0], south_[1], south_[2]);

        // Without the image there are stars.
        environment.skyImage = generateUuid();
        CHECK(seen(90.0f)[2] > 2.0);
    });
}

VX_TEST("sky.images_of_it_are_kept") {
    const TempDir dir;
    World world;
    UndoStack history;
    const Uuid sky = generateUuid();
    const std::vector<std::byte> file = hdrFile(dir, 16, [](float x, float y) { return glm::vec3(x, y, 100.0f); });
    CHECK(throws<std::runtime_error>([&] { io::importSkyImage(dir.path() / "made.hdr", world); })); // there are no settings
    mustApply(world, CreateEntity{sky, {Name{"Settings"}, Environment{}}});
    CHECK(throws<std::runtime_error>([&] { io::importImage(dir.path() / "made.hdr", world, kDefaultMaterial, Side::Top); })); // only for the sky
    const WorldState before = capture(world);
    CHECK(history.perform(world, {"Add", io::importSkyImage(dir.path() / "made.hdr", world), 0, true}).empty());
    const Environment now = world.registry().get<Environment>(world.find(sky));
    CHECK(now.sky == SkyKind::Image && world.assets().images.count() == 1);

    const ImageRgba8 decoded = io::decodeImage(*world.assets().images.get(world.assets().images.find(now.skyImage))->file);
    CHECK(decoded.width == 32 && decoded.pixels.empty() && decoded.bright.size() == 32u * 16u * 4u && std::abs(glm::unpackHalf1x16(decoded.bright[2]) - 100.0f) < 0.5f);

    io::SavedFiles saved;
    io::Storage storage;
    io::saveProject(dir.path() / "p", world, "p", saved, storage);
    CHECK(std::filesystem::exists(dir.path() / "p/textures" / (toString(now.skyImage) + ".hdr")));
    const io::LoadedProject loaded = io::loadProject(dir.path() / "p");
    CHECK_MSG(loaded.warnings.empty(), "{}", loaded.warnings.front());
    CHECK(capture(*loaded.world) == capture(world));

    CHECK(!world.apply(DestroyImage{now.skyImage}).ok); // it is in use
    CHECK(history.perform(world, {"Take it out", {SetComponent{sky, Environment{}}}, 0, true}).empty());
    CHECK(world.assets().images.count() == 0);
    history.undo(world);
    CHECK(world.assets().images.count() == 1);
    history.undo(world);
    CHECK(capture(world) == before);
}

VX_TEST("sky.the_exposure_follows_the_light") {
    const CameraEffects effects{.automaticExposure = true, .lowestExposure = 0.25f, .highestExposure = 4.0f};
    std::vector<float> places(1000, std::log2(0.18f));
    render::AutomaticExposure exposure;
    exposure.add(places, effects, 0.0f);
    CHECK(std::abs(exposure.value() - 1.0f) < 0.01f); // the first one counts at once
    std::fill(places.begin(), places.begin() + 60, 10.0f); // a lamp changes nothing
    exposure.add(places, effects, 10.0f);
    CHECK(std::abs(exposure.value() - 1.0f) < 0.01f);
    // Into the dark: slowly, always further, and not without an end.
    std::ranges::fill(places, std::log2(0.001f));
    float last = exposure.value();
    for (int i = 0; i < 30; ++i) {
        exposure.add(places, effects, 1.0f / 30.0f);
        CHECK(exposure.value() > last && exposure.value() < 4.0f);
        last = exposure.value();
    }
    CHECK(last > 1.5f && last < 3.9f);
    exposure.add(places, effects, 100.0f);
    CHECK(std::abs(exposure.value() - 4.0f) < 0.01f);
    // Back into the light it is faster. How many frames there are does not matter.
    std::ranges::fill(places, std::log2(0.18f));
    render::AutomaticExposure other = exposure;
    exposure.add(places, effects, 0.5f);
    for (int i = 0; i < 50; ++i) other.add(places, effects, 0.01f);
    CHECK(exposure.value() < 1.6f && std::abs(exposure.value() - other.value()) < 0.01f);
}

VX_TEST("sky.a_dark_scene_is_shown_brighter") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Outside outside;
        mustApply(outside.world, DestroyEntity{outside.sun});
        outside.fill({glm::vec3(0.02f), glm::vec3(0.02f), 1.0f});
        const double plain = mean(session.image(outside.world, 8))[0];
        outside.effects({.exposure = 2.0f});
        const double twice = mean(session.image(outside.world, 8))[0];
        outside.effects({.automaticExposure = true, .highestExposure = 100.0f});
        session.options.seconds = 1e3f;
        const double automatic = mean(session.image(outside.world, 8))[0];
        session.settings.automaticExposure = false; // the user does not want it
        session.settings.fixedExposure = 2.0f;
        const double fixed = mean(session.image(outside.world, 8))[0];
        session.options.cameraEffects = false;
        CHECK(mean(session.image(outside.world, 8))[0] == plain);
        CHECK_MSG(twice > plain + 10.0 && fixed == twice && automatic > twice + 40.0, "{} {} {} {}", plain, twice, fixed, automatic);
    });
}

VX_TEST("sky.bright_things_glow") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Outside outside;
        outside.darken();
        mustApply(outside.world, DestroyEntity{outside.sun});
        outside.set(outside.materials[0], {.albedo = glm::vec3(1.0f), .emission = 20.0f});
        outside.place(outside.box({6, 6, 6}, outside.materials[0]), {0, 0, 0});
        const std::vector<uint8_t> plain = session.image(outside.world, 4);
        const Part around{{65, 30}, {95, 38}}, corner{{0, 0}, {15, 15}};
        CHECK(mean(plain, around)[0] < 1.0);
        outside.effects({.glow = 0.5f, .glowSize = 0.2f});
        const std::vector<uint8_t> narrow = session.image(outside.world, 4);
        outside.effects({.glow = 0.5f, .glowSize = 1.0f});
        const std::vector<uint8_t> wide = session.image(outside.world, 4);
        const double nearBy = mean(narrow, around)[0], far = mean(narrow, corner)[0], farther = mean(wide, corner)[0];
        CHECK_MSG(nearBy > 15.0 && far < 0.5 * nearBy && farther > far, "{} around it, {} in the corner, {} if it is large", nearBy, far, farther);
        session.settings.glow = false;
        CHECK(session.image(outside.world, 4) == plain);
        // A capture has the same glow.
        CaptureSettings settings{.width = kSmall.width, .height = kSmall.height, .samples = 8, .bounces = 0};
        const std::vector<uint32_t> captured = capture(context, outside.world, settings);
        const auto* bytes = reinterpret_cast<const uint8_t*>(captured.data());
        const double difference = largestDifference({bytes, bytes + captured.size() * 4}, wide, 10);
        CHECK_MSG(difference < 6.0, "{}", difference);
    });
}
