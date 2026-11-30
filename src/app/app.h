#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace app {

struct AppConfig {
    enum class Mode { Interactive, Headless, SelfTest };

    Mode mode = Mode::Interactive;
    uint32_t windowWidth = 1280;
    uint32_t windowHeight = 720;
    uint32_t renderWidth = 0;   // 0 = auto (window size capped for CPU rendering)
    uint32_t renderHeight = 0;
    int frames = 1;
    std::string outPath = "frame.ppm";
    std::string renderer = "auto";    // auto | cpu | cuda
    std::string presenter = "sdl";    // sdl | vulkan
    // demo = original voxel demo scene, cube = cube engine (one unit cube),
    // house = cube engine scene (ground, house, metal sphere, water)
    std::string world = "demo";
    // Cube engine material: a preset, then optional per-parameter overrides.
    std::string material = "plastic";
    std::optional<std::array<float, 3>> color;
    std::optional<float> metallic;
    std::optional<float> roughness;
    std::optional<float> specular;
    std::optional<float> emissive;
    std::optional<float> opacity;
    bool requireGpu = false;
    bool skipGpu = false;
};

int run(const AppConfig& config);
int runSelfTest(bool requireGpu, bool skipGpu);

}  // namespace app
