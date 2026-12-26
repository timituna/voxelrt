// Graphics settings (design v2 3): the file, command-line overrides and damaged input.
#include "test.h"

#include "app/settings_control.h"
#include "core/settings_info.h"
#include "io/files.h"
#include "io/settings_file.h"
#include "temp_dir.h"

using namespace vx;

namespace {

app::Options flags(std::initializer_list<const char*> list) {
    std::vector<const char*> argv{"voxel-app"};
    argv.insert(argv.end(), list);
    return app::parseOptions(static_cast<int>(argv.size()), argv.data());
}

const GraphicsSettings kChanged{RenderMode::Fast, {.resolution = RenderResolution::MatchViewport, .samplesPerPixel = 4, .reflections = true, .maxSteps = 300}, {.bounces = 5}, {false}, {.width = 640, .samples = 9, .render = {.maxLights = 7}}, {{"Mine", RenderMode::Fast, {.maxLights = 3}}}};

} // namespace

VX_TEST("app.settings_survive_a_restart") {
    const vxtest::TempDir dir;
    const auto file = dir.path() / "settings.json";
    CHECK(io::loadSettings(file) == GraphicsSettings{}); // no file yet
    {
        app::SettingsControl settings(file, {});
        settings.change(kChanged);
        CHECK(settings.current() == kChanged);
        settings.saveIfChanged();
    }
    CHECK(io::loadSettings(file) == kChanged);
    CHECK(app::SettingsControl(file, {}).current() == kChanged);
}

VX_TEST("app.settings_flags_override_but_are_not_saved") {
    const vxtest::TempDir dir;
    const auto file = dir.path() / "settings.json";
    io::saveSettings(file, kChanged);
    app::SettingsControl settings(file, flags({"--size", "640x360", "--vsync", "on"}));
    CHECK(settings.current().display.vsync && settings.current().render().reflections);
    CHECK(settings.customSize() == glm::uvec2(640, 360));

    GraphicsSettings wanted = settings.current();
    wanted.render().maxSteps = 100; // the user changes one thing: only that is saved
    settings.change(wanted);
    settings.saveIfChanged();
    GraphicsSettings expected = kChanged;
    expected.render().maxSteps = 100;
    CHECK(io::loadSettings(file) == expected);

    CHECK(app::SettingsControl(file, flags({"--size", "1080p"})).current().render().resolution == RenderResolution::R1080p);
    CHECK(!app::headlessSettings({}).reflections && app::headlessSettings(flags({"--reflections"})).reflections);
}

VX_TEST("app.settings_of_earlier_versions") { // version 1 had one mode without a name
    const vxtest::TempDir dir;
    const auto file = dir.path() / "settings.json";
    io::replaceFile(file, R"({"version": 1, "render": {"resolution": "720p", "samplesPerPixel": 2, "shadows": "Off"}, "display": {"vsync": false}})");
    const GraphicsSettings read = io::loadSettings(file);
    RenderSettings expected;
    expected.resolution = RenderResolution::R720p;
    expected.samplesPerPixel = 2;
    expected.shadows = Shadows::Off;
    CHECK(read.mode == RenderMode::Fast && read.fast == expected && !read.display.vsync);
}

VX_TEST("app.presets_can_be_shared") {
    const vxtest::TempDir dir;
    const auto file = dir.path() / "mine.json";
    io::savePreset(file, kChanged.presets[0]);
    CHECK(io::loadPreset(file) == kChanged.presets[0]);
    for (const char* text : {"", "{}", "[1]", "{\"version\": 2}"}) {
        io::replaceFile(file, text);
        bool refused = false;
        try {
            io::loadPreset(file);
        } catch (const std::runtime_error&) {
            refused = true;
        }
        CHECK_MSG(refused, "{}", text);
    }
}

VX_TEST("app.flags_for_settings_and_the_camera") {
    const app::Options options = flags({"--headless", "a.png", "--preset", "low", "--set", "shadows=off", "--set", "ao_distance=20", "--camera", "1,2.5,-3,90,-20"});
    const RenderSettings settings = app::headlessSettings(options);
    CHECK(settings.shadows == Shadows::Off && settings.aoDistance == 20u && settings.maxSteps == presetOf(RenderMode::Fast, Preset::Low).maxSteps);
    CHECK(options.camera && options.camera->position == glm::vec3(1.0f, 2.5f, -3.0f));
    for (const std::initializer_list<const char*> wrong : {std::initializer_list<const char*>{"--set", "shadows"}, {"--set", "shadows=maybe"}, {"--set", "nothing=1"}, {"--preset", "best"},
                                                         {"--headless", "a.png", "--camera", "1,2,3"}, {"--headless", "a.png", "--camera", "1,2,3,4,91"}, {"--camera", "1,2,3,4,5"}}) {
        bool refused = false;
        try {
            flags(wrong);
        } catch (const std::invalid_argument&) {
            refused = true;
        }
        CHECK(refused);
    }
}

VX_TEST("app.damaged_settings_mean_defaults") {
    const vxtest::TempDir dir;
    const auto file = dir.path() / "settings.json";
    for (const char* text : {"", "{", "[]", "null", "{\"version\": 99}", "{\"version\": 1, \"render\": 5}", "\xff\xfe"}) {
        io::replaceFile(file, text);
        CHECK_MSG(io::loadSettings(file) == GraphicsSettings{}, "{}", text);
    }
    // A single bad value costs only itself.
    io::replaceFile(file, R"({"version": 1, "render": {"resolution": "8K", "reflections": true, "maxSteps": 1e9}, "display": {"vsync": "no"}})");
    const GraphicsSettings partial = io::loadSettings(file);
    CHECK(partial.render().resolution == RenderResolution::R1080p && partial.render().reflections && partial.display.vsync);
    CHECK(partial.render().maxSteps <= 4096);
}
