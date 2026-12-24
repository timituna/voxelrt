// Images on materials and samples per pixel (design v3 6), as they are seen.
#include "images.h"
#include "render_stage.h"

#include "core/play_info.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <numbers>

#if VX_HAS_EDITOR
#include "editor/actions.h"
#endif

using namespace vxtest;

namespace {

constexpr VkExtent2D kSquare{96, 96};

struct Look { // from where a side is seen, and what is up on the image then
    Side side;
    glm::vec3 from, up;
};
constexpr Look kLooks[] = {{Side::East, {1, 0, 0}, {0, 1, 0}},   {Side::West, {-1, 0, 0}, {0, 1, 0}},  {Side::Top, {0, 1, 0}, {0, 0, -1}},
                           {Side::Bottom, {0, -1, 0}, {0, 0, -1}}, {Side::South, {0, 0, 1}, {0, 1, 0}}, {Side::North, {0, 0, -1}, {0, 1, 0}}};

glm::quat turned(glm::vec3 axis, float degrees) {
    return glm::angleAxis(glm::radians(degrees), glm::normalize(axis));
}
glm::quat lookingAlong(glm::vec3 forward, glm::vec3 up) {
    return glm::normalize(glm::quat_cast(glm::mat3(glm::cross(forward, up), up, -forward)));
}
Pixel pure(const uint8_t* p) { // the tone mapping makes strong colours paler
    const int half = std::max({p[0], p[1], p[2]}) * 7 / 10;
    return Pixel(p[0] > half ? 255 : 0, p[1] > half ? 255 : 0, p[2] > half ? 255 : 0);
}
int differentPixels(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int tolerance) {
    CHECK(a.size() == b.size());
    int count = 0;
    for (std::size_t i = 0; i < a.size(); i += 4)
        count += std::abs(a[i] - b[i]) > tolerance || std::abs(a[i + 1] - b[i + 1]) > tolerance || std::abs(a[i + 2] - b[i + 2]) > tolerance;
    return count;
}

// Nothing lights the scene but the materials themselves, so an image is seen with its own colours.
MaterialAsset glowing() {
    return {.albedo = glm::vec3(1.0f), .roughness = 1.0f, .emission = 1.0f, .imageSize = 16.0f};
}

struct ImageStage : Stage {
    ImageStage() {
        darken();
        for (const auto [entity, id] : world.registry().view<const PersistentId, const ActiveCamera>().each()) cameraId = id.value;
    }
    void look(World& in, glm::vec3 position, const glm::quat& rotation, float fovY = glm::radians(20.0f)) {
        mustApply(in, SetComponent{cameraId, Transform{position, rotation}});
        mustApply(in, SetComponent{cameraId, Camera{.fovY = fovY}});
    }
    Uuid cameraId;
};

} // namespace

