// The patterns of light that glass and metal throw (design v4 6.4, ADR-0055).
#include "images.h"
#include "render_stage.h"

#include "render/photon_targets.h"

#include <algorithm>
#include <cmath>

using namespace vx;
using namespace vxtest;

namespace {

RenderSettings withPhotons(uint32_t bounces = 0) {
    RenderSettings settings = pathTracedSettings();
    settings.automaticScale = false;
    settings.upscaler = Upscaler::Simple;
    settings.sharpness = 0.0f;
    settings.shadows = Shadows::Hard;
    settings.bounces = bounces;
    settings.guessBounces = settings.limitDots = settings.ambientOcclusion = false;
    settings.filterLight = settings.filterReflections = settings.filterShadows = false;
    settings.historyFrames = settings.extraPaths = 0;
    settings.lightCutoff = LightCutoff::Low;
    settings.haze = settings.automaticExposure = settings.glow = false;
    settings.glassCaustics = true;
    settings.photonDistance = 1024;
    return settings;
}

// A pane over a floor. The camera sees the floor below it.
struct Pane : Stage {
    Pane() {
        darken();
        set(materials[0], {.albedo = glm::vec3(0.6f), .roughness = 1.0f});
        set(materials[1], almostAir());
        place(box({200, 4, 160}, materials[0]), {0, -24, -20});
        pane = place(box({140, 2, 100}, materials[1]), {0, 24, -10});
    }
    static MaterialAsset almostAir() { // it only takes colour away: photons have to bring just what went straight before
        return {.albedo = {0.7f, 0.9f, 1.0f}, .transmission = 0.9f, .tintDistance = 8.0f, .bending = 1.0001f};
    }
    void shine(glm::vec3 towards, float intensity) {
        const glm::vec3 z = glm::normalize(towards), x = glm::normalize(glm::cross(glm::vec3(0, 0.3f, 1), z));
        light(SunLight{glm::vec3(1.0f), intensity}, {}, glm::quat_cast(glm::mat3(x, glm::cross(z, x), z)));
    }
    template <class T> Uuid light(const T& component, glm::vec3 position, glm::quat rotation = {1, 0, 0, 0}) {
        const Uuid id = generateUuid();
        mustApply(world, CreateEntity{id, {Name{"Light"}, Transform{position, rotation}, component}});
        return id;
    }
    Uuid pane;
};
constexpr Part kBelow{{50, 62}, {110, 78}};

double spreadOf(const std::vector<uint8_t>& image, Part part) { // how far the pixels are from their mean
    double sum = 0.0;
    const double middle = mean(image, part)[1];
    for (uint32_t y = part.lo.y; y < part.hi.y; ++y)
        for (uint32_t x = part.lo.x; x < part.hi.x; ++x) sum += std::abs(double(image[4 * (y * kSmall.width + x) + 1]) - middle);
    return sum / double((part.hi.x - part.lo.x) * (part.hi.y - part.lo.y));
}

ImageAsset waves() { // a normal map
    return pngImage(128, 128, [](uint32_t x, uint32_t y) {
        const float a = float(x) / 128.0f * 6.2832f, b = float(y) / 128.0f * 6.2832f;
        const float dx = 0.12f * (std::cos(a + std::sin(b)) + 0.7f * std::cos(2.0f * a + b)), dy = 0.12f * (std::cos(b + std::sin(a)) + 0.7f * std::cos(a + 2.0f * b));
        return Pixel(glm::normalize(glm::vec3(-dx, -dy, 1.0f)) * 127.5f + 128.0f);
    });
}

} // namespace

VX_TEST("photons.they_bring_what_straight_light_leaves_out") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        const glm::quat down = glm::angleAxis(glm::radians(-90.0f), glm::vec3(1, 0, 0));
        const std::vector<std::pair<const char*, std::function<void(Pane&)>>> cases{
            {"sun", [](Pane& p) { p.shine({0.3f, 1.0f, 0.2f}, 2.5f); }},
            {"lamp", [](Pane& p) { p.light(PointLight{{1.0f, 0.9f, 0.8f}, 8.0f, 200.0f, true}, {10, 70, -10}); }},
            {"physical lamp", [](Pane& p) { p.light(PointLight{{1.0f, 0.9f, 0.8f}, 4.0f, 200.0f, true, 1.0f, Falloff::Physical}, {10, 70, -10}); }},
            {"narrow spotlight", [&](Pane& p) { p.light(SpotLight{{1.0f, 1.0f, 1.0f}, 20.0f, 200.0f, glm::radians(10.0f), glm::radians(14.0f), true}, {0, 70, 0}, down); }},
            {"lamp in a lantern", [](Pane& p) { // the glass is all around it
                 VoxelVolume lantern;
                 fillBox(lantern, {4, 2, 4}, {24, 22, 24}, p.materials[1]);
                 fillBox(lantern, {6, 4, 6}, {22, 20, 22}, kAir);
                 p.place(addDefinition(p.world, lantern, "lantern"), {-14, 0, -14});
                 mustApply(p.world, DestroyEntity{p.pane});
                 p.light(PointLight{{1.0f, 0.9f, 0.8f}, 5.0f, 100.0f, true}, {0, 12, 0});
             }},
        };
        for (const auto& [name, light] : cases) {
            Pane stage;
            light(stage);
            session.settings = withPhotons();
            const std::vector<uint8_t> photons = session.image(stage.world, 32);
            session.settings.glassCaustics = false;
            const std::vector<uint8_t> straight = session.image(stage.world, 32);
            const auto a = mean(photons, kBelow), b = mean(straight, kBelow);
            CHECK_MSG(b[0] > 40.0, "{}: too dark to say anything, {}", name, b[0]);
            for (int c = 0; c < 3; ++c) CHECK_MSG(std::abs(a[c] - b[c]) < 2.5, "{}: {} instead of {}", name, a[c], b[c]);
            CHECK_MSG(largestDifference(photons, straight, 10) < 12.0, "{}: {}", name, largestDifference(photons, straight, 10));
        }
    });
}

