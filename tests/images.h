// Images for tests of materials.
#pragma once

#include "test.h"
#include "world_state.h"

#include "io/image_io.h"

#include <functional>
#include <vector>

namespace vxtest {
using namespace vx;

using Pixel = glm::u8vec3;

inline ImageRgba8 picture(uint32_t width, uint32_t height, const std::function<Pixel(uint32_t, uint32_t)>& color) {
    ImageRgba8 image{width, height, {}};
    for (uint32_t y = 0; y < height; ++y)
        for (uint32_t x = 0; x < width; ++x) {
            const Pixel p = color(x, y);
            image.pixels.insert(image.pixels.end(), {p.r, p.g, p.b, 255});
        }
    return image;
}
inline ImageAsset pngImage(uint32_t width, uint32_t height, const std::function<Pixel(uint32_t, uint32_t)>& color) {
    return io::imageFrom(io::encodePng(picture(width, height, color)));
}
inline Uuid addImage(World& world, ImageAsset image, std::string name = "image.png") {
    const Uuid id = generateUuid();
    mustApply(world, CreateImage{id, std::move(name), std::move(image)});
    return id;
}

} // namespace vxtest
