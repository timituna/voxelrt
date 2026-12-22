#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

namespace vx::io {

struct ImageRgba8 {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> pixels; // 4 bytes per pixel, rows top to bottom
};

// Both throw std::runtime_error with the path and reason on failure.
void writePng(const std::filesystem::path& path, const ImageRgba8& image);
ImageRgba8 readPng(const std::filesystem::path& path);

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
