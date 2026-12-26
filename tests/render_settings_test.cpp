// The graphics settings and what they are there for (design v4 3.1, 13.2): clean pictures, fewer pixels, and every
// combination works.
#include "render_stage.h"

#include "core/settings_info.h"
#include "core/voxel_ops.h"
#include "render/resolution_scaler.h"

#include <algorithm>
#include <cmath>
#include <random>

#define CHECK_NEAR(a, b, tolerance) CHECK_MSG(std::abs((a) - (b)) <= tolerance, "{} instead of {}", a, b)

using namespace vx;
using namespace vxtest;

namespace {

RenderSettings fixedScale(RenderSettings settings, uint32_t scale = 100) {
    settings.automaticScale = false;
    settings.renderScale = scale;
    return settings;
}

// Steps, a wall, a lamp, glass, a mirror and a turned box: something for every part of the renderer.
struct Corner : Stage {
    Uuid lamp = generateUuid(), mover;
    Corner() {
        set(materials[1], {.albedo = {0.5f, 0.9f, 0.6f}, .roughness = 0.1f, .transmission = 0.9f, .tintDistance = 12.0f});
        set(materials[2], {.albedo = {0.9f, 0.9f, 0.9f}, .roughness = 0.2f, .metallic = 1.0f});
        VoxelVolume room;
        fillBox(room, {-60, -20, -40}, {60, -16, 60}, materials[0]);
        fillBox(room, {-60, -16, -40}, {60, 40, -36}, kDefaultNumber);
        for (int i = 0; i < 12; ++i) fillBox(room, {-50 + 2 * i, -16, -36}, {-48 + 2 * i, -15 + i, 0}, kDefaultNumber);
        fillBox(room, {5, -16, 10}, {25, 4, 12}, materials[1]);
        fillBox(room, {10, -16, -30}, {30, 5, -20}, materials[2]);
        setVoxels(world, {}, allRuns(room));
        mover = place(box({10, 10, 10}, materials[0]), {-10, -8, 0});
        mustApply(world, CreateEntity{lamp, {Name{"Lamp"}, Transform{{0, 15, 20}, {1, 0, 0, 0}}, PointLight{{1.0f, 0.8f, 0.6f}, 6.0f, 120.0f}}});
        addEntity(world, "Sun", {Transform{{}, glm::angleAxis(-0.7f, glm::normalize(glm::vec3(1, 0.4f, 0)))}, SunLight{{1, 1, 1}, 2.0f}});
    }
};

void look(World& world, glm::vec3 position, float yaw) {
    for (const auto [entity, id] : world.registry().view<const PersistentId, const ActiveCamera>().each())
        mustApply(world, SetComponent{id.value, Transform{position, glm::angleAxis(yaw, glm::vec3(0, 1, 0))}});
}

struct Collector { // the name, and both ends of the range
    std::vector<std::pair<std::string, std::string>> values;
    void operator()(const char* name, bool&) { values.insert(values.end(), {{name, "off"}, {name, "on"}}); }
    void operator()(const char* name, uint32_t&, Range r) {
        values.insert(values.end(), {{name, std::to_string(uint32_t(r.min))}, {name, std::to_string(uint32_t(r.max))}});
    }
    void operator()(const char* name, float&, Range r) { values.insert(values.end(), {{name, std::to_string(r.min)}, {name, std::to_string(r.max)}}); }
    void operator()(const char* name, uint32_t&, OneOf choices) {
        for (const unsigned value : choices.values) values.push_back({name, std::to_string(value)});
    }
    template <class E> void operator()(const char* name, E&, Choices choices) {
        for (const char* value : choices.names) values.push_back({name, value});
    }
};

std::vector<std::pair<std::string, std::string>> allValues() {
    Collector all;
    RenderSettings settings;
    visit(settings, all);
    return all.values;
}

} // namespace

VX_TEST("app.every_setting_has_a_text_and_a_group") {
    std::string last;
    std::size_t fields = 0;
    for (const auto& [name, value] : allValues()) {
        if (name == last) continue;
        last = name;
        ++fields;
        const SettingInfo* const info = settingInfo(name);
        CHECK_MSG(info && *info->help && *info->label && *info->group, "{}", name);
    }
    CHECK(fields == settingInfos().size());
}

VX_TEST("app.presets_can_be_recognized") {
    for (const Preset preset : {Preset::Low, Preset::Medium, Preset::High, Preset::Ultra}) {
        RenderSettings settings;
        settings.resolution = RenderResolution::MatchViewport; // not part of a preset
        apply(presetOf(RenderMode::Fast, preset), settings);
        CHECK(settings.resolution == RenderResolution::MatchViewport && matchingPreset(RenderMode::Fast, settings) == preset);
        ++settings.maxSteps;
        CHECK(!matchingPreset(RenderMode::Fast, settings));
    }
    CHECK(presetOf(RenderMode::Fast, Preset::Medium) == RenderSettings{});
}

