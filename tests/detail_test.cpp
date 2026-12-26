// Bump, roughness and glow images (design v4 11.1).
#include "images.h"
#include "render_stage.h"
#include "temp_dir.h"

#include "io/image_import.h"

#include <algorithm>
#include <cmath>
#include <fstream>

using namespace vx;
using namespace vxtest;

namespace {

constexpr Part kMiddle{{70, 35}, {90, 55}};

ImageAsset plain(Pixel color) {
    return pngImage(8, 8, [&](uint32_t, uint32_t) { return color; });
}
ImageAsset facing(glm::vec3 normal) { // as in a normal map: right, up, out of the wall
    return plain(Pixel(glm::normalize(normal) * 127.5f + 128.0f));
}

struct Wall : Stage { // seen from the front, lit from the side by the sun alone
    explicit Wall(glm::vec3 towardsSun = {1, 0, 1}) {
        darken();
        place(box({200, 100, 4}, materials[0]), {0, 0, -42});
        const glm::vec3 z = glm::normalize(towardsSun), x = glm::normalize(glm::cross(glm::vec3(0, 1, 0), z));
        mustApply(world, CreateEntity{sun, {Name{"Sun"}, Transform{{}, glm::quat_cast(glm::mat3(x, glm::cross(z, x), z))}, SunLight{glm::vec3(1.0f), 2.0f}}});
    }
    void shine(float intensity) { mustApply(world, SetComponent{sun, SunLight{glm::vec3(1.0f), intensity}}); }
    void set(const MaterialAsset& value) { Stage::set(materials[0], value); }
    Uuid sun = generateUuid();
};

} // namespace

VX_TEST("detail.bumps_turn_the_light") {
    withGpu([](gpu::Context& context) {
        for (const bool paths : {false, true}) {
            Session session(context, kSmall);
            if (paths) session.settings = pathTracedSettings();
            const MaterialAsset flat{.albedo = glm::vec3(0.5f), .roughness = 1.0f, .metallic = 0.0f};
            // How much light arrives follows from the angle between the normal and the sun.
            const auto check = [&](glm::vec3 sun, glm::vec3 normal, bool flip, glm::vec3 meant) {
                Wall wall(sun);
                MaterialAsset bumpy = flat;
                bumpy.bumps[std::size_t(Side::Top)] = addImage(wall.world, facing(normal));
                bumpy.flipBumps = flip;
                wall.set(bumpy);
                const double seen = mean(session.image(wall.world, 4), kMiddle)[0];
                wall.set(flat);
                wall.shine(2.0f * glm::dot(glm::normalize(sun), glm::normalize(meant)) / glm::dot(glm::normalize(sun), glm::vec3(0, 0, 1)));
                const double expected = mean(session.image(wall.world, 4), kMiddle)[0];
                CHECK_MSG(std::abs(seen - expected) < 3.0, "{} instead of {} (paths: {})", seen, expected, paths);
            };
            check({1, 0, 1}, {0, 0, 1}, false, {0, 0, 1});
            check({1, 0, 1}, {0.5f, 0, 0.866f}, false, {0.5f, 0, 0.866f});
            check({1, 0, 1}, {-0.5f, 0, 0.866f}, false, {-0.5f, 0, 0.866f});
            check({0, 1, 1}, {0, 0.5f, 0.866f}, false, {0, 0.5f, 0.866f}); // green is up
            check({0, 1, 1}, {0, 0.5f, 0.866f}, true, {0, -0.5f, 0.866f}); // or down
        }
    });
}

