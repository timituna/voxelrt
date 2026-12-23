// Things around the renderer that need no GPU: options, device choice, extract, image comparison.
#include "test.h"
#include "world_state.h"

#include "app/options.h"
#include "app/scenes.h"
#include "core/systems.h"
#include "core/voxel_ops.h"
#include "gpu/device_choice.h"
#include "io/image_io.h"
#include "render/extract.h"

#include <algorithm>
#include <filesystem>
#include <initializer_list>

using namespace vx;

namespace {

app::Options parse(std::initializer_list<const char*> flags) {
    std::vector<const char*> argv{"voxel-app"};
    argv.insert(argv.end(), flags);
    return app::parseOptions(static_cast<int>(argv.size()), argv.data());
}

template <class Exception, class F> bool throws(F&& f) {
    try {
        f();
    } catch (const Exception&) {
        return true;
    }
    return false;
}

gpu::DeviceReport device(const char* name, VkPhysicalDeviceType type, bool suitable = true) {
    gpu::DeviceReport report;
    report.name = name;
    report.type = type;
    report.queueFamily = 0;
    report.requirements = {{"Vulkan 1.3", suitable}};
    return report;
}

Uuid entityNamed(const World& world, std::string_view name) {
    for (const auto [entity, id, n] : world.registry().view<const PersistentId, const Name>().each())
        if (n.value == name) return id.value;
    vxtest::failAt(__FILE__, __LINE__, "no such entity");
}

void apply(World& world, const Command& command) {
    const ApplyResult result = world.apply(command);
    CHECK_MSG(result.ok, "{}", result.error);
}

render::SceneView extractNow(World& world) {
    updateDerived(world);
    return render::extract(world);
}

} // namespace

VX_TEST("app.options") {
    CHECK(parse({}).mode == app::Mode::Windowed);
    CHECK(!parse({}).size && !parse({}).matchViewport);
    CHECK(*parse({"--size", "1080p"}).size == glm::uvec2(1920, 1080));
    CHECK(*parse({"--size", "640x360"}).size == glm::uvec2(640, 360));
    CHECK(parse({"--size", "viewport"}).matchViewport);
    CHECK(parse({"--headless", "a.png"}).mode == app::Mode::Headless);
    CHECK(parse({"--headless", "a.png"}).headlessOutput == "a.png");
    CHECK(parse({"--validation", "gpu"}).validation == gpu::Validation::GpuAssisted);
    CHECK(parse({"--device", "4080"}).device == "4080");
    CHECK(!parse({}).vsync && parse({"--vsync", "off"}).vsync == false && parse({"--reflections"}).reflections == true);
    for (const auto& bad : {std::initializer_list<const char*>{"--what"}, {"--size"}, {"--size", "12"}, {"--size", "0x10"},
                            {"--size", "99999x10"}, {"--samples", "-1"}, {"--validation", "yes"}, {"--headless"}})
        CHECK(throws<std::invalid_argument>([&] { parse(bad); }));
}

VX_TEST("app.device_choice") {
    const auto cpu = device("llvmpipe", VK_PHYSICAL_DEVICE_TYPE_CPU);
    const auto integrated = device("Intel Iris", VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU);
    const auto discrete = device("NVIDIA GeForce RTX 4080", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU);
    const auto old = device("Old Radeon", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, false);

    CHECK(gpu::chooseDevice({cpu, integrated, discrete}, "").index == 2);
    CHECK(gpu::chooseDevice({cpu, integrated, discrete}, "").warning.empty());
    CHECK(gpu::chooseDevice({cpu, integrated, old}, "").index == 1); // unsuitable devices do not count
    CHECK(!gpu::chooseDevice({cpu, integrated, old}, "").warning.empty());
    CHECK(gpu::chooseDevice({cpu}, "").index == 0); // only lavapipe: run, but warn
    CHECK(!gpu::chooseDevice({cpu}, "").warning.empty());
    CHECK(gpu::chooseDevice({cpu, integrated, discrete}, "0").index == 0);
    CHECK(gpu::chooseDevice({cpu, integrated, discrete}, "iris").index == 1);
    CHECK(throws<gpu::Error>([&] { gpu::chooseDevice({}, ""); }));
    CHECK(throws<gpu::Error>([&] { gpu::chooseDevice({old}, ""); }));
    CHECK(throws<gpu::Error>([&] { gpu::chooseDevice({cpu, old}, "radeon"); }));
    CHECK(throws<gpu::Error>([&] { gpu::chooseDevice({cpu}, "nvidia"); }));
    CHECK(throws<gpu::Error>([&] { gpu::chooseDevice({cpu}, "7"); }));
}

