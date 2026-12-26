#include "io/image_import.h"

#include "io/files.h"
#include "io/image_io.h"

#include <algorithm>
#include <format>
#include <stdexcept>
#include <string>

namespace vx::io {

namespace {

// Its id, and the command that brings it into the project if it is not there yet.
Uuid addImage(const std::filesystem::path& file, const World& world, bool isForSky, std::vector<Command>& commands) {
    const std::string name = file.filename().string();
    ImageAsset image;
    try {
        image = imageFrom(readFile(file));
        if (!isForSky && isHdr(*image.file)) throw std::runtime_error("HDR images are for the sky; materials need PNG or JPEG");
        decodeImage(*image.file); // now is the time to find out that it is damaged
    } catch (const std::runtime_error& problem) {
        throw std::runtime_error(std::format("{} cannot be used: {}", name, problem.what()));
    }
    Uuid id;
    world.assets().images.forEach([&](AssetHandle<ImageAsset>, const AssetInfo& info, const ImageAsset& known) {
        if (known.file && *known.file == *image.file) id = info.id;
    });
    if (id.isNull()) {
        id = generateUuid();
        commands.push_back(CreateImage{id, name, std::move(image)});
    }
    return id;
}

} // namespace

std::vector<Command> importImage(const std::filesystem::path& file, const World& world, Uuid material, Side side, ImageKind kind) {
    const MaterialAsset* before = world.assets().materials.get(material);
    if (!before) throw std::runtime_error("the material does not exist any more");
    std::vector<Command> commands;
    MaterialAsset after = *before;
    const bool isFirst = std::ranges::all_of(imagesOf(after, kind), &Uuid::isNull);
    imagesOf(after, kind)[std::size_t(imageSide(after.layout, side))] = addImage(file, world, false, commands);
    // The image is multiplied with these, and should look as it was made.
    if (isFirst && kind == ImageKind::Roughness) after.roughness = 1.0f;
    if (isFirst && kind == ImageKind::Glow && after.emission == 0.0f) after.emission = 4.0f;
    commands.push_back(SetMaterial{material, after});
    return commands;
}

std::vector<Command> importSkyImage(const std::filesystem::path& file, const World& world) {
    for (const auto [entity, id, before] : world.registry().view<const PersistentId, const Environment>().each()) {
        std::vector<Command> commands;
        Environment after = before;
        after.skyImage = addImage(file, world, true, commands);
        if (after.sky == SkyKind::Simple) after.sky = SkyKind::Image;
        commands.push_back(SetComponent{id.value, after});
        return commands;
    }
    throw std::runtime_error("the scene has no settings any more");
}

} // namespace vx::io