VX_TEST("detail.bumps_turn_with_their_group") {
    withGpu([](gpu::Context& context) {
        // The top of a box that lies on its back is where the front of the wall was: up on the image is up in the picture.
        Session session(context, kSmall);
        Wall wall({0, 1, 1});
        MaterialAsset bumpy{.albedo = glm::vec3(0.5f), .roughness = 1.0f};
        bumpy.bumps[std::size_t(Side::Top)] = addImage(wall.world, facing({0, 0.5f, 0.866f}));
        wall.set(bumpy);
        const double upright = mean(session.image(wall.world, 4), kMiddle)[0];
        for (const Uuid id : std::vector(wall.world.sceneEntities()))
            if (wall.world.registry().try_get<GroupRef>(wall.world.find(id))) mustApply(wall.world, DestroyEntity{id});
        const std::unique_ptr<World> play = [&] {
            const Uuid group = wall.place(wall.box({200, 4, 100}, wall.materials[0]), {0, 0, -42});
            updateDerived(wall.world);
            std::unique_ptr<World> copy = wall.world.playCopy();
            mustApply(*copy, SetComponent{group, Transform{{0, 0, -42}, glm::angleAxis(glm::radians(90.0f), glm::vec3(1, 0, 0))}});
            return copy;
        }();
        const double lying = mean(session.image(*play, 4), kMiddle)[0];
        CHECK_MSG(std::abs(upright - lying) < 1.5, "{} and {}", upright, lying);
    });
}

VX_TEST("detail.roughness_images_make_places_shiny") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        session.settings = classicReflections();
        Wall wall({0.3f, 0, 1});
        // The numbers of the image are taken as they are, not as a colour: 128 of 255 is about a half.
        const Uuid half = addImage(wall.world, plain(Pixel(128)));
        MaterialAsset metal{.albedo = glm::vec3(0.9f), .roughness = 0.8f, .metallic = 1.0f};
        metal.roughnessImages[std::size_t(Side::Top)] = half;
        wall.set(metal);
        const std::vector<uint8_t> withImage = session.image(wall.world, 4);
        wall.set({.albedo = glm::vec3(0.9f), .roughness = 0.8f * 128.0f / 255.0f, .metallic = 1.0f});
        const std::vector<uint8_t> asSetting = session.image(wall.world, 4);
        CHECK_MSG(largestDifference(withImage, asSetting) < 1.0, "{}", largestDifference(withImage, asSetting));
        // The same image can also be a colour.
        metal.images[std::size_t(Side::Top)] = half;
        wall.set(metal);
        const double both = mean(session.image(wall.world, 4), kMiddle)[0];
        const float light = std::pow((128.0f / 255.0f + 0.055f) / 1.055f, 2.4f);
        wall.set({.albedo = glm::vec3(0.9f * light), .roughness = 0.8f * 128.0f / 255.0f, .metallic = 1.0f});
        const double expected = mean(session.image(wall.world, 4), kMiddle)[0];
        CHECK_MSG(std::abs(both - expected) < 1.0, "{} instead of {}", both, expected);
        // And each kind of image can be switched off.
        session.settings.roughnessImages = session.settings.colourImages = false;
        wall.set(metal);
        const std::vector<uint8_t> off = session.image(wall.world, 4);
        wall.set({.albedo = glm::vec3(0.9f), .roughness = 0.8f, .metallic = 1.0f});
        CHECK(largestDifference(off, session.image(wall.world, 4)) == 0.0);
    });
}

VX_TEST("detail.bumps_seen_from_afar_look_rough") {
    withGpu([](gpu::Context& context) {
        Session session(context, kSmall);
        // Grooves that are much smaller than a pixel: a mirror with them has a wide highlight, as one that is rough.
        Wall wall({0, 0, 1});
        const Uuid grooves = addImage(wall.world, pngImage(64, 64, [](uint32_t x, uint32_t) { return Pixel(glm::normalize(glm::vec3(x % 2 ? 0.3f : -0.3f, 0.0f, 1.0f)) * 127.5f + 128.0f); }));
        MaterialAsset metal{.albedo = glm::vec3(0.9f), .roughness = 0.1f, .metallic = 1.0f, .imageSize = 1.0f, .filter = TextureFilter::Smooth};
        const Part beside{{20, 40}, {40, 50}};
        wall.set(metal);
        const double smooth = mean(session.image(wall.world, 4), beside)[0];
        metal.bumps[std::size_t(Side::Top)] = grooves;
        wall.set(metal);
        const double grooved = mean(session.image(wall.world, 4), beside)[0];
        CHECK_MSG(smooth < 5.0 && grooved > 20.0, "{} and {}", smooth, grooved);
    });
}

