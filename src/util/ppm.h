#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace util {

// Binary PPM (P6). `rgba8` is the renderer's 8-bit RGBA output.
bool writePpm(const std::string& path, const uint8_t* rgba8, uint32_t width, uint32_t height,
              uint32_t pitch);
bool readPpm(const std::string& path, std::vector<uint8_t>& rgb, uint32_t& width, uint32_t& height);

}  // namespace util
