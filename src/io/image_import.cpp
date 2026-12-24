#include "io/image_import.h"

#include "io/files.h"
#include "io/image_io.h"

#include <format>
#include <stdexcept>
#include <string>

namespace vx::io {

std::vector<Command> importImage(const std::filesystem::path& file, const World& world, Uuid material, Side side) {
    const MaterialAsset* before = world.assets().materials.get(material);
    if (!before) throw std::runtime_error("the material does not exist any more");
    const std::string name = file.filename().string();
    ImageAsset image;
    try {
        image = imageFrom(readFile(file));
        decodeImage(*image.file); // now is the time to find out that it is damaged
    } catch (const std::runtime_error& problem) {
        throw std::runtime_error(std::format("{} cannot be used: {}", name, problem.what()));
    }

    Uuid id;
    world.assets().images.forEach([&](AssetHandle<ImageAsset>, const AssetInfo& info, const ImageAsset& known) {
        if (known.file && *known.file == *image.file) id = info.id;
    });
    std::vector<Command> commands;
    if (id.isNull()) {
        id = generateUuid();
        commands.push_back(CreateImage{id, name, std::move(image)});
    }
    MaterialAsset after = *before;
    after.images[std::size_t(imageSide(after.layout, side))] = id;
    commands.push_back(SetMaterial{material, after});
    return commands;
}

} // namespace vx::io