// Every side has its own image: red in the upper left, green in the upper right, blue in the lower left, and in the lower
// right a colour that tells the sides apart.
VX_TEST("render.every_side_shows_its_image_the_right_way_up") {
    withGpu([](gpu::Context& context) {
        ImageStage stage;
        MaterialAsset six = glowing();
        six.layout = TextureLayout::SixSides;
        const auto mark = [](std::size_t side) { return Pixel((side + 1) & 1 ? 255 : 0, (side + 1) & 2 ? 255 : 0, (side + 1) & 4 ? 255 : 0); };
        for (std::size_t side = 0; side < kSides; ++side)
            six.images[side] = addImage(stage.world, pngImage(16, 16, [&](uint32_t x, uint32_t y) {
                return y < 8 ? (x < 8 ? Pixel(255, 0, 0) : Pixel(0, 255, 0)) : (x < 8 ? Pixel(0, 0, 255) : mark(side));
            }));
        const MaterialNumber material = addMaterial(stage.world, "six", six);
        const Uuid group = stage.place(addDefinition(stage.world, solidBox({16, 16, 16}, material)), {32, 48, -16}); // whole repetitions from the origin
        updateDerived(stage.world);
        const std::unique_ptr<World> play = stage.world.playCopy();

        Session session(context, kSquare);
        const auto check = [&](World& world, const glm::quat& rotation, glm::vec3 middle, std::vector<std::vector<uint8_t>>& pictures) {
            for (const Look& look : kLooks) {
                stage.look(world, middle + rotation * (look.from * 60.0f), glm::normalize(rotation * lookingAlong(-look.from, look.up)));
                pictures.push_back(session.image(world, 1));
                const auto at = [&](uint32_t x, uint32_t y) { return pure(&pictures.back()[(y * kSquare.width + x) * 4]); };
                const std::string side = std::format("side {}", int(look.side));
                CHECK_MSG(at(34, 34) == Pixel(255, 0, 0) && at(62, 34) == Pixel(0, 255, 0) && at(34, 62) == Pixel(0, 0, 255), "{}", side);
                CHECK_MSG(at(62, 62) == mark(std::size_t(look.side)), "{}: {} {} {}", side, at(62, 62).x, at(62, 62).y, at(62, 62).z);
            }
        };
        std::vector<std::vector<uint8_t>> still, moving;
        check(stage.world, glm::quat(1, 0, 0, 0), {40, 56, -8}, still);

        // The same group, turned and somewhere between the voxels of the world: the images go along.
        const glm::quat rotation = turned({1, 2, -1}, 73.0f);
        const glm::vec3 position{12.3f, -7.7f, 20.1f};
        mustApply(*play, SetComponent{group, Transform{position, rotation}});
        check(*play, rotation, position + rotation * glm::vec3(8.0f), moving);
        for (std::size_t i = 0; i < still.size(); ++i) {
            const int different = differentPixels(still[i], moving[i], 24);
            CHECK_MSG(different < 40, "side {}: {} pixels", i, different); // on the edges between the colours
        }
    });
}

#if VX_HAS_EDITOR
VX_TEST("render.grouping_does_not_move_images") {
    withGpu([](gpu::Context& context) {
        ImageStage stage;
        World& world = stage.world;
        MaterialAsset bricks = glowing();
        bricks.imageSize = 7.0f;
        bricks.images[std::size_t(Side::Top)] = addImage(world, pngImage(32, 32, [](uint32_t x, uint32_t y) { return Pixel(uint8_t(x * 8), uint8_t(y * 8), uint8_t(x * 7 + y * 13)); }));
        const MaterialNumber material = addMaterial(world, "bricks", bricks);
        VoxelVolume wall;
        fillBox(wall, {-23, -11, -3}, {20, 17, 5}, material);
        setVoxels(world, {}, allRuns(wall));
        stage.look(world, {40, 30, 60}, lookingAlong(glm::normalize(glm::vec3(-40, -30, -60)), glm::normalize(glm::vec3(-12, 50, -18))), 0.8f);
        updateDerived(world);

        Session session(context, {200, 150});
        const std::vector<uint8_t> loose = session.image(world, 4);
        std::set<uint8_t> shades;
        for (std::size_t i = 0; i < loose.size(); i += 4) shades.insert(loose[i]);
        CHECK(shades.size() > 50);
        const auto isUnchanged = [&](const char* what) {
            const int different = differentPixels(loose, session.image(world, 4), 6);
            CHECK_MSG(different < 30, "{}: {} pixels", what, different); // 0.1 %
        };
        const auto perform = [&](editor::Plan plan) {
            CHECK_MSG(plan.problem.empty(), "{}", plan.problem);
            for (const Command& command : plan.commands) mustApply(world, command);
            updateDerived(world);
            return plan.result;
        };
        const auto cells = [&](Uuid owner, CellBox box) {
            editor::Selection selection;
            selection.cells = solidCells(*world.volume(owner), box);
            return selection;
        };
        // A part of the wall, then all of it, then a group inside of the group.
        const editor::Selection part = perform(editor::groupSelection(world, *editor::levelOf(world, {}), cells({}, {{-20, -9, -3}, {3, 5, 2}})));
        isUnchanged("a part");
        editor::Selection rest = cells({}, {{-100, -100, -100}, {100, 100, 100}});
        rest.entities = part.entities;
        const Uuid all = perform(editor::groupSelection(world, *editor::levelOf(world, {}), rest)).entities[0];
        isUnchanged("everything");
        const editor::Level inside = *editor::levelOf(world, all);
        const Uuid inner = perform(editor::groupSelection(world, inside, cells(inside.owner, {{-9, 0, -9}, {9, 9, 9}}))).entities[0];
        isUnchanged("inside");
        // Voxels that are being moved, in the open group: shown where they will be.
        const editor::Level deep = *editor::levelOf(world, inner);
        VoxelVolume floating = *deep.voxels;
        floating.dirtyChunks.clear();
        for (const auto& [coord, chunk] : floating.chunks) floating.dirtyChunks.push_back(coord);
        floating.identity = ~uint64_t(0);
        updateDerived(world);
        const render::SceneView view = render::extract(world, {.openGroup = inner, .selection = &floating, .selectionOrigin = deep.origin});
        glm::ivec3 offsets[2]{};
        for (const render::InstanceView& instance : view.instances) {
            if (instance.entity == inner) offsets[0] = instance.imageOffset;
            if (instance.entity.isNull()) offsets[1] = instance.imageOffset;
        }
        CHECK(offsets[0] == offsets[1] && offsets[0] == deep.origin); // nothing was moved, so these are the cells of the world
        // Copies that are not linked keep the pattern, too.
        const editor::Selection copy = perform(editor::duplicateEntities(world, *editor::levelOf(world, {}), {{}, {all}}, false));
        const GroupRef& ref = world.registry().get<GroupRef>(world.find(copy.entities[0]));
        CHECK(world.assets().groups.get(ref.definition)->imageOffset == inside.imageOffset);
    });
}
#endif

