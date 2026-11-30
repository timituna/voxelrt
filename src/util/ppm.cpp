#include "util/ppm.h"

#include <cstdio>
#include <fstream>
#include <sstream>

namespace util {

bool writePpm(const std::string& path, const uint8_t* rgba8, uint32_t width, uint32_t height,
              uint32_t pitch) {
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out << "P6\n" << width << " " << height << "\n255\n";
    std::vector<uint8_t> row(static_cast<size_t>(width) * 3);
    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t* src = rgba8 + static_cast<size_t>(y) * pitch;
        for (uint32_t x = 0; x < width; ++x) {
            row[static_cast<size_t>(x) * 3 + 0] = src[static_cast<size_t>(x) * 4 + 0];
            row[static_cast<size_t>(x) * 3 + 1] = src[static_cast<size_t>(x) * 4 + 1];
            row[static_cast<size_t>(x) * 3 + 2] = src[static_cast<size_t>(x) * 4 + 2];
        }
        out.write(reinterpret_cast<const char*>(row.data()), static_cast<std::streamsize>(row.size()));
    }
    return static_cast<bool>(out);
}

bool readPpm(const std::string& path, std::vector<uint8_t>& rgb, uint32_t& width, uint32_t& height) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::string magic;
    uint32_t maxval = 0;
    in >> magic >> width >> height >> maxval;
    if (!in || magic != "P6" || maxval != 255) return false;
    in.get();  // single whitespace after maxval
    rgb.assign(static_cast<size_t>(width) * height * 3, 0);
    in.read(reinterpret_cast<char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    return static_cast<bool>(in);
}

}  // namespace util
