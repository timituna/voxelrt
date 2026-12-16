// src/io/png_writer.cpp
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#include "io/png_writer.h"

namespace vx::io {
bool writePng(const std::filesystem::path& path, uint32_t width, uint32_t height, const std::vector<uint8_t>& rgba) {
    return stbi_write_png(path.string().c_str(), int(width), int(height), 4, rgba.data(), int(width * 4)) != 0;
}
}