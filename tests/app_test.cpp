// Things around the renderer that need no GPU: options, device choice, extract, image comparison.
#include "test.h"

#include "app/options.h"
#include "app/scenes.h"
#include "core/systems.h"
#include "core/voxel_ops.h"
#include "gpu/device_choice.h"
#include "io/image_io.h"
#include "render/extract.h"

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
    propagateTransforms(world);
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
    const Uuid model = entityNamed(world, "Model"), sun = entityNamed(world, "Sun"), camera = entityNamed(world, "Camera");
    CHECK(extractNow(world).hasCamera && extractNow(world).instances.size() == 1);
    CHECK(extractNow(world).scene.sunIntensity > 0.0f && extractNow(world).scene.pointLightCount == 2);

    for (const Uuid id : {model, sun, camera}) apply(world, SetComponent{id, Disabled{}});
    const render::SceneView off = extractNow(world);
    CHECK(!off.hasCamera && off.instances.empty());
    CHECK(off.scene.sunIntensity == 0.0f);
    CHECK(renderedSun(world) == entt::null);

    // Two suns: the enabled one that comes first in the scene is used.
    const Uuid second = generateUuid();
    apply(world, CreateEntity{second, {Name{"Sun 2"}, Transform{}, SunLight{{1, 1, 1}, 7.0f}, Hierarchy{{}, 1000}}});
    CHECK(extractNow(world).scene.sunIntensity == 7.0f);
    apply(world, RemoveComponent{sun, componentIndex<Disabled>()});
    CHECK(extractNow(world).scene.sunIntensity != 7.0f);
}

VX_TEST("app.extract_takes_the_nearest_point_lights") {
    World world;
    apply(world, CreateEntity{generateUuid(), {Name{"Camera"}, Transform{}, Camera{}, ActiveCamera{}}});
    for (int i = 0; i < 7; ++i) // farthest first
        apply(world, CreateEntity{generateUuid(), {Name{"Light"}, Transform{{0, 0, float(70 - 10 * i)}, {1, 0, 0, 0}}, PointLight{}}});
    const render::SceneView view = extractNow(world);
    CHECK(view.scene.pointLightCount == gpu::kMaxPointLights);
    for (uint32_t i = 0; i < gpu::kMaxPointLights; ++i) CHECK(view.pointLights[i].position.z == 10.0f * float(i + 1));
}

VX_TEST("app.extract_takes_the_nearest_models") { // at most 32 at once; the UI says how many are left out
    World world;
    const Uuid model = generateUuid();
    apply(world, CreateModel{model, "m", encodeModel(makeVoxelModel({4, 4, 4}))});
    apply(world, CreateEntity{generateUuid(), {Name{"Camera"}, Transform{}, Camera{}, ActiveCamera{}}});
    for (int i = 40; i-- > 0;)
        apply(world, CreateEntity{generateUuid(), {Name{"M"}, Transform{{float(100 * i), 0, 0}, {1, 0, 0, 0}}, VoxelModelRef{model}}});
    const render::SceneView view = extractNow(world);
    CHECK(view.models.size() == 1 && view.instances.size() == gpu::kMaxModels && view.instancesLeftOut == 40 - gpu::kMaxModels);
    for (const render::InstanceView& instance : view.instances) CHECK(instance.origin.x < 100.0f * float(gpu::kMaxModels));
}

VX_TEST("app.models_never_rotate") { // design v2 4.1
    World world;
    const Uuid model = generateUuid(), parent = generateUuid();
    VoxelModel voxels = makeVoxelModel({8, 8, 8});
    voxels.pivot = {4, 0, 4};
    apply(world, CreateModel{model, "m", encodeModel(voxels)});
    const glm::quat quarterTurn = glm::angleAxis(glm::radians(90.0f), glm::vec3(0, 1, 0));
    apply(world, CreateEntity{parent, {Name{"P"}, Transform{{3, 0, 0}, quarterTurn}}});
    apply(world, CreateEntity{generateUuid(), {Name{"M"}, Hierarchy{parent, 0}, Transform{{10, 2, 0}, quarterTurn}, VoxelModelRef{model}}});
    const render::SceneView view = extractNow(world);
    CHECK(view.instances.size() == 1);
    const glm::vec3 expected(3 - 4, 2 - 0, -10 - 4); // the position turns with the parent, the cells do not
    CHECK(glm::distance(view.instances[0].origin, expected) < 1e-4f);
}

VX_TEST("app.default_scene_is_the_full_volume") { // F1: a 512^3 model
    World world;
    app::buildScene(world, app::SceneKind::Default);
    const render::SceneView view = extractNow(world);
    CHECK(view.hasCamera && view.models.size() == 1 && view.models[0].dims == glm::uvec3(512));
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