VX_TEST("detail.glow_images_light_the_scene") {
    withGpu([](gpu::Context& context) {
        // A dark block with a quarter of each side glowing lights the floor as one that glows everywhere, a quarter as strongly.
        const auto floor = [&](bool image) {
            Stage stage;
            stage.darken();
            stage.set(stage.materials[0], {.albedo = glm::vec3(0.7f), .roughness = 1.0f});
            MaterialAsset lamp{.albedo = glm::vec3(image ? 0.05f : 1.0f), .roughness = 1.0f, .emission = image ? 24.0f : 6.0f, .imageSize = 2.0f};
            if (!image) lamp.albedo = {1.0f, 0.5f, 0.0f};
            if (image) {
                const uint8_t half = 188; // half as much light as 255
                lamp.glowImages[std::size_t(Side::Top)] = addImage(stage.world, pngImage(16, 16, [&](uint32_t x, uint32_t y) { return x < 8 && y < 8 ? Pixel(255, half, 0) : Pixel(0); }));
            }
            lamp.lightsSurroundings = true;
            stage.set(stage.materials[1], lamp);
            stage.place(stage.box({120, 4, 60}, stage.materials[0]), {0, -22, 0});
            stage.place(stage.box({8, 8, 8}, stage.materials[1]), {0, 0, 0});
            CaptureSettings settings;
            settings.width = kSmall.width;
            settings.height = kSmall.height;
            settings.samples = 128;
            const std::vector<uint32_t> picture = capture(context, stage.world, settings);
            const auto* bytes = reinterpret_cast<const uint8_t*>(picture.data());
            return mean({bytes, bytes + picture.size() * 4}, {{40, 62}, {120, 70}});
        };
        const auto wanted = floor(false), seen = floor(true);
        for (std::size_t c = 0; c < 3; ++c) CHECK_MSG(std::abs(wanted[c] - seen[c]) < 4.0, "{}: {} instead of {}", c, seen[c], wanted[c]);
        CHECK_MSG(wanted[0] > 60.0, "{}", wanted[0]);
    });
}

VX_TEST("detail.importing_sets_what_the_image_needs") {
    const TempDir dir;
    World world;
    UndoStack history;
    const Uuid material = world.materialId(addMaterial(world, "wall"));
    const auto file = [&](const char* name, uint8_t shade) {
        const ImageAsset image = plain(Pixel(shade));
        const std::filesystem::path path = dir.path() / name;
        std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(image.file->data()), std::streamsize(image.file->size()));
        return path;
    };
    const WorldState before = capture(world);
    const auto import = [&](const std::filesystem::path& path, ImageKind kind) {
        CHECK(history.perform(world, {"Edit", io::importImage(path, world, material, Side::North, kind), 0, true}).empty());
        return *world.assets().materials.get(material);
    };
    CHECK(import(file("rough.png", 50), ImageKind::Roughness).roughness == 1.0f);
    CHECK(import(file("glow.png", 60), ImageKind::Glow).emission > 0.0f);
    MaterialAsset now = import(file("bumps.png", 70), ImageKind::Bumps);
    CHECK(world.assets().images.count() == 3 && !imageOn(now, Side::East, ImageKind::Bumps).isNull() && imageOn(now, Side::East).isNull());
    // An image that is not used any more goes with the last one that had it.
    now.bumps = {};
    CHECK(history.perform(world, {"Edit", {SetMaterial{material, now}}}).empty());
    CHECK(world.assets().images.count() == 2);
    history.undo(world);
    CHECK(world.assets().images.count() == 3);
    while (history.canUndo()) history.undo(world);
    CHECK(capture(world) == before);
}
