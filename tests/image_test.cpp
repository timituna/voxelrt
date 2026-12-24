// Images on materials (design v3 6), without a GPU: the project's images, undo, files, placing them.
#include "test.h"
#include "images.h"
#include "temp_dir.h"
#include "world_state.h"

#include "io/files.h"
#include "io/image_import.h"
#include "io/project_file.h"

#include <filesystem>
#include <fstream>
#include <set>

using namespace vxtest;
namespace fs = std::filesystem;

namespace {

ImageAsset plain(uint8_t shade) {
    return pngImage(4, 4, [&](uint32_t, uint32_t) { return Pixel(shade); });
}
MaterialAsset with(Uuid image) {
    MaterialAsset material;
    material.images[std::size_t(Side::Top)] = image;
    return material;
}
std::set<std::string> filesIn(const fs::path& folder) {
    std::set<std::string> files;
    std::error_code error;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder, error)) files.insert(entry.path().filename().string());
    return files;
}

} // namespace

VX_TEST("image.png_and_jpeg_are_read_and_nothing_else") {
    const ImageAsset png = pngImage(5, 3, [](uint32_t x, uint32_t y) { return Pixel(uint8_t(x * 50), uint8_t(y * 100), 7); });
    CHECK(png.size == glm::uvec2(5, 3) && std::string(io::imageExtension(*png.file)) == ".png");
    const ImageRgba8 pixels = io::decodeImage(*png.file);
    CHECK(pixels.pixels[4 * (2 * 5 + 3)] == 150 && pixels.pixels[4 * (2 * 5 + 3) + 1] == 200);

    const ImageAsset jpeg = io::imageFrom(jpegFile());
    CHECK(jpeg.size == glm::uvec2(16, 8) && std::string(io::imageExtension(*jpeg.file)) == ".jpg");
    const ImageRgba8 decoded = io::decodeImage(*jpeg.file);
    CHECK(decoded.pixels[0] > 180 && decoded.pixels[2] < 80 && decoded.pixels[4 * 15] < 80 && decoded.pixels[4 * 15 + 2] > 180);

    CHECK(throws<std::runtime_error>([] { io::imageFrom({}); }));
    CHECK(throws<std::runtime_error>([] { io::imageFrom(std::vector<std::byte>(1000, std::byte{0x42})); }));
    CHECK(throws<std::runtime_error>([] { pngImage(kMaxImageSize + 1, 1, [](uint32_t, uint32_t) { return Pixel(0); }); }));
    std::vector<std::byte> cut = *png.file;
    cut.resize(cut.size() / 2);
    CHECK(throws<std::runtime_error>([&] { io::decodeImage(cut); }));
}

VX_TEST("image.the_layout_says_which_images_count") {
    MaterialAsset m;
    const Uuid top = generateUuid(), south = generateUuid(), west = generateUuid();
    m.images[std::size_t(Side::Top)] = top;
    m.images[std::size_t(Side::South)] = south;
    m.images[std::size_t(Side::West)] = west;
    for (std::size_t i = 0; i < kSides; ++i) CHECK(imageOn(m, Side(i)) == top);
    m.layout = TextureLayout::TopSidesBottom;
    CHECK(imageOn(m, Side::Top) == top && imageOn(m, Side::Bottom).isNull());
    for (const Side side : {Side::East, Side::West, Side::South, Side::North}) CHECK(imageOn(m, side) == south);
    m.layout = TextureLayout::SixSides;
    CHECK(imageOn(m, Side::West) == west && imageOn(m, Side::East).isNull());
}

VX_TEST("image.commands_are_checked_and_can_be_undone") {
    World world;
    const MaterialNumber number = addMaterial(world, "wall");
    const Uuid material = world.materialId(number), unknown = generateUuid();
    CHECK(!world.apply(SetMaterial{material, with(unknown)}).ok);
    CHECK(!world.apply(CreateMaterial{generateUuid(), "x", world.nextMaterialNumber(), with(unknown)}).ok);
    CHECK(!world.apply(CreateImage{{}, "x", plain(1)}).ok);
    CHECK(!world.apply(CreateImage{unknown, "x", {plain(1).file, {kMaxImageSize + 1, 4}}}).ok);
    CHECK(!world.apply(DestroyImage{unknown}).ok);

    const Uuid image = addImage(world, plain(9));
    CHECK(!world.apply(CreateImage{image, "again", plain(1)}).ok);
    mustApply(world, SetMaterial{material, with(image)});
    CHECK(!world.apply(DestroyImage{image}).ok); // a material has it

    // As many as there may be, and not one more.
    World full;
    for (std::size_t i = 0; i < kMaxImages; ++i) addImage(full, plain(1));
    CHECK(!full.apply(CreateImage{generateUuid(), "one more", plain(1)}).ok);
}

