// Path tracing while something moves (design v4 7, 13.2): the picture has to be nearly as clean as one that has had a long
// time, without the traces of what was there before.
#include "render_stage.h"

#include <cmath>

using namespace vx;
using namespace vxtest;

namespace {

RenderSettings realTime() {
    RenderSettings settings = pathTracedSettings();
    settings.automaticScale = false;
    settings.renderScale = 100;
    settings.sharpness = 0.0f;
    return settings;
}
// The same light, but every pixel is the mean of its own samples.
RenderSettings exact(RenderSettings settings) {
    settings.filterLight = settings.filterReflections = settings.filterShadows = false;
    settings.historyFrames = settings.extraPaths = 0;
    settings.upscaler = Upscaler::Simple;
    return settings;
}

struct Rooms : Stage { // a floor, a wall and a lamp under a dim sky
    Rooms() {
        mustApply(world, SetComponent{sky, Environment{{0.05f, 0.08f, 0.15f}, {0.1f, 0.1f, 0.1f}, 1.0f}});
        set(materials[0], {.albedo = {0.7f, 0.7f, 0.7f}, .roughness = 0.8f});
        VoxelVolume room;
        fillBox(room, {-60, -24, -40}, {60, -20, 50}, materials[0]);
        fillBox(room, {-60, -20, -40}, {60, 40, -36}, materials[0]);
        setVoxels(world, {}, allRuns(room));
        for (const auto [entity, id] : world.registry().view<const PersistentId, const ActiveCamera>().each()) camera = id.value;
        mustApply(world, CreateEntity{lamp, {Name{"Lamp"}, Transform{{20, 20, 10}, {1, 0, 0, 0}}, PointLight{{1.0f, 0.8f, 0.6f}, 4.0f, 200.0f, true, 3.0f}}});
        box_ = place(box({12, 14, 12}, materials[1]), {-14, -13, 0});
    }
    void look(float x) { mustApply(world, SetComponent{camera, Transform{{x, 0, 60}, {1, 0, 0, 0}}}); }
    Uuid camera, lamp = generateUuid(), box_;
};

// The root of the mean square of the difference, of the means of 2 x 2 pixels.
double error(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    double sum = 0.0;
    std::size_t count = 0;
    for (uint32_t y = 0; y + 1 < kSmall.height; y += 2)
        for (uint32_t x = 0; x + 1 < kSmall.width; x += 2)
            for (uint32_t c = 0; c < 3; ++c) {
                double difference = 0.0;
                for (const uint32_t at : {y * kSmall.width + x, y * kSmall.width + x + 1, (y + 1) * kSmall.width + x, (y + 1) * kSmall.width + x + 1})
                    difference += double(a[4 * at + c]) - double(b[4 * at + c]);
                sum += difference * difference / 16.0;
                ++count;
            }
    return std::sqrt(sum / double(count));
}

std::vector<uint8_t> whileMoving(Session& session, Rooms& stage, const RenderSettings& settings, int frames = 20) {
    session.renderer().apply(settings);
    session.renderer().restartSequence();
    for (int i = frames; i-- > 0;) {
        stage.look(float(-i));
        session.frame(stage.world);
    }
    return session.shown();
}
std::vector<uint8_t> afterLong(Session& session, World& world, const RenderSettings& settings, uint32_t samples = 200) {
    session.settings = exact(settings);
    return session.image(world, samples);
}

} // namespace

VX_TEST("realtime.a_picture_in_motion_is_clean") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Rooms stage;
        const std::vector<uint8_t> clean = whileMoving(session, stage, realTime()), grainy = whileMoving(session, stage, exact(realTime()));
        const std::vector<uint8_t> truth = afterLong(session, stage.world, realTime());
        const double left = error(clean, truth), before = error(grainy, truth);
        CHECK_MSG(left < 3.0 && 2.0 * left < before, "{} instead of {}", left, before);
    });
}

VX_TEST("realtime.reflections_in_water_and_glass_are_clean") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Rooms stage;
        stage.set(stage.materials[2], {.albedo = {0.8f, 0.95f, 0.9f}, .roughness = 0.05f, .transmission = 0.9f, .bending = 1.33f});
        stage.place(stage.box({70, 8, 40}, stage.materials[2]), {0, -16, 25});
        const std::vector<uint8_t> clean = whileMoving(session, stage, realTime()), grainy = whileMoving(session, stage, exact(realTime()));
        const std::vector<uint8_t> truth = afterLong(session, stage.world, realTime());
        const double left = error(clean, truth), before = error(grainy, truth);
        CHECK_MSG(left < 6.0 && 2.0 * left < before, "{} instead of {}", left, before);
    });
}

VX_TEST("realtime.a_picture_that_stands_still_becomes_exact") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Rooms stage;
        session.settings = realTime();
        const std::vector<uint8_t> still = session.image(stage.world, 100);
        const double difference = error(still, afterLong(session, stage.world, realTime()));
        CHECK_MSG(difference < 2.0, "{}", difference);
    });
}

VX_TEST("realtime.nothing_stays_behind") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Rooms stage;
        whileMoving(session, stage, realTime());
        // A box jumps away, and the light goes out.
        mustApply(stage.world, SetComponent{stage.box_, Transform{{16, -13, 0}, {1, 0, 0, 0}}});
        for (int i = 0; i < 30; ++i) session.frame(stage.world);
        const std::vector<uint8_t> moved = session.shown();
        double difference = error(moved, afterLong(session, stage.world, realTime()));
        CHECK_MSG(difference < 4.0, "after a box has moved: {}", difference);

        session.renderer().apply(realTime());
        for (int i = 0; i < 20; ++i) session.frame(stage.world);
        mustApply(stage.world, DestroyEntity{stage.lamp});
        for (int i = 0; i < 30; ++i) session.frame(stage.world);
        const std::vector<uint8_t> dark = session.shown();
        difference = error(dark, afterLong(session, stage.world, realTime()));
        CHECK_MSG(difference < 5.0, "after the light has gone out: {}", difference);
    });
}
