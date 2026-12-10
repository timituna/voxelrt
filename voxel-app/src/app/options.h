#pragma once
#include <cstdint>
#include <string>

namespace vx::app {

struct Options {
    std::string headlessOut;      // --headless <out.png>; empty = windowed
    std::string scene = "house";  // --scene house|cube
    uint32_t width = 1280;        // --size WxH: render size (headless) / window size
    uint32_t height = 720;
    uint32_t samples = 64;        // --samples N (headless accumulation)
    std::string device;           // --device <index|name>
    bool validation = false;      // --validation / default on in Debug builds
    bool vsync = true;            // --vsync on|off
    bool reflections = false;     // --reflections
    bool listDevices = false;     // --list-devices
    uint32_t quitAfterFrames = 0; // --frames N: windowed smoke test, quit after N frames
};

int runHeadless(const Options& options);
int runWindowed(const Options& options);
int listDevices(const Options& options);

}  // namespace vx::app