VX_TEST("app.settings_can_be_set_by_text") {
    RenderSettings settings;
    const auto set = [&](std::string_view name, std::string_view value) {
        std::string problem;
        return setByText(settings, name, value, problem);
    };
    CHECK(set("render_scale", "50") && settings.renderScale == 50 && set("AoStrength", "0.25") && settings.aoStrength == 0.25f);
    CHECK(set("filterLight", "off") && !settings.filterLight && set("water shadows", "all lights") && settings.waterShadows == WaterShadows::All);
    CHECK(set("samples_per_pixel", "4") && settings.samplesPerPixel == 4);
    const RenderSettings before = settings;
    CHECK(!set("render_scale", "5") && !set("render_scale", "x") && !set("shadows", "maybe") && !set("samples_per_pixel", "3") && !set("no_such", "1") && !set("filterLight", "2"));
    CHECK(settings == before);
}

VX_TEST("app.the_render_scale_follows_the_time") {
    render::ResolutionScaler scaler;
    const render::ResolutionScaler::Limits limits{.targetMs = 16.0f, .lowest = 0.5f, .highest = 1.0f};
    float costAtFull = 10.0f; // ms
    const auto run = [&](int frames) {
        for (int i = 0; i < frames; ++i) {
            const float scale = scaler.scale(limits);
            scaler.add(double(costAtFull * scale * scale), scale, limits);
        }
        return scaler.scale(limits);
    };
    CHECK_NEAR(run(100), 1.0f, 1e-3f);
    costAtFull = 30.0f;
    CHECK_NEAR(run(1), 1.0f, 1e-3f); // a single slow frame is no reason
    const float after = run(1);
    CHECK_MSG(after < 0.75f && 30.0f * after * after <= 16.0f, "{}", after); // the second one is, and at once by as much as needed
    CHECK_NEAR(run(1000), after, 1e-3f); // it does not swing
    costAtFull = 100.0f;
    CHECK_NEAR(run(10), 0.5f, 1e-3f); // not lower than allowed
    costAtFull = 10.0f;
    CHECK(run(20) < 0.6f); // slowly
    CHECK_NEAR(run(2000), 1.0f, 1e-3f);
}

VX_TEST("quality.the_filter_takes_the_grain_away") { // design v4: J18
    withGpu([](gpu::Context& context) {
        Corner corner;
        Session session(context, kSmall);
        const std::vector<uint8_t> truth = session.image(corner.world, 256), noisy = session.image(corner.world, 1);
        session.settings.filterLight = true;
        const std::vector<uint8_t> clean = session.image(corner.world, 1);
        CHECK_MSG(meanDifference(clean, truth) < 0.55 * meanDifference(noisy, truth), "{} with the filter, {} without", meanDifference(clean, truth), meanDifference(noisy, truth));
        // It fades out when the picture stands still, so that it does not hide anything for long.
        CHECK(meanDifference(session.image(corner.world, 256), truth) < 0.01);
    });
}

VX_TEST("quality.every_frame_has_other_random_numbers") { // design v4 5.1
    withGpu([](gpu::Context& context) {
        Corner corner;
        Session session(context, kSmall);
        const std::vector<uint8_t> first = session.image(corner.world, 1);
        mustApply(corner.world, SetComponent{corner.mover, Transform{{0, 500, 0}, {1, 0, 0, 0}}}); // out of sight, but something changes
        session.frame(corner.world);
        CHECK(session.renderer().samples() == 1);
        const std::vector<uint8_t> second = session.shown();
        mustApply(corner.world, SetComponent{corner.mover, Transform{{0, 501, 0}, {1, 0, 0, 0}}});
        session.frame(corner.world);
        CHECK(session.renderer().samples() == 1 && meanDifference(second, session.shown()) > 0.2 && meanDifference(first, second) > 0.2);
    });
}

VX_TEST("quality.fewer_pixels_show_the_same") { // design v4 7.5
    withGpu([](gpu::Context& context) {
        Corner corner;
        Session session(context, {320, 180});
        const std::vector<uint8_t> truth = session.image(corner.world, 64);
        session.settings = fixedScale({}, 50);
        CHECK(meanDifference(session.image(corner.world, 1), truth) < 8.0);
        CHECK(session.renderer().renderSize() == glm::uvec2(160, 90));
        const double after8 = meanDifference(session.image(corner.world, 8), truth), after64 = meanDifference(session.image(corner.world, 64), truth);
        CHECK_MSG(after8 < 3.5 && after64 < 2.0, "{} after 8 frames, {} after 64", after8, after64);
        session.settings.upscaler = Upscaler::Simple;
        CHECK(meanDifference(session.image(corner.world, 1), truth) < 8.0);
        const render::Pick pick = session.pick(corner.world, {160, 90}); // in pixels of the picture
        CHECK(pick.hit);
        session.settings.renderScale = 100;
        CHECK(session.pick(corner.world, {160, 90}).cell == pick.cell);
    });
}