VX_TEST("photons.bumps_gather_the_light") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Pane stage;
        stage.shine({0.1f, 1.0f, 0.1f}, 1.0f);
        MaterialAsset glass{.albedo = glm::vec3(1.0f), .transmission = 1.0f, .tintDistance = 1e4f, .bending = 1.5f, .imageSize = 24.0f};
        const auto look = [&](uint32_t samples) {
            stage.set(stage.materials[1], glass);
            return session.image(stage.world, samples);
        };
        session.settings = withPhotons();
        const std::vector<uint8_t> flat = look(32);
        glass.bumps[std::size_t(Side::Top)] = addImage(stage.world, waves());
        const std::vector<uint8_t> bumpy = look(32);
        const Part middle{{30, 66}, {130, 84}};
        CHECK_MSG(spreadOf(flat, middle) < 3.0, "{}", spreadOf(flat, middle));
        CHECK_MSG(spreadOf(bumpy, middle) > 25.0, "{}", spreadOf(bumpy, middle));
        glass.castsCaustics = false; // light goes straight through it
        const std::vector<uint8_t> straight = look(32);
        CHECK_MSG(spreadOf(straight, middle) < 1.0, "{}", spreadOf(straight, middle));
    });
}

// Rays that bounce find what rough metal mirrors, too, if one waits long enough. Both ways must not add up.
VX_TEST("photons.metal_mirrors_as_much_as_paths_find") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Stage stage;
        stage.darken();
        stage.set(stage.materials[0], {.albedo = glm::vec3(0.3f), .roughness = 1.0f});
        stage.set(stage.materials[1], {.albedo = {1.0f, 0.8f, 0.5f}, .roughness = 0.3f, .metallic = 1.0f});
        stage.place(stage.box({200, 4, 160}, stage.materials[0]), {0, -24, -20});
        stage.place(stage.box({80, 60, 4}, stage.materials[1]), {0, 8, -30});
        // The sun comes from the front and above. The metal throws it down on the floor before it.
        mustApply(stage.world, CreateEntity{generateUuid(), {Name{"Sun"}, Transform{{}, glm::angleAxis(glm::radians(-50.0f), glm::vec3(1, 0, 0))}, SunLight{glm::vec3(1.0f), 2.5f}}});
        const Part before{{55, 69}, {105, 88}}; // all of it on the floor
        session.settings = withPhotons(1);
        const auto photons = mean(session.image(stage.world, 128), before);
        session.settings.glassCaustics = false;
        const auto found = mean(session.image(stage.world, 512), before);
        session.settings.bounces = 0;
        const auto direct = mean(session.image(stage.world, 8), before);
        CHECK_MSG(found[0] > direct[0] + 10.0, "{} and {}", found[0], direct[0]);
        for (int c = 0; c < 3; ++c) CHECK_MSG(std::abs(photons[c] - found[c]) < 1.0, "{} instead of {}; without the metal {}", photons[c], found[c], direct[c]);
    });
}

VX_TEST("photons.patterns_move_with_the_glass") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Pane stage;
        stage.shine({0.0f, 1.0f, 0.001f}, 1.0f);
        MaterialAsset glass{.albedo = glm::vec3(1.0f), .transmission = 1.0f, .tintDistance = 1e4f, .bending = 1.5f, .imageSize = 24.0f};
        glass.bumps[std::size_t(Side::Top)] = addImage(stage.world, waves());
        stage.set(stage.materials[1], glass);
        session.settings = withPhotons();
        session.image(stage.world, 32);
        // Gone at once, and there at once.
        mustApply(stage.world, SetComponent{stage.pane, Transform{{500, 24, -10}, {1, 0, 0, 0}}});
        for (int i = 0; i < 12; ++i) session.frame(stage.world);
        const std::vector<uint8_t> without = session.shown();
        CHECK_MSG(spreadOf(without, kBelow) < 1.0, "{}", spreadOf(without, kBelow));
        mustApply(stage.world, SetComponent{stage.pane, Transform{{0, 24, -10}, {1, 0, 0, 0}}});
        for (int i = 0; i < 12; ++i) session.frame(stage.world);
        CHECK(spreadOf(session.shown(), kBelow) > 20.0);
        mustApply(stage.world, DestroyEntity{stage.pane});
        session.frame(stage.world);
        CHECK(spreadOf(session.shown(), kBelow) < 1.0);
    });
}

