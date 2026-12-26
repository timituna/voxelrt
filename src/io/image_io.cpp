#include "io/image_io.h"

#include "io/files.h"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <utility>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_HDR
#define STBI_NO_STDIO
#include <stb_image.h>
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace vx::io {

void writePng(const std::filesystem::path& path, const ImageRgba8& image) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) throw std::runtime_error(std::format("cannot write {}", path.string()));
    const auto sink = [](void* context, void* data, int size) {
        static_cast<std::ofstream*>(context)->write(static_cast<const char*>(data), size);
    };
    const int width = static_cast<int>(image.width);
    const int height = static_cast<int>(image.height);
    const bool encoded = stbi_write_png_to_func(sink, &file, width, height, 4, image.pixels.data(), width * 4) != 0;
    file.close();
    if (!encoded || !file) throw std::runtime_error(std::format("writing {} failed", path.string()));
}

void writeCapturedPng(const std::filesystem::path& path, uint32_t width, uint32_t height, std::span<const uint32_t> rgba) {
    const auto bytes = std::as_bytes(rgba);
    ImageRgba8 image{width, height, {}};
    image.pixels.resize(bytes.size());
    std::memcpy(image.pixels.data(), bytes.data(), bytes.size());
    writePng(path, image);
}

void writeCapturedHdr(const std::filesystem::path& path, uint32_t width, uint32_t height, std::span<const uint32_t> rgbe) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) throw std::runtime_error(std::format("cannot write {}", path.string()));
    // Without compression, which every program reads.
    file << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y " << height << " +X " << width << "\n";
    const auto bytes = std::as_bytes(rgbe);
    file.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    file.close();
    if (!file) throw std::runtime_error(std::format("writing {} failed", path.string()));
}

std::vector<std::byte> encodePng(const ImageRgba8& image) {
    std::vector<std::byte> bytes;
    const auto sink = [](void* context, void* data, int size) {
        const auto* first = static_cast<const std::byte*>(data);
        static_cast<std::vector<std::byte>*>(context)->insert(static_cast<std::vector<std::byte>*>(context)->end(), first, first + size);
    };
    const int width = static_cast<int>(image.width), height = static_cast<int>(image.height);
    if (stbi_write_png_to_func(sink, &bytes, width, height, 4, image.pixels.data(), width * 4) == 0) throw std::runtime_error("cannot encode an image");
    return bytes;
}

bool isHdr(std::span<const std::byte> file) {
    return stbi_is_hdr_from_memory(reinterpret_cast<const stbi_uc*>(file.data()), static_cast<int>(file.size())) != 0;
}

ImageRgba8 decodeImage(std::span<const std::byte> file) {
    int width = 0, height = 0, channels = 0;
    if (isHdr(file)) {
        const std::unique_ptr<float, decltype(&stbi_image_free)> data(
            stbi_loadf_from_memory(reinterpret_cast<const stbi_uc*>(file.data()), static_cast<int>(file.size()), &width, &height, &channels, 4), &stbi_image_free);
        if (!data) throw std::runtime_error(std::format("the image is damaged ({})", stbi_failure_reason()));
        ImageRgba8 image{static_cast<uint32_t>(width), static_cast<uint32_t>(height), {}};
        image.bright.resize(std::size_t(image.width) * image.height * 4);
        std::transform(data.get(), data.get() + image.bright.size(), image.bright.begin(), [](float v) { return glm::packHalf1x16(std::clamp(v, 0.0f, 65504.0f)); });
        return image;
    }
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> data(
        stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(file.data()), static_cast<int>(file.size()), &width, &height, &channels, 4), &stbi_image_free);
    if (!data) throw std::runtime_error(std::format("the image is damaged ({})", stbi_failure_reason()));
    ImageRgba8 image{static_cast<uint32_t>(width), static_cast<uint32_t>(height), {}};
    image.pixels.assign(data.get(), data.get() + std::size_t(image.width) * image.height * 4);
    return image;
}

ImageRgba8 readPng(const std::filesystem::path& path) {
    const std::vector<std::byte> bytes = readFile(path);
    try {
        return decodeImage(bytes);
    } catch (const std::runtime_error& problem) {
        throw std::runtime_error(std::format("cannot decode {}: {}", path.string(), problem.what()));
    }
}

const char* imageExtension(std::span<const std::byte> file) {
    return isHdr(file) ? ".hdr" : !file.empty() && file.front() == std::byte{0x89} ? ".png" : ".jpg";
}

ImageAsset imageFrom(std::vector<std::byte> file) {
    int width = 0, height = 0, channels = 0;
    if (file.size() > (std::size_t(1) << 30) || stbi_info_from_memory(reinterpret_cast<const stbi_uc*>(file.data()), static_cast<int>(file.size()), &width, &height, &channels) == 0)
        throw std::runtime_error("it is not a PNG, JPEG or HDR image");
    const int most = static_cast<int>(kMaxImageSize);
    if (width < 1 || height < 1 || height > most || (width > most && width != 2 * height))
        throw std::runtime_error(std::format("it has {} x {} pixels, and at most {} x {} are possible", width, height, most, most));
    return {std::make_shared<const std::vector<std::byte>>(std::move(file)), glm::uvec2(width, height)};
}

ImageDifference compare(const ImageRgba8& a, const ImageRgba8& b) {
    if (a.width != b.width || a.height != b.height) throw std::runtime_error("cannot compare images of different sizes");
    ImageDifference result;
    double sum = 0.0;
    std::size_t outliers = 0;
    const std::size_t pixelCount = std::size_t(a.width) * a.height;
    for (std::size_t p = 0; p < pixelCount; ++p) {
        int worst = 0;
        for (std::size_t c = 0; c < 3; ++c) {
            const int difference = std::abs(int(a.pixels[p * 4 + c]) - int(b.pixels[p * 4 + c]));
            sum += difference;
            worst = std::max(worst, difference);
        }
        outliers += worst > kOutlierStep ? 1 : 0;
        result.largest = std::max(result.largest, worst);
    }
    result.meanAbsolute = sum / static_cast<double>(pixelCount * 3);
    result.fractionOutliers = static_cast<double>(outliers) / static_cast<double>(pixelCount);
    return result;
}

bool isWithinGoldenTolerance(const ImageDifference& difference) {
    return difference.meanAbsolute <= 0.5 && difference.fractionOutliers <= 0.005;
}

} // namespace vx::io
