// What the camera adds to the picture (design v4 10): blur of what is not in focus. Exposure and glow are in sky_test.cpp.
#include "render_stage.h"

#include <cmath>
#include <cstring>

using namespace vx;
using namespace vxtest;

namespace {

struct Posts : Stage { // a wall far away, and two posts in front of it
    Posts() {
        camera = [&] {
            for (const auto [entity, id] : world.registry().view<const PersistentId, const ActiveCamera>().each()) return id.value;
            return Uuid{};
        }();
        mustApply(world, SetComponent{sky, Environment{glm::vec3(1.0f), glm::vec3(1.0f), 1.0f}});
        place(box({400, 300, 4}, materials[2]), {0, 0, -242});  // 300 voxels away
        place(box({10, 100, 2}, materials[0]), {-12, 0, -1});   // 60
        place(box({4, 100, 2}, materials[1]), {10, 0, 39});     // 20
    }
    void focus(CameraEffects effects) { mustApply(world, SetComponent{camera, effects}); }
    Uuid camera;
};

std::vector<uint8_t> captured(gpu::Context& context, World& world) {
    CaptureSettings settings;
    settings.width = kSmall.width;
    settings.height = kSmall.height;
    settings.samples = 128;
    const std::vector<uint32_t> picture = capture(context, world, settings);
    std::vector<uint8_t> bytes(picture.size() * 4);
    std::memcpy(bytes.data(), picture.data(), bytes.size());
    return bytes;
}

} // namespace

VX_TEST("effects.blur_looks_like_that_of_a_lens") {
    withGpu([](gpu::Context& context) {
        Posts stage;
        Session session(context, kSmall);
        session.settings = pathTracedSettings();
        for (const float focus : {20.0f, 60.0f, 300.0f}) {
            stage.focus({.blur = focus > 100.0f ? 0.4f : 1.0f, .focusDistance = focus});
            const std::vector<uint8_t> quick = session.image(stage.world, 16), lens = captured(context, stage.world);
            const double difference = largestDifference(quick, lens);
            CHECK_MSG(difference < 25.0, "focus at {}: {}", focus, difference);
        }
        // And both are not the picture without blur.
        stage.focus({});
        CHECK(largestDifference(session.image(stage.world, 16), captured(context, stage.world)) < 6.0);
        const std::vector<uint8_t> sharp = session.image(stage.world, 16);
        stage.focus({.blur = 1.0f, .focusDistance = 300.0f});
        CHECK(largestDifference(session.image(stage.world, 16), sharp) > 25.0);
    });
}

VX_TEST("effects.what_is_in_focus_stays_sharp") {
    withGpu([](gpu::Context& context) {
        Posts stage;
        Session session(context, kSmall);
        const std::vector<uint8_t> without = session.image(stage.world, 4);
        // Nothing is near this part of the wall, and the middle of the picture shows it: the automatic focus finds it.
        const Part wall{{85, 20}, {95, 70}};
        stage.focus({.blur = 1.0f});
        const std::vector<uint8_t> automatic = session.image(stage.world, 4);
        stage.focus({.blur = 1.0f, .focusDistance = 300.0f});
        CHECK(session.image(stage.world, 4) == automatic);
        for (uint32_t y = wall.lo.y; y < wall.hi.y; ++y)
            for (std::size_t i = 4 * (y * kSmall.width + wall.lo.x); i < 4 * (y * kSmall.width + wall.hi.x); ++i) CHECK(without[i] == automatic[i]);
        // The user can switch it off.
        session.settings.backgroundBlur = false;
        CHECK(session.image(stage.world, 4) == without);
    });
}