VX_TEST("app.extract_respects_disabled_and_scene_order") {
    World world;
    app::buildScene(world, app::SceneKind::Test);
    const Uuid rig = entityNamed(world, "Rig"), sun = entityNamed(world, "Sun"), camera = entityNamed(world, "Camera");
    CHECK(extractNow(world).hasCamera && extractNow(world).instances.size() == 1);
    CHECK(extractNow(world).scene.sunIntensity > 0.0f && extractNow(world).lights.size() == 2);

    for (const Uuid id : {rig, sun, camera}) apply(world, SetComponent{id, Disabled{}});
    const render::SceneView off = extractNow(world);
    CHECK(!off.hasCamera && off.instances.empty());
    CHECK(off.scene.sunIntensity == 0.0f);
    CHECK(renderedSun(world) == entt::null);

    // Two suns: the enabled one that comes first in the scene is used.
    const Uuid second = generateUuid();
    apply(world, CreateEntity{second, {Name{"Sun 2"}, Transform{}, SunLight{{1, 1, 1}, 7.0f}}});
    CHECK(extractNow(world).scene.sunIntensity == 7.0f);
    apply(world, RemoveComponent{sun, componentIndex<Disabled>()});
    CHECK(extractNow(world).scene.sunIntensity != 7.0f);
}

VX_TEST("app.extract_puts_important_and_near_lights_first") { // the renderer uses as many as the settings say
    World world;
    apply(world, CreateEntity{generateUuid(), {Name{"Camera"}, Transform{}, Camera{}, ActiveCamera{}}});
    for (int i = 0; i < 7; ++i) // farthest first
        apply(world, CreateEntity{generateUuid(), {Name{"Light"}, Transform{{0, 0, float(70 - 10 * i)}, {1, 0, 0, 0}}, PointLight{}}});
    const render::SceneView view = extractNow(world);
    CHECK(view.lights.size() == 7);
    for (std::size_t i = 0; i < 7; ++i) CHECK(view.lights[i].position.z == 10.0f * float(i + 1));

    // A lighthouse far away, turned towards +x.
    const Transform far{{0, 0, 900}, glm::angleAxis(glm::radians(-90.0f), glm::vec3(0, 1, 0))};
    apply(world, CreateEntity{generateUuid(), {Name{"Lamp"}, far, SpotLight{.intensity = 5.0f, .range = 2000.0f, .important = true}}});
    const std::vector<gpu::Light> lights = extractNow(world).lights;
    CHECK(lights.size() == 8 && lights[0].position.z == 900.0f && glm::distance(lights[0].direction, glm::vec3(1, 0, 0)) < 1e-6f);
    const auto cone = [&](float degrees) { return std::clamp(std::cos(glm::radians(degrees)) * lights[0].coneScale + lights[0].coneOffset, 0.0f, 1.0f); };
    CHECK(cone(19.9f) == 1.0f && cone(30.1f) == 0.0f && cone(25.0f) > 0.3f && cone(25.0f) < 0.7f);
}

VX_TEST("app.hiding_a_group_hides_everything_in_it") {
    World world;
    const Uuid bottom = vxtest::addDefinition(world, vxtest::solidBox({4, 4, 4}), "bottom");
    const Uuid middle = vxtest::addDefinition(world, {}, "middle"); // without voxels of its own
    const Uuid inner = vxtest::addGroup(world, bottom, {}, middle);
    vxtest::addEntity(world, "lamp", {Transform{}, PointLight{}}, middle);
    vxtest::addEntity(world, "sun", {Transform{}, SunLight{}}, middle);
    const Uuid top = vxtest::addGroup(world, middle);
    const auto counts = [&] {
        const render::SceneView view = extractNow(world);
        return std::array{view.instances.size(), view.lights.size(), std::size_t(view.scene.sunIntensity > 0.0f)};
    };
    CHECK((counts() == std::array<std::size_t, 3>{1, 1, 1}));
    apply(world, SetComponent{top, Disabled{}});
    CHECK((counts() == std::array<std::size_t, 3>{0, 0, 0}));
    apply(world, RemoveComponent{top, componentIndex<Disabled>()});
    apply(world, SetComponent{inner, Disabled{}, middle});
    CHECK((counts() == std::array<std::size_t, 3>{0, 1, 1}));
    apply(world, RemoveComponent{inner, componentIndex<Disabled>(), middle});
    CHECK((counts() == std::array<std::size_t, 3>{1, 1, 1}));
}

