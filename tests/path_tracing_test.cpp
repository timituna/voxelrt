// The path tracer (design v4 5, 13.2): every way to find the light has to lead to the same picture.
#include "render_stage.h"

#include "app/capture_job.h"
#include "core/settings_info.h"
#include "core/voxel_ops.h"

#include <array>
#include <cmath>

using namespace vx;
using namespace vxtest;

namespace {

RenderSettings paths(uint32_t bounces) {
    RenderSettings settings = app::plainSettings();
    settings.shadows = Shadows::Hard;
    settings.otherLights = OtherLights::Random;
    settings.bounces = bounces;
    settings.glowLights = true;
    settings.limitDots = false;
    settings.reflections = true;
    settings.filterLight = settings.filterReflections = settings.filterShadows = false;
    settings.historyFrames = 0;
    settings.extraPaths = 0;
    return settings;
}

struct Part { // of a picture of the size kSmall
    glm::uvec2 lo{0, 0}, hi{kSmall.width, kSmall.height};
};

std::array<double, 3> mean(const std::vector<uint8_t>& image, Part part = {}) {
    std::array<double, 3> sum{};
    for (uint32_t y = part.lo.y; y < part.hi.y; ++y)
        for (uint32_t x = part.lo.x; x < part.hi.x; ++x)
            for (uint32_t c = 0; c < 3; ++c) sum[c] += std::pow(image[4 * (y * kSmall.width + x) + c] / 255.0, 2.2);
    for (double& value : sum) value = 255.0 * std::pow(value / (double(part.hi.x - part.lo.x) * (part.hi.y - part.lo.y)), 1.0 / 2.2);
    return sum;
}

// The means of blocks of pixels, so that grain does not count. They are means of light, not of the numbers in the
// picture, or grain would look like less light.
double largestDifference(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, uint32_t block = 10) {
    double most = 0.0;
    for (uint32_t y = 0; y < kSmall.height; y += block)
        for (uint32_t x = 0; x < kSmall.width; x += block) {
            const Part part{{x, y}, glm::min(glm::uvec2(x, y) + block, {kSmall.width, kSmall.height})};
            const auto left = mean(a, part), right = mean(b, part);
            for (int c = 0; c < 3; ++c) most = std::max(most, std::abs(left[c] - right[c]));
        }
    return most;
}

// A floor and a wall under a dark sky: only what a test adds lights them.
struct Room : Stage {
    Room() {
        darken();
        set(materials[0], {.albedo = {0.7f, 0.7f, 0.7f}, .roughness = 0.9f});
        VoxelVolume room;
        fillBox(room, {-60, -24, -40}, {60, -20, 50}, materials[0]);
        fillBox(room, {-60, -20, -40}, {60, 40, -36}, materials[0]);
        setVoxels(world, {}, allRuns(room));
    }
    Uuid glowing(glm::ivec3 size, glm::ivec3 position, float emission, bool lightsSurroundings = true) {
        set(materials[1], {.albedo = {1.0f, 0.8f, 0.5f}, .emission = emission, .lightsSurroundings = lightsSurroundings});
        return place(box(size, materials[1]), position);
    }
};

} // namespace

VX_TEST("paths.a_white_object_in_even_light_cannot_be_seen") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        session.settings = paths(8);
        for (const MaterialAsset& white : {MaterialAsset{.albedo = {1, 1, 1}, .roughness = 1.0f}, MaterialAsset{.albedo = {1, 1, 1}, .roughness = 0.1f, .metallic = 1.0f}}) {
            Stage stage;
            mustApply(stage.world, SetComponent{stage.sky, Environment{{0.4f, 0.4f, 0.4f}, {0.4f, 0.4f, 0.4f}, 1.0f}});
            stage.set(stage.materials[0], white);
            stage.place(stage.box({30, 20, 20}, stage.materials[0]), {0, 0, 0});
            stage.place(stage.box({10, 10, 10}, stage.materials[0]), {5, 0, 15});
            const std::vector<uint8_t> image = session.image(stage.world, 64);
            const auto object = mean(image, {{70, 35}, {90, 55}}), sky = mean(image, {{0, 0}, {20, 20}});
            for (int c = 0; c < 3; ++c) CHECK_MSG(std::abs(object[c] - sky[c]) < 3.0, "{} in front of {}", object[c], sky[c]);
        }
    });
}

