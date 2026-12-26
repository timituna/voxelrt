// Haze, fog and beams (design v4 8).
#include "render_stage.h"

#include <cmath>

using namespace vx;
using namespace vxtest;

namespace {

constexpr Part kMiddle{{75, 40}, {85, 50}};

RenderSettings withBeams() {
    RenderSettings settings = app::plainSettings();
    settings.shadows = Shadows::Hard;
    settings.hazeFrames = 1;
    return settings;
}

struct Air : Stage { // nothing but black air with haze
    Air() { fill({.visibility = 400.0f, .hazeColor = glm::vec3(1.0f), .glare = 0.0f}); }
    void fill(Environment environment) { mustApply(world, SetComponent{sky, environment}); }
    Uuid spot(glm::vec3 position, float angle, float cone = 0.15f) { // shines along +x, turned by the angle around z
        const Uuid id = generateUuid();
        mustApply(world, CreateEntity{id, {Name{"Beam"}, turned(position, angle), SpotLight{.color = glm::vec3(1.0f), .intensity = 40.0f, .range = 300.0f, .innerAngle = 0.8f * cone, .outerAngle = cone, .important = true}}});
        return id;
    }
    static Transform turned(glm::vec3 position, float angle) {
        return {position, glm::angleAxis(angle, glm::vec3(0, 0, 1)) * glm::angleAxis(glm::radians(-90.0f), glm::vec3(0, 1, 0))};
    }
};

} // namespace

VX_TEST("haze.takes_away_the_right_part_of_the_light") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        session.settings = app::plainSettings();
        const auto seen = [&](float emission, Environment environment) {
            Stage stage;
            stage.set(stage.materials[0], {.albedo = glm::vec3(1.0f), .emission = emission});
            stage.place(stage.box({200, 100, 4}, stage.materials[0]), {0, 0, -42}); // its face is 100 voxels away
            environment.ambient = 0.0f;
            mustApply(stage.world, SetComponent{stage.sky, environment});
            return mean(session.image(stage.world, 4), kMiddle)[0];
        };
        const double haze = seen(1.5f, {.visibility = 391.2f}), expected = seen(1.5f * std::exp(-1.0f), {});
        CHECK_MSG(std::abs(haze - expected) < 1.0, "{} instead of {}", haze, expected);
        // Fog has its full strength far below its height.
        const double fog = seen(1.5f, {.fogStrength = 0.1f, .fogHeight = 100.0f});
        CHECK_MSG(std::abs(fog - expected) < 1.0, "{} instead of {}", fog, expected);
        const double above = seen(1.5f, {.fogStrength = 1.0f, .fogHeight = -100.0f}), clear = seen(1.5f, {});
        CHECK_MSG(std::abs(above - clear) < 1.0, "{} instead of {}", above, clear);
    });
}

VX_TEST("haze.cannot_be_seen_in_even_light") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Stage stage;
        Environment even{glm::vec3(0.5f), glm::vec3(0.5f), 1.0f};
        mustApply(stage.world, SetComponent{stage.sky, even});
        const std::vector<uint8_t> clear = session.image(stage.world, 1);
        even.visibility = 100.0f;
        even.hazeColor = glm::vec3(1.0f);
        even.fogStrength = 0.5f;
        mustApply(stage.world, SetComponent{stage.sky, even});
        const double difference = meanDifference(clear, session.image(stage.world, 1));
        CHECK_MSG(difference < 0.6, "{}", difference);
    });
}

VX_TEST("haze.a_scene_without_it_does_not_change") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Stage stage;
        stage.place(stage.box({20, 20, 20}, stage.materials[0]), {0, 0, 0});
        const std::vector<uint8_t> with = session.image(stage.world, 2);
        session.settings.haze = false;
        CHECK(with == session.image(stage.world, 2));
    });
}

VX_TEST("haze.beams_stop_at_walls") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        Air air;
        air.spot({-60, 0, 0}, 0.0f);
        session.settings = withBeams();
        const std::vector<uint8_t> open = session.image(air.world, 32);
        const double before = mean(open, {{40, 40}, {60, 50}})[0], behind = mean(open, {{110, 40}, {130, 50}})[0], beside = mean(open, {{40, 5}, {60, 15}})[0];
        CHECK_MSG(before > 20.0 && behind > 20.0 && beside < 1.0, "{} {} {}", before, behind, beside);

        air.set(air.materials[0], {.albedo = glm::vec3(0.0f), .roughness = 1.0f});
        air.place(air.box({4, 60, 60}, air.materials[0]), {0, 0, 0});
        const std::vector<uint8_t> blocked = session.image(air.world, 32);
        const double stillThere = mean(blocked, {{40, 40}, {60, 50}})[0], dark = mean(blocked, {{110, 40}, {130, 50}})[0];
        CHECK_MSG(std::abs(stillThere - before) < 2.0 && dark < 3.0, "{} instead of {}, {} behind the wall", stillThere, before, dark);
    });
}

VX_TEST("haze.the_grid_and_a_capture_agree") {
    withGpu([](gpu::Context& context) {
        Air air;
        air.spot({-60, 0, 0}, 0.0f);
        mustApply(air.world, CreateEntity{generateUuid(), {Name{"Sun"}, Transform{{}, glm::angleAxis(glm::radians(-50.0f), glm::vec3(1, 0, 0))}, SunLight{glm::vec3(1.0f), 0.5f}}});
        air.place(air.box({10, 30, 60}, air.materials[0]), {0, 0, 0});
        CaptureSettings settings{.width = kSmall.width, .height = kSmall.height, .samples = 32, .bounces = 0};
        const std::vector<uint32_t> captured = capture(context, air.world, settings);
        const auto* bytes = reinterpret_cast<const uint8_t*>(captured.data());
        Session session(context, kSmall);
        session.settings = settings.render;
        session.settings.automaticScale = false;
        session.settings.bounces = 0;
        session.settings.historyFrames = 0;
        session.settings.hazeGrid = HazeGrid::Fine;
        session.settings.hazeFrames = 1;
        const double difference = largestDifference({bytes, bytes + captured.size() * 4}, session.image(air.world, 64), 10);
        CHECK_MSG(difference < 8.0, "{}", difference);
    });
}

VX_TEST("haze.a_beam_that_turns_leaves_no_trail") {
    withGpu([](gpu::Context& context) {
        for (RenderSettings settings : {RenderSettings{}, pathTracedSettings()}) {
            Session session(context, kSmall);
            Air air;
            const Uuid lamp = air.spot({-60, 0, 0}, 0.4f);
            settings.automaticScale = false;
            settings.renderScale = 100;
            settings.sharpness = 0.0f;
            session.renderer().apply(settings);
            for (int i = 24; i-- > 0;) {
                mustApply(air.world, SetComponent{lamp, Air::turned({-60, 0, 0}, -0.02f * float(i))}); // 70 degrees per second
                session.frame(air.world);
            }
            const std::vector<uint8_t> turning = session.shown();
            session.settings = settings;
            const std::vector<uint8_t> still = session.image(air.world, 64);
            const double difference = meanDifference(turning, still), light = mean(still)[0];
            CHECK_MSG(light > 5.0 && difference < 1.5, "{} of {}", difference, light);
        }
    });
}
