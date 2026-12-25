// Graphics settings (design v2 3): the file, command-line overrides and damaged input.
#include "test.h"

#include "app/settings_control.h"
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

const GraphicsSettings kChanged{{.resolution = RenderResolution::MatchViewport, .samplesPerPixel = 4, .reflections = true, .maxSteps = 300}, {false}};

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
    CHECK(settings.current().display.vsync && settings.current().render.reflections);
    CHECK(settings.customSize() == glm::uvec2(640, 360));

    GraphicsSettings wanted = settings.current();
    wanted.render.maxSteps = 100; // the user changes one thing: only that is saved
    settings.change(wanted);
    settings.saveIfChanged();
    GraphicsSettings expected = kChanged;
    expected.render.maxSteps = 100;
    CHECK(io::loadSettings(file) == expected);

    CHECK(app::SettingsControl(file, flags({"--size", "1080p"})).current().render.resolution == RenderResolution::R1080p);
    CHECK(!app::headlessSettings({}).reflections && app::headlessSettings(flags({"--reflections"})).reflections);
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
    CHECK(partial.render.resolution == RenderResolution::R720p && partial.render.reflections && partial.display.vsync);
    CHECK(partial.render.maxSteps <= 4096);
}
