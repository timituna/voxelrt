#pragma once

#include "core/assets.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace vx::io {

using vx::ImageRgba8;

// Both throw std::runtime_error with the path and reason on failure.
void writePng(const std::filesystem::path& path, const ImageRgba8& image);
ImageRgba8 readPng(const std::filesystem::path& path);
std::vector<std::byte> encodePng(const ImageRgba8& image);

// A picture that is written row by row, as it comes from the renderer: 32 bits per pixel, RGBA or, for .hdr files, RGB with a
// common exponent. Throws std::runtime_error.
void writeCapturedPng(const std::filesystem::path& path, uint32_t width, uint32_t height, std::span<const uint32_t> rgba);
void writeCapturedHdr(const std::filesystem::path& path, uint32_t width, uint32_t height, std::span<const uint32_t> rgbe);

// ---- images of materials (design v3 6): PNG, JPEG or HDR ---------------------------------------------
// Looks at the beginning of the file only. Throws std::runtime_error with the reason if it cannot be used.
ImageAsset imageFrom(std::vector<std::byte> file);
ImageRgba8 decodeImage(std::span<const std::byte> file); // throws std::runtime_error
const char* imageExtension(std::span<const std::byte> file); // ".png", ".jpg" or ".hdr"
bool isHdr(std::span<const std::byte> file);

struct ImageDifference {
    double meanAbsolute = 0.0;    // over all colour channels, in 8-bit steps
    double fractionOutliers = 0.0; // pixels with a channel that differs by more than kOutlierStep
    int largest = 0;
};
inline constexpr int kOutlierStep = 16;

// Colour only, alpha is ignored. Throws std::runtime_error if the sizes differ.
ImageDifference compare(const ImageRgba8& a, const ImageRgba8& b);

// Golden-image tolerance: absorbs rounding differences between drivers, which move a few edge pixels
// but leave everything else within a step or two.
bool isWithinGoldenTolerance(const ImageDifference& difference);

} // namespace vx::io