VX_TEST("image.those_that_nothing_uses_go_with_the_undo_step") {
    const TempDir dir;
    World world;
    UndoStack history;
    const MaterialNumber number = addMaterial(world, "wall");
    const Uuid material = world.materialId(number);
    const auto file = [&](const char* name, uint8_t shade) {
        const fs::path path = dir.path() / name;
        std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(plain(shade).file->data()), std::streamsize(plain(shade).file->size()));
        return path;
    };
    const fs::path a = file("a.png", 10), b = file("b.png", 20), sameAsA = file("c.png", 10);
    const auto perform = [&](std::vector<Command> commands) { CHECK(history.perform(world, {"Edit", std::move(commands), 0, true}).empty()); };
    const auto count = [&] { return world.assets().images.count(); };

    const WorldState before = capture(world);
    perform(io::importImage(a, world, material, Side::Top));
    const Uuid first = world.material(number)->images[std::size_t(Side::Top)];
    CHECK(count() == 1 && world.assets().images.info(first)->name == "a.png");
    const WorldState withA = capture(world);
    perform(io::importImage(sameAsA, world, material, Side::Top)); // the same contents
    CHECK(count() == 1 && capture(world) == withA);
    perform(io::importImage(b, world, material, Side::North)); // the layout has one image for all sides
    CHECK(count() == 1 && world.material(number)->images[std::size_t(Side::Top)] != first);
    const WorldState withB = capture(world);
    history.undo(world);
    CHECK(capture(world) == withA);
    history.redo(world);
    CHECK(capture(world) == withB);

    // Deleting the material takes the image along; undo brings both back.
    perform({DestroyMaterial{material}});
    CHECK(count() == 0);
    history.undo(world);
    CHECK(capture(world) == withB);
    while (history.canUndo()) history.undo(world);
    CHECK(capture(world) == before);

    CHECK(throws<std::runtime_error>([&] { io::importImage(dir.path() / "no such file.png", world, material, Side::Top); }));
    std::ofstream(dir.path() / "text.png") << "this is not an image";
    CHECK(throws<std::runtime_error>([&] { io::importImage(dir.path() / "text.png", world, material, Side::Top); }));
}

VX_TEST("image.projects_keep_them") {
    const TempDir dir;
    const fs::path folder = dir.path() / "p", textures = folder / "textures";
    World world;
    const Uuid png = addImage(world, plain(77), "wood.png"), jpeg = addImage(world, io::imageFrom(jpegFile()), "rock.jpg"), spare = addImage(world, plain(5));
    MaterialAsset grass = with(png);
    grass.layout = TextureLayout::SixSides;
    grass.images[std::size_t(Side::West)] = jpeg;
    grass.imageSize = 2.5f;
    grass.filter = TextureFilter::Smooth;
    addMaterial(world, "grass", grass);
    mustApply(world, CreateDefinition{generateUuid(), "g", encodeVolume(solidBox({2, 2, 2})), {}, true, {}, {3, -4, 5}});

    io::SavedFiles saved;
    struct CountingStorage : io::Storage {
        void write(const fs::path& file, std::span<const std::byte> bytes) override {
            count += file.parent_path().filename() == "textures" ? 1 : 0;
            io::Storage::write(file, bytes);
        }
        int count = 0;
    } storage;
    io::saveProject(folder, world, "p", saved, storage);
    CHECK((filesIn(textures) == std::set<std::string>{toString(png) + ".png", toString(jpeg) + ".jpg"}) && storage.count == 2);
    io::saveProject(folder, world, "p", saved, storage);
    CHECK(storage.count == 2); // they never change

    io::LoadedProject loaded = io::loadProject(folder);
    CHECK_MSG(loaded.warnings.empty(), "{}", loaded.warnings.front());
    mustApply(world, DestroyImage{spare}); // it is not in the project, because no material has it
    CHECK(capture(*loaded.world) == capture(world));

    // One that is gone: the material keeps its settings and is plain, and saving changes nothing about the files.
    fs::remove(textures / (toString(png) + ".png"));
    std::ofstream(textures / (toString(jpeg) + ".jpg")) << "damaged";
    loaded = io::loadProject(folder);
    CHECK(loaded.warnings.size() == 2 && loaded.world->assets().images.info(png)->missing && loaded.world->assets().images.info(jpeg)->missing);
    CHECK(capture(*loaded.world).materials == capture(world).materials);
    io::saveProject(folder, *loaded.world, "p", loaded.saved, storage);
    CHECK((filesIn(textures) == std::set<std::string>{toString(jpeg) + ".jpg"}));
    CHECK(io::readFile(textures / (toString(jpeg) + ".jpg")).size() == 7);

    // Files that nothing uses any more are deleted, but not those of others.
    std::ofstream(textures / "mine.png") << "x";
    world.apply(SetMaterial{world.materialId(2), with(png)});
    io::saveProject(folder, world, "p", saved, storage);
    CHECK((filesIn(textures) == std::set<std::string>{toString(png) + ".png", "mine.png"}));
}
