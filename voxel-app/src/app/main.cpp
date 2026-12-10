// Composition root (design §2: single owner). Parses flags and runs one mode.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

#include "app/options.h"
#include "vx/version.h"

namespace {

void printUsage() {
    std::printf(
        "voxel-app %s\n\n"
        "usage: voxel-app [options]\n\n"
        "  --headless <out.png>      render with Vulkan, no window, write a PNG\n"
        "  --scene <house|cube>      built-in scene (default house)\n"
        "  --size <WxH>              window size; headless: render size (default 1280x720)\n"
        "  --samples <N>             headless: accumulated samples (default 64)\n"
        "  --device <index|name>     pick a Vulkan device (see --list-devices)\n"
        "  --list-devices            list Vulkan devices and whether they are usable\n"
        "  --validation              enable validation + sync validation (default in Debug)\n"
        "  --no-validation           disable it\n"
        "  --vsync <on|off>          present mode FIFO (on) or MAILBOX/IMMEDIATE (off)\n"
        "  --reflections             one glossy reflection ray per sample\n"
        "  --frames <N>              windowed: quit after N frames (smoke tests)\n"
        "  --version, -h/--help\n",
        VX_VERSION);
}

bool parseSize(const char* text, uint32_t& w, uint32_t& h) {
    unsigned a = 0, b = 0;
    if (std::sscanf(text, "%ux%u", &a, &b) != 2 || a < 8 || b < 8 || a > 8192 || b > 8192) {
        return false;
    }
    w = a;
    h = b;
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    vx::app::Options options;
#ifndef NDEBUG
    options.validation = true;
#endif
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto value = [&]() -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: %s needs a value\n", arg.c_str());
                std::exit(2);
            }
            return argv[++i];
        };
        if (arg == "-h" || arg == "--help") {
            printUsage();
            return 0;
        } else if (arg == "--version") {
            std::printf("voxel-app %s (%s, Vulkan)\n", VX_VERSION, VX_BUILD_TYPE);
            return 0;
        } else if (arg == "--headless") {
            options.headlessOut = value();
        } else if (arg == "--scene") {
            options.scene = value();
        } else if (arg == "--size") {
            if (!parseSize(value(), options.width, options.height)) {
                std::fprintf(stderr, "error: --size expects WxH (8..8192)\n");
                return 2;
            }
        } else if (arg == "--samples") {
            const int n = std::atoi(value());
            options.samples = n < 1 ? 1u : static_cast<uint32_t>(n);
        } else if (arg == "--device") {
            options.device = value();
        } else if (arg == "--list-devices") {
            options.listDevices = true;
        } else if (arg == "--validation") {
            options.validation = true;
        } else if (arg == "--no-validation") {
            options.validation = false;
        } else if (arg == "--vsync") {
            options.vsync = std::strcmp(value(), "off") != 0;
        } else if (arg == "--frames") {
            const int n = std::atoi(value());
            options.quitAfterFrames = n < 1 ? 1u : static_cast<uint32_t>(n);
        } else if (arg == "--reflections") {
            options.reflections = true;
        } else {
            std::fprintf(stderr, "error: unknown argument '%s' (try --help)\n", arg.c_str());
            return 2;
        }
    }
    try {
        if (options.listDevices) return vx::app::listDevices(options);
        if (!options.headlessOut.empty()) return vx::app::runHeadless(options);
        return vx::app::runWindowed(options);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "[error] %s\n", e.what());
        // 77 = "skipped" for ctest when a requested device is not on this machine.
        if (std::strstr(e.what(), "no Vulkan device matches") != nullptr) return 77;
        return 1;
    }
}