VX_TEST("photons.a_capture_has_them_too") {
    withGpu([](gpu::Context& context) {
        Pane stage;
        stage.shine({0.1f, 1.0f, 0.1f}, 1.0f);
        MaterialAsset glass{.albedo = glm::vec3(1.0f), .transmission = 1.0f, .tintDistance = 1e4f, .bending = 1.5f, .imageSize = 24.0f};
        glass.bumps[std::size_t(Side::Top)] = addImage(stage.world, waves());
        stage.set(stage.materials[1], glass);
        CaptureSettings settings{.width = kSmall.width, .height = kSmall.height, .samples = 24, .bounces = 1};
        const std::vector<uint32_t> captured = capture(context, stage.world, settings);
        const auto* bytes = reinterpret_cast<const uint8_t*>(captured.data());
        const std::vector<uint8_t> image(bytes, bytes + captured.size() * 4);
        CHECK_MSG(spreadOf(image, kBelow) > 25.0, "{}", spreadOf(image, kBelow));
        Session session(context, kSmall);
        session.settings = settings.render;
        session.settings.automaticScale = false;
        session.settings.bounces = 1;
        session.settings.historyFrames = 0;
        const std::vector<uint8_t> live = session.image(stage.world, 32);
        for (uint32_t x = 10; x < 150; x += 20) {
            const Part part{{x, 66}, {x + 20, 86}};
            CHECK_MSG(std::abs(mean(image, part)[1] - mean(live, part)[1]) < 6.0, "at {}: {} instead of {}", x, mean(image, part)[1], mean(live, part)[1]);
        }
        settings.samples = 5;
        CHECK(capture(context, stage.world, settings, 1.0) == capture(context, stage.world, settings, 800.0)); // in one piece or many
    });
}

VX_TEST("photons.nothing_jumps_where_their_reach_ends") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Pane stage;
        stage.shine({0.2f, 1.0f, 0.1f}, 2.5f);
        session.settings = withPhotons();
        session.settings.glassCaustics = false;
        const std::vector<uint8_t> straight = session.image(stage.world, 32);
        session.settings.glassCaustics = true;
        for (const uint32_t reach : {40u, 70u, 100u}) { // the nearest and the farthest part of the pane are 24 and 140 voxels away
            session.settings.photonDistance = reach;
            const double difference = largestDifference(session.image(stage.world, 32), straight, 10);
            CHECK_MSG(difference < 8.0, "{} voxels: {}", reach, difference);
        }
    });
}

VX_TEST("photons.are_shared_by_how_much_light_there_is") {
    std::vector<gpu::VolumeInstance> instances(1);
    instances[0].worldFromLocal = instances[0].localFromWorld = glm::mat4(1.0f);
    std::vector<render::Caster> casters;
    for (int i = 0; i < 1000; ++i) casters.push_back({0, {{40 * i, 0, 0}, {40 * i + (i % 2 ? 32 : 8), 32, 32}}});
    gpu::Scene scene{};
    scene.sunDirection = {0, -1, 0};
    scene.sunColor = glm::vec3(1.0f);
    scene.sunIntensity = 1.0f;
    const gpu::Light lamp{.position = {400, 50, 16}, .range = 100.0f, .color = glm::vec3(1.0f), .intensity = 1.0f, .direction = {0, -1, 0}, .coneScale = 0.0f, .coneOffset = 1.0f, .size = 1.0f, .exact = 1.0f};
    const render::PhotonPlan all = render::planPhotons(casters, instances, scene, {&lamp, 1}, {0, 0, 0}, {100000, 1e6f});
    CHECK(all.reach < 1e6f && all.reach > 40.0f * 500); // there is no place for more targets
    uint32_t next = 0, small = 0, large = 0;
    for (const gpu::PhotonTarget& target : all.targets) {
        CHECK(target.first == next && target.count > 0);
        next += target.count;
        CHECK(float(target.lo.x) < all.reach);
        if (target.light == 1) CHECK(std::abs(float(target.lo.x) - 400.0f) < 140.0f); // it does not reach any farther
        else (target.hi.x - target.lo.x == 32 ? large : small) = target.count;
    }
    CHECK(next < 110000);
    CHECK_MSG(std::abs(double(large) / small - 4.0) < 0.3, "{} and {}", large, small);
    CHECK(render::planPhotons(casters, instances, scene, {}, {-1000, 0, 0}, {100000, 500.0f}).targets.empty());
}
