#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// Image files (design §11.2: stb, private to vx_io).
namespace vx::io {

// 8-bit RGBA, tightly packed rows. Returns false and fills `error` on failure.
bool writePng(const std::filesystem::path& path, const uint8_t* rgba, uint32_t width,
              uint32_t height, std::string& error);
// Loads any stb-supported image as 8-bit RGBA.
bool readImage(const std::filesystem::path& path, std::vector<uint8_t>& rgba, uint32_t& width,
               uint32_t& height, std::string& error);

}  // namespace vx::io