VX_TEST("quality.nothing_leaves_a_trail") { // design v4 13.2: gone within 0.25 s, which are 15 frames
    withGpu([](gpu::Context& context) {
        Corner corner;
        Session session(context, {320, 180});
        session.settings = fixedScale({}, 67);
        const auto after = [&](int frames) {
            for (int i = 0; i < frames; ++i) session.frame(corner.world);
            return session.shown();
        };
        const PointLight on = corner.world.registry().get<PointLight>(corner.world.find(corner.lamp));
        PointLight off = on;
        off.intensity = 0.0f;
        const std::vector<uint8_t> bright = session.image(corner.world, 32);
        mustApply(corner.world, SetComponent{corner.lamp, off});
        const std::vector<uint8_t> soon = after(15), dark = session.image(corner.world, 32);
        CHECK_MSG(meanDifference(soon, dark) < 0.1 * meanDifference(bright, dark) + 0.7, "{} of {}", meanDifference(soon, dark), meanDifference(bright, dark));

        // The same for something that goes away, and for a camera that turns.
        mustApply(corner.world, SetComponent{corner.mover, Transform{{0, 500, 0}, {1, 0, 0, 0}}});
        const std::vector<uint8_t> moved = after(15);
        CHECK(meanDifference(moved, session.image(corner.world, 32)) < 1.6);
        for (int i = 0; i < 10; ++i) {
            look(corner.world, {float(i), 0, 60}, float(i) * 0.02f);
            session.frame(corner.world);
        }
        const std::vector<uint8_t> turning = session.shown(), still = session.image(corner.world, 64);
        CHECK_MSG(meanDifference(turning, still) < 4.0, "{}", meanDifference(turning, still));
    });
}

VX_TEST("quality.each_setting_works_alone") { // design v4 13.2: no message, and the picture stays plausible
    withGpu([](gpu::Context& context) {
        Corner corner;
        Session session(context, {96, 54});
        for (const RenderMode mode : {RenderMode::Fast, RenderMode::PathTraced})
            for (const auto& [name, value] : allValues()) {
                RenderSettings settings = fixedScale(defaultsOf(mode));
                std::string problem;
                CHECK_MSG(setByText(settings, name, value, problem), "{}", problem);
                session.settings = settings;
                const std::vector<uint8_t> image = session.image(corner.world, settings.samplesPerPixel);
                double brightness = 0.0;
                for (const uint8_t v : image) brightness += v;
                brightness /= double(image.size());
                CHECK_MSG(brightness > 60.0 && brightness < 230.0, "{} = {}: {}", name, value, brightness);
            }
    });
}

VX_TEST("quality.settings_work_together") { // likewise: random combinations, changed from one frame to the next
    withGpu([](gpu::Context& context) {
        Corner corner;
        Session session(context, {96, 54});
        const std::vector<std::pair<std::string, std::string>> all = allValues();
        std::mt19937 rng(4);
        for (int i = 0; i < 90; ++i) {
            if (i % 45 == 0) session.settings = fixedScale(defaultsOf(i == 0 ? RenderMode::Fast : RenderMode::PathTraced));
            for (int change = 0; change < 3; ++change) {
                const auto& [name, value] = all[rng() % all.size()];
                std::string problem;
                if (name != "samplesPerPixel") setByText(session.settings, name, value, problem);
            }
            session.renderer().apply(session.settings);
            look(corner.world, {float(i % 7), 0, 60}, 0.0f);
            session.frame(corner.world);
        }
        const uint32_t before = context.liveAllocations();
        session.settings = fixedScale({});
        const std::vector<uint8_t> image = session.image(corner.world, 4);
        const uint32_t with = context.liveAllocations();
        session.settings.filterLight = false;
        session.image(corner.world, 1);
        CHECK_MSG(context.liveAllocations() < with, "{} {} {}", before, with, context.liveAllocations()); // what is off takes no memory
        session.settings.filterLight = true;
        CHECK(session.image(corner.world, 4) == image); // nothing is left of what was before
    });
}

VX_TEST("golden.presets") { // what most users see
    for (const auto& [mode, prefix] : {std::pair{RenderMode::Fast, "preset_fast"}, std::pair{RenderMode::PathTraced, "preset_path_traced"}})
        for (const Preset preset : {Preset::Low, Preset::Medium, Preset::High, Preset::Ultra}) {
            const RenderSettings settings = fixedScale(presetOf(mode, preset), presetOf(mode, preset).lowestScale);
            const std::string name = std::format("{}_{}.png", prefix, kPresetNames[std::size_t(preset)]);
            checkGolden(app::SceneKind::Glass, name.c_str(), {.extent = app::kGoldenExtent, .samples = 4, .settings = settings});
        }
}