// Far away, a pattern becomes one colour: smaller versions of the image are used.
VX_TEST("render.distant_images_do_not_shimmer") {
    withGpu([](gpu::Context& context) {
        ImageStage stage;
        MaterialAsset checkers = glowing();
        checkers.imageSize = 2.0f;
        checkers.images[std::size_t(Side::Top)] = addImage(stage.world, pngImage(64, 64, [](uint32_t x, uint32_t y) { return Pixel((x / 4 + y / 4) % 2 ? 255 : 0); }));
        MaterialAsset grey = glowing(); // as bright as the pattern on average
        grey.albedo = glm::vec3(0.5f);
        const MaterialNumber pattern = addMaterial(stage.world, "pattern", checkers), plain = addMaterial(stage.world, "grey", grey);
        setVoxels(stage.world, {}, {});
        VoxelVolume ground;
        fillBox(ground, {-600, -1, -1800}, {600, 0, 0}, pattern);
        setVoxels(stage.world, {}, allRuns(ground));
        Session session(context, kSmall);
        const auto spread = [&](glm::vec3 from, glm::vec3 to, float fovY = 0.35f) {
            const glm::vec3 forward = glm::normalize(to - from), right = glm::normalize(glm::cross(forward, glm::vec3(0, 1, 0)));
            stage.look(stage.world, from, lookingAlong(forward, glm::cross(right, forward)), fovY);
            const std::vector<uint8_t> seen = session.image(stage.world, 1);
            int lowest = 255, highest = 0;
            for (std::size_t i = 0; i < seen.size(); i += 4) {
                lowest = std::min<int>(lowest, seen[i]);
                highest = std::max<int>(highest, seen[i]);
            }
            return std::tuple(highest - lowest, lowest, highest);
        };
        const auto [near, nearLow, nearHigh] = spread({0, 12, -20}, {0, 0, -30});
        CHECK_MSG(near > 150, "from near it is black and white, not {} to {}", nearLow, nearHigh);
        const auto [far, farLow, farHigh] = spread({0, 500, -100}, {0, 0, -1000});
        CHECK_MSG(far <= 12, "{} to {}", farLow, farHigh);
        const auto [flat, flatLow, flatHigh] = spread({0, 120, -10}, {0, 0, -700}, 0.1f); // and at a small angle
        CHECK_MSG(flat <= 24, "{} to {}", flatLow, flatHigh);

        mustApply(stage.world, SetMaterial{stage.world.materialId(pattern), *stage.world.material(plain)});
        const auto [same, greyLow, greyHigh] = spread({0, 500, -100}, {0, 0, -1000});
        CHECK_MSG(same == 0 && std::abs(greyLow - (farLow + farHigh) / 2) <= 6, "{} instead of {}", (farLow + farHigh) / 2, greyLow);
    });
}