VX_TEST("app.extract_takes_the_nearest_groups") { // the UI says how many are left out
    World world;
    const Uuid definition = vxtest::addDefinition(world, vxtest::solidBox({4, 4, 4}));
    apply(world, CreateEntity{generateUuid(), {Name{"Camera"}, Transform{}, Camera{}, ActiveCamera{}}});
    constexpr int kExtra = 9;
    for (int i = int(gpu::kMaxInstances) + kExtra; i-- > 0;) vxtest::addGroup(world, definition, {i - 2000, 0, 0});
    const render::SceneView view = extractNow(world);
    CHECK(view.volumes.size() == 1 && view.instances.size() == gpu::kMaxInstances && view.instancesLeftOut == kExtra);
    for (const render::InstanceView& instance : view.instances) CHECK(instance.worldFromLocal[3].x < float(gpu::kMaxInstances) - 2000.0f);
}

VX_TEST("app.priorities_follow_the_scene_panel_and_the_open_group") { // they decide which voxel of a cell is seen
    World world;
    const Uuid definition = vxtest::addDefinition(world, vxtest::solidBox({4, 4, 4}));
    vxtest::setVoxels(world, {}, {{0, 0, 0, 1}});
    std::vector<Uuid> groups;
    for (int i = 0; i < 5; ++i) groups.push_back(vxtest::addGroup(world, definition));
    updateDerived(world);
    const auto byPriority = [&](const render::ViewOptions& options) {
        render::SceneView view = render::extract(world, options);
        std::ranges::sort(view.instances, {}, &render::InstanceView::priority);
        return view.instances;
    };
    std::vector<render::InstanceView> instances = byPriority({});
    CHECK(instances.size() == 6 && instances[0].entity == kLooseVoxels);
    for (std::size_t i = 0; i < 5; ++i) CHECK(instances[i + 1].entity == groups[i] && instances[i + 1].flags == 0);
    for (const Uuid open : groups) {
        instances = byPriority({.openGroup = open});
        CHECK(instances.size() == 6 && instances.back().entity == open);
        for (const render::InstanceView& instance : instances) CHECK((instance.flags == gpu::kDimmed) == (instance.entity != open));
    }
    VoxelVolume floating = vxtest::solidBox({1, 1, 1});
    instances = byPriority({.openGroup = groups[1], .selection = &floating, .selectionOrigin = {7, 8, 9}});
    CHECK(instances.size() == 7 && instances.back().entity.isNull() && instances.back().flags == gpu::kHighlighted);
    CHECK(glm::vec3(instances.back().worldFromLocal[3]) == glm::vec3(7, 8, 9) && instances.back().isOnGrid);
}

VX_TEST("app.default_scene_is_512_voxels_wide") { // F1
    World world;
    app::buildScene(world, app::SceneKind::Default);
    CHECK(extractNow(world).hasCamera);
    const std::optional<CellBox> box = solidBounds(world.looseVoxels()); // the terrain belongs to no group
    CHECK(box && box->size().x == 512 && box->size().z == 512);
}

VX_TEST("app.image_round_trip_and_compare") {
    io::ImageRgba8 image{5, 3, std::vector<uint8_t>(5 * 3 * 4)};
    for (std::size_t i = 0; i < image.pixels.size(); ++i) image.pixels[i] = i % 4 == 3 ? 255 : uint8_t(i * 3);
    const std::filesystem::path path = std::filesystem::temp_directory_path() / (toString(generateUuid()) + ".png");
    io::writePng(path, image);
    io::ImageRgba8 copy = io::readPng(path);
    std::filesystem::remove(path);
    CHECK(copy.width == 5 && copy.height == 3 && copy.pixels == image.pixels);
    CHECK(io::compare(image, copy).largest == 0 && io::isWithinGoldenTolerance(io::compare(image, copy)));

    copy.pixels[4] = uint8_t(copy.pixels[4] + 100); // one pixel of 15 is far more than the tolerance
    CHECK(io::compare(image, copy).largest == 100 && !io::isWithinGoldenTolerance(io::compare(image, copy)));
    CHECK(throws<std::runtime_error>([&] { io::compare(image, {1, 1, {0, 0, 0, 0}}); }));
    CHECK(throws<std::runtime_error>([&] { io::readPng("/does/not/exist.png"); }));
}
