// src/io/png_writer.h
#pragma once
#include <cstdint>
#include <filesystem>
#include <vector>

namespace vx::io {
bool writePng(const std::filesystem::path& path, uint32_t width, uint32_t height, const std::vector<uint8_t>& rgba);
}