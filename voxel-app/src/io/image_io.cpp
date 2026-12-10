#include "io/image_io.h"

#include <stb_image.h>
#include <stb_image_write.h>

namespace vx::io {

bool writePng(const std::filesystem::path& path, const uint8_t* rgba, uint32_t width,
              uint32_t height, std::string& error) {
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    const int ok = stbi_write_png(path.string().c_str(), static_cast<int>(width),
                                  static_cast<int>(height), 4, rgba, static_cast<int>(width * 4));
    if (!ok) error = "cannot write " + path.string();
    return ok != 0;
}

bool readImage(const std::filesystem::path& path, std::vector<uint8_t>& rgba, uint32_t& width,
               uint32_t& height, std::string& error) {
    int w = 0, h = 0, channels = 0;
    stbi_uc* data = stbi_load(path.string().c_str(), &w, &h, &channels, 4);
    if (data == nullptr) {
        error = "cannot read " + path.string() + ": " + stbi_failure_reason();
        return false;
    }
    width = static_cast<uint32_t>(w);
    height = static_cast<uint32_t>(h);
    rgba.assign(data, data + static_cast<size_t>(w) * h * 4);
    stbi_image_free(data);
    return true;
}

}  // namespace vx::io