VX_TEST("paths.without_bounces_it_looks_like_fast") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Room room;
        mustApply(room.world, CreateEntity{generateUuid(), {Name{"Lamp"}, Transform{{0, 15, 20}, {1, 0, 0, 0}}, PointLight{{1.0f, 0.8f, 0.6f}, 6.0f, 120.0f}}});
        room.place(room.box({10, 10, 10}, room.materials[2]), {-10, -8, 0});
        session.settings = paths(0);
        session.settings.reflections = session.settings.glowLights = session.settings.ambientOcclusion = false;
        const std::vector<uint8_t> traced = session.image(room.world, 16);
        session.settings.otherLights = OtherLights::All;
        const std::vector<uint8_t> fast = session.image(room.world, 16);
        CHECK(largestDifference(traced, fast) < 1.0);
    });
}

VX_TEST("paths.glowing_voxels_light_the_same_however_they_are_found") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Room room;
        // Dark, because one of the two ways also finds light that has bounced twice.
        room.set(room.materials[0], {.albedo = {0.03f, 0.03f, 0.03f}, .roughness = 0.9f});
        room.glowing({24, 10, 24}, {10, 0, -5}, 60.0f);
        session.settings = paths(1);
        const std::vector<uint8_t> chosen = session.image(room.world, 64);
        session.settings.glowLights = false;
        const std::vector<uint8_t> found = session.image(room.world, 512);
        const double difference = largestDifference(chosen, found, 30);
        CHECK_MSG(difference < 4.0, "{}", difference);
        CHECK(mean(found, {{20, 70}, {140, 88}})[0] > 30.0);

        room.glowing({24, 10, 24}, {10, 0, -5}, 60.0f, false); // only looks bright
        const std::vector<uint8_t> dark = session.image(room.world, 16);
        CHECK(mean(dark, {{0, 70}, {40, 88}})[0] < 1.0);
    });
}

VX_TEST("paths.lamps_light_the_same_however_they_are_chosen") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Room room;
        for (int i = 0; i < 24; ++i) {
            const glm::vec3 place(-50 + 20 * (i % 6), -10 + 12 * (i / 12), -25 + 25 * (i / 6 % 2));
            mustApply(room.world, CreateEntity{generateUuid(), {Name{"Lamp"}, Transform{place, {1, 0, 0, 0}},
                                                                PointLight{{0.5f + 0.02f * float(i), 0.8f, 1.0f - 0.03f * float(i)}, 1.5f, 60.0f, i % 5 == 0, 1.0f, i % 2 ? Falloff::Physical : Falloff::ByRange}}});
        }
        session.settings = paths(0);
        session.settings.maxLights = 64;
        session.settings.otherLights = OtherLights::All;
        const std::vector<uint8_t> all = session.image(room.world, 8);
        CHECK(mean(all)[1] > 30.0);
        session.settings.otherLights = OtherLights::Random;
        for (const uint32_t mainLamps : {0u, 3u}) {
            session.settings.mainLamps = mainLamps;
            const double difference = largestDifference(session.image(room.world, 256), all);
            CHECK_MSG(difference < 4.0, "{} main lamps: {}", mainLamps, difference);
        }
    });
}

VX_TEST("paths.a_glowing_voxel_is_as_bright_as_a_physical_lamp") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        session.settings = paths(1);
        const Part below{{75, 69}, {85, 73}}; // the floor at 0, -20, about 0
        const float emission = 100.0f, range = 50.0f, away = 0.2f * range;
        Room glowing;
        glowing.set(glowing.materials[0], {.albedo = {0.1f, 0.1f, 0.1f}, .roughness = 1.0f});
        glowing.set(glowing.materials[1], {.albedo = {1, 1, 1}, .emission = emission});
        glowing.place(glowing.box({4, 4, 4}, glowing.materials[1]), {0, 18, 0});
        const auto a = mean(session.image(glowing.world, 64), below);
        Room lamp;
        lamp.set(lamp.materials[0], {.albedo = {0.1f, 0.1f, 0.1f}, .roughness = 1.0f});
        mustApply(lamp.world, CreateEntity{generateUuid(), {Name{"Lamp"}, Transform{{0, 16, 0}, {1, 0, 0, 0}},
                                                            PointLight{{1, 1, 1}, emission * 16.0f / (away * away), range, false, 1.0f, Falloff::Physical}}});
        const auto b = mean(session.image(lamp.world, 64), below);
        CHECK_MSG(a[0] > 40.0 && std::abs(a[0] - b[0]) < 6.0, "{} and {}", a[0], b[0]);
    });
}

VX_TEST("paths.daylight_from_a_window_fills_a_room") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        const auto image = [&](bool hasWindow, uint32_t bounces) {
            Stage stage;
            stage.set(stage.materials[0], {.albedo = {0.8f, 0.8f, 0.8f}});
            VoxelVolume room;
            fillBox(room, {-40, -30, -40}, {40, 30, 70}, stage.materials[0]);
            fillBox(room, {-36, -26, -36}, {36, 26, 66}, kAir);
            if (hasWindow) fillBox(room, {36, -5, -20}, {40, 15, 10}, kAir);
            setVoxels(stage.world, {}, allRuns(room));
            session.settings = paths(bounces);
            session.settings.ambientOcclusion = false;
            return mean(session.image(stage.world, 64));
        };
        CHECK(image(false, 4)[0] < 0.5); // nothing leaks in
        const double one = image(true, 1)[0], four = image(true, 4)[0];
        CHECK_MSG(one > 10.0 && four > 1.2 * one, "{} and {}", one, four);
    });
}

// ---- Capture (design v4 4) --------------------------------------------------------------------------------
namespace {
std::vector<uint32_t> capture(gpu::Context& context, World& world, CaptureSettings settings, double millisecondsPerFrame = 1.0) {
    render::Renderer renderer(context, {.shaderDir = kShaderDir, .extent = {80, 60}, .settings = app::plainSettings(), .decodeImage = io::decodeImage});
    gpu::FrameRing frames(context);
    gpu::GpuTimer timer(context);
    updateDerived(world);
    const render::SceneView view = render::extract(world, {});
    const struct Idle { // before anything goes, also after a failure
        gpu::Context& context;
        ~Idle() { context.waitIdle(); }
    } idle{context};
    renderer.startCapture(app::captureDesc(settings));
    double part = 0.0;
    for (int i = 0; !renderer.captureProgress()->isDone; ++i) {
        CHECK(i < 5000);
        renderer.prepare(view);
        gpu::FrameSlot& slot = frames.waitForSlot();
        if (i > 1) renderer.addGpuTimes(std::array{gpu::PassTime{"paths", millisecondsPerFrame}}); // as if the GPU were so fast
        frames.begin(slot);
        timer.begin(slot.cmd, slot.index);
        renderer.record(slot.cmd, slot.index, view, timer);
        frames.submit(slot, VK_NULL_HANDLE);
        const double now = renderer.captureProgress()->part;
        CHECK(now >= part && now <= 1.0);
        part = now;
    }
    std::vector<uint32_t> result;
    renderer.readCapture(settings.format == CaptureFormat::Hdr, [&](std::span<const uint32_t> rows) { result.insert(result.end(), rows.begin(), rows.end()); });
    renderer.stopCapture();
    CHECK(!renderer.captureProgress());
    return result;
}
} // namespace

VX_TEST("paths.caustics_only_move_light") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Room room; // a pool with a lamp above it, seen from under water
        room.set(room.materials[2], {.albedo = {1.0f, 1.0f, 1.0f}, .roughness = 0.05f, .transmission = 1.0f, .tintDistance = 1e4f, .bending = 1.33f});
        const Uuid pool = generateUuid();
        const auto fill = [&](float ripples) {
            mustApply(room.world, SetComponent{pool, Water{.width = 200, .length = 200, .depth = 90, .material = room.world.materialId(room.materials[2]), .waves = {}, .rippleStrength = ripples, .rippleSize = 24.0f}});
        };
        mustApply(room.world, CreateEntity{pool, {Name{"Pool"}, Transform{{0, 30, 0}, {1, 0, 0, 0}}, Water{}}});
        mustApply(room.world, CreateEntity{generateUuid(), {Name{"Sun"}, Transform{{0, 0, 0}, glm::angleAxis(glm::radians(-80.0f), glm::vec3(1, 0, 0))}, SunLight{{1.0f, 1.0f, 1.0f}, 1.0f}}});
        session.settings = paths(0);
        session.settings.reflections = session.settings.glowLights = session.settings.ambientOcclusion = false;
        session.settings.bending = session.settings.ripples = session.settings.caustics = true;
        const Part floor{{10, 66}, {150, 90}};
        const auto spread = [&](const std::vector<uint8_t>& image) {
            double sum = 0.0;
            for (uint32_t y = floor.lo.y; y < floor.hi.y; ++y)
                for (uint32_t x = floor.lo.x; x < floor.hi.x; ++x) sum += std::abs(double(image[4 * (y * kSmall.width + x) + 1]) - mean(image, floor)[1]);
            return sum / double((floor.hi.x - floor.lo.x) * (floor.hi.y - floor.lo.y));
        };
        fill(0.0f);
        const std::vector<uint8_t> calm = session.image(room.world, 8);
        fill(0.15f);
        const std::vector<uint8_t> rippled = session.image(room.world, 8);
        const double before = mean(calm, floor)[1], after = mean(rippled, floor)[1];
        CHECK_MSG(before > 60.0 && std::abs(after - before) < 0.06 * before, "{} became {}", before, after);
        CHECK_MSG(spread(rippled) > spread(calm) + 8.0, "{} became {}", spread(calm), spread(rippled));
    });
}

