#include "io/image_io.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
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

ImageRgba8 readPng(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error(std::format("cannot open {}", path.string()));
    const std::vector<char> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    int width = 0, height = 0, channels = 0;
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> data(
        stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()), static_cast<int>(bytes.size()), &width,
                              &height, &channels, 4),
        &stbi_image_free);
    if (!data) throw std::runtime_error(std::format("cannot decode {}: {}", path.string(), stbi_failure_reason()));
    ImageRgba8 image{static_cast<uint32_t>(width), static_cast<uint32_t>(height), {}};
    image.pixels.assign(data.get(), data.get() + std::size_t(image.width) * image.height * 4);
    return image;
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
