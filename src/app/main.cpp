#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "app/app.h"
#include "vrt/version.h"

namespace {

void printUsage() {
    std::printf(
        "voxelrt %s\n"
        "\n"
        "usage: voxelrt [options]\n"
        "\n"
        "modes:\n"
        "  (default)            interactive SDL3 window (CPU renderer upscaled)\n"
        "  --headless           render --frames frames to --out (PPM), no window\n"
        "  --self-test          environment/interop/cpu-render checks; exit != 0 on hard failure\n"
        "\n"
        "options:\n"
        "  --renderer <auto|cpu|cuda>   renderer backend (default auto)\n"
        "  --presenter <sdl|vulkan>     window presenter (vulkan is an M2 stub)\n"
        "  --size <WxH>                 window size (headless: render size)\n"
        "  --render-size <WxH>          internal render resolution (upscaled on present)\n"
        "  --frames <N>                 headless frames (default 1)\n"
        "  --out <path>                 headless output PPM (default frame.ppm)\n"
        "  --require-gpu                self-test: fail if CUDA/Vulkan interop is unavailable\n"
        "  --skip-gpu                   self-test: skip GPU checks (CI)\n"
        "  -h, --help                   this text\n"
        "  --version                    print version and exit\n",
        VRT_VERSION);
}

bool parseSize(const char* value, uint32_t& width, uint32_t& height) {
    unsigned w = 0;
    unsigned h = 0;
    if (std::sscanf(value, "%ux%u", &w, &h) != 2 || w == 0 || h == 0) return false;
    width = w;
    height = h;
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    app::AppConfig config;
    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        auto next = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: %s needs a value\n", name);
                std::exit(2);
            }
            return argv[++i];
        };
        if (std::strcmp(arg, "-h") == 0 || std::strcmp(arg, "--help") == 0) {
            printUsage();
            return 0;
        } else if (std::strcmp(arg, "--version") == 0) {
            std::printf("voxelrt %s (%s, commit %s)\n", VRT_VERSION, VRT_BUILD_TYPE, VRT_GIT_COMMIT);
            return 0;
        } else if (std::strcmp(arg, "--headless") == 0) {
            config.mode = app::AppConfig::Mode::Headless;
        } else if (std::strcmp(arg, "--self-test") == 0) {
            config.mode = app::AppConfig::Mode::SelfTest;
        } else if (std::strcmp(arg, "--require-gpu") == 0) {
            config.requireGpu = true;
        } else if (std::strcmp(arg, "--skip-gpu") == 0) {
            config.skipGpu = true;
        } else if (std::strcmp(arg, "--renderer") == 0) {
            config.renderer = next(arg);
        } else if (std::strcmp(arg, "--presenter") == 0) {
            config.presenter = next(arg);
        } else if (std::strcmp(arg, "--size") == 0) {
            if (!parseSize(next(arg), config.windowWidth, config.windowHeight)) {
                std::fprintf(stderr, "error: --size expects WxH\n");
                return 2;
            }
            config.renderWidth = config.windowWidth;
            config.renderHeight = config.windowHeight;
        } else if (std::strcmp(arg, "--render-size") == 0) {
            if (!parseSize(next(arg), config.renderWidth, config.renderHeight)) {
                std::fprintf(stderr, "error: --render-size expects WxH\n");
                return 2;
            }
        } else if (std::strcmp(arg, "--frames") == 0) {
            config.frames = std::atoi(next(arg));
            if (config.frames < 1) config.frames = 1;
        } else if (std::strcmp(arg, "--out") == 0) {
            config.outPath = next(arg);
        } else {
            std::fprintf(stderr, "error: unknown argument '%s' (try --help)\n", arg);
            return 2;
        }
    }
    return app::run(config);
}