VX_TEST("paths.frosted_glass_blurs_and_keeps_the_light") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Stage stage;
        stage.place(stage.box({20, 60, 2}, stage.materials[0]), {-10, 0, -30});
        stage.place(stage.box({20, 60, 2}, stage.materials[1]), {10, 0, -30});
        const auto glass = [&](float frosting) { stage.set(stage.materials[2], {.albedo = {1.0f, 1.0f, 1.0f}, .roughness = 0.05f, .transmission = 1.0f, .tintDistance = 1e4f, .frosting = frosting}); };
        glass(0.0f);
        stage.place(stage.box({60, 40, 2}, stage.materials[2]), {0, 0, 10});
        session.settings = paths(2);
        session.settings.frosting = true;
        const std::vector<uint8_t> clear = session.image(stage.world, 32);
        glass(0.5f);
        const std::vector<uint8_t> frosted = session.image(stage.world, 128);
        // On the red side near the edge there is some green now.
        const Part red{{72, 40}, {78, 50}}, all{{60, 30}, {100, 60}};
        CHECK_MSG(mean(frosted, red)[1] > mean(clear, red)[1] + 15.0, "{} became {}", mean(clear, red)[1], mean(frosted, red)[1]);
        for (int c = 0; c < 2; ++c) CHECK_MSG(std::abs(mean(frosted, all)[c] - mean(clear, all)[c]) < 0.1 * mean(clear, all)[c], "{} became {}", mean(clear, all)[c], mean(frosted, all)[c]);
        // And the same with filters.
        session.settings = pathTracedSettings();
        session.settings.automaticScale = false;
        session.renderer().apply(session.settings);
        session.renderer().restartSequence();
        for (int i = 0; i < 16; ++i) session.frame(stage.world);
        const double difference = largestDifference(session.shown(), frosted, 30);
        CHECK_MSG(difference < 12.0, "{}", difference);
    });
}

VX_TEST("paths.a_capture_does_not_depend_on_its_pieces") {
    withGpu([](gpu::Context& context) {
        Room room;
        room.glowing({24, 10, 24}, {10, 0, -5}, 60.0f);
        CaptureSettings settings{.width = 200, .height = 90, .samples = 5, .bounces = 2};
        const std::vector<uint32_t> fast = capture(context, room.world, settings, 1.0), slow = capture(context, room.world, settings, 800.0);
        CHECK(fast.size() == 200u * 90u && fast == slow);
    });
}

VX_TEST("paths.a_capture_looks_like_the_view") {
    withGpu([](gpu::Context& context) {
        Room room;
        room.glowing({24, 10, 24}, {10, 0, -5}, 60.0f);
        CaptureSettings settings{.width = kSmall.width, .height = kSmall.height, .samples = 64, .bounces = 1};
        const std::vector<uint32_t> captured = capture(context, room.world, settings);
        const auto* bytes = reinterpret_cast<const uint8_t*>(captured.data());
        Session session(context, kSmall);
        session.settings = settings.render;
        session.settings.automaticScale = false;
        session.settings.bounces = 1;
        session.settings.historyFrames = 0;
        const double difference = largestDifference({bytes, bytes + captured.size() * 4}, session.image(room.world, 64), 30);
        CHECK_MSG(difference < 2.0, "{}", difference);

        // With the full range, glowing voxels are as bright as their material says.
        settings.format = CaptureFormat::Hdr;
        settings.samples = 4;
        const std::vector<uint32_t> bright = capture(context, room.world, settings);
        const uint32_t pixel = bright[45 * kSmall.width + 95];
        const float red = (float(pixel & 255u) + 0.5f) * std::ldexp(1.0f, int(pixel >> 24) - 136);
        CHECK_MSG(std::abs(red - 60.0f) < 2.0f, "{}", red);
    });
}