VX_TEST("render.images_change_and_go") {
    withGpu([](gpu::Context& context) {
        ImageStage stage;
        World& world = stage.world;
        const auto shade = [](Pixel p) { return pngImage(3, 5, [=](uint32_t, uint32_t) { return p; }); };
        const Uuid red = addImage(world, shade({255, 0, 0})), green = addImage(world, shade({0, 255, 0}));
        const MaterialNumber material = addMaterial(world, "m", glowing());
        setVoxels(world, {}, allRuns(solidBox({9, 9, 9}, material)));
        stage.look(world, {4, 4, 60}, {1, 0, 0, 0});
        Session session(context, kSquare);
        const auto middle = [&] {
            const std::vector<uint8_t> seen = session.image(world, 1);
            CHECK(session.renderer().problem().empty());
            return pure(&seen[(48 * kSquare.width + 48) * 4]);
        };
        const Uuid id = world.materialId(material);
        const auto use = [&](Uuid image) {
            MaterialAsset value = glowing();
            value.images[std::size_t(Side::Top)] = image;
            mustApply(world, SetMaterial{id, value});
        };
        CHECK(middle() == Pixel(255, 255, 255));
        use(red);
        CHECK(middle() == Pixel(255, 0, 0));
        use(green);
        CHECK(middle() == Pixel(0, 255, 0));
        mustApply(world, DestroyImage{red});
        const Uuid blue = addImage(world, shade({0, 0, 255})); // in the same place on the GPU
        CHECK(middle() == Pixel(0, 255, 0));
        use(blue);
        CHECK(middle() == Pixel(0, 0, 255));
        use({});
        mustApply(world, DestroyImage{blue});
        CHECK(middle() == Pixel(255, 255, 255));

        // One that is missing, and one whose contents are damaged: plain, and the latter is reported.
        use(addImage(world, {}));
        CHECK(middle() == Pixel(255, 255, 255));
        std::vector<std::byte> cut = *pngImage(64, 64, [](uint32_t x, uint32_t y) { return Pixel(uint8_t(x * y)); }).file;
        cut.resize(cut.size() / 2);
        use(addImage(world, io::imageFrom(std::move(cut))));
        session.frame(world);
        CHECK(!session.renderer().problem().empty() && !session.renderer().isMemoryFull());
    });
}

// One frame with four samples is what four frames with one are, and it is the same one every time.
VX_TEST("render.samples_per_pixel") {
    withGpu([](gpu::Context& context) {
        World world;
        app::buildScene(world, app::SceneKind::Test);
        Session session(context, kSmall);
        const std::vector<uint8_t> one = session.image(world, 16);
        const std::vector<uint8_t> single = session.image(world, 1);
        CHECK(differentPixels(one, single, 8) > 100); // edges, for example
        for (const uint32_t samples : {2u, 4u, 16u}) {
            session.settings.samplesPerPixel = samples;
            CHECK_MSG(differentPixels(one, session.image(world, 16), 1) == 0, "{} samples", samples);
        }
        CHECK(session.image(world, 16) == session.image(world, 16));
    });
}
