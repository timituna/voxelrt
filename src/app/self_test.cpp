#include "app/app.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "interop/device_match.h"
#include "platform/window_sdl3.h"
#include "present/vk/vk_probe.h"
#include "render/cpu_voxel_renderer.h"
#include "render/cuda/cuda_probe.h"
#include "util/nvidia_info.h"
#include "vrt/camera.h"
#include "vrt/scene.h"
#include "vrt/version.h"

namespace app {
namespace {

int g_failures = 0;
int g_warnings = 0;

void printLine(const char* tag, const char* fmt, va_list args) {
    std::printf("[%s] ", tag);
    std::vprintf(fmt, args);
    std::printf("\n");
}

__attribute__((format(printf, 1, 2))) void info(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    printLine("----", fmt, args);
    va_end(args);
}

__attribute__((format(printf, 1, 2))) void ok(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    printLine(" ok ", fmt, args);
    va_end(args);
}

__attribute__((format(printf, 1, 2))) void warn(const char* fmt, ...) {
    ++g_warnings;
    va_list args;
    va_start(args, fmt);
    printLine("warn", fmt, args);
    va_end(args);
}

__attribute__((format(printf, 1, 2))) void fail(const char* fmt, ...) {
    ++g_failures;
    va_list args;
    va_start(args, fmt);
    printLine("FAIL", fmt, args);
    va_end(args);
}

__attribute__((format(printf, 1, 2))) void skip(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    printLine("skip", fmt, args);
    va_end(args);
}

std::string formatVulkanVersion(uint32_t version) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%u.%u.%u", (version >> 22) & 0x7fU,
                  (version >> 12) & 0x3ffU, version & 0xfffU);
    return buffer;
}

std::string formatCudaVersion(int version) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%d.%d", version / 1000, (version % 1000) / 10);
    return buffer;
}

std::string joinStrings(const std::vector<std::string>& items) {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i != 0) out += ", ";
        out += items[i];
    }
    return out;
}

void cpuRendererChecks() {
    const vrt::Scene scene = vrt::makeDemoScene();
    render::CpuVoxelRenderer renderer(scene);
    constexpr uint32_t width = 96;
    constexpr uint32_t height = 54;
    renderer.resize(width, height);

    vrt::FrameParams params;
    vrt::cameraLookAt(params.camera, vrt::Vec3{88.0f, 36.0f, 100.0f},
                      vrt::Vec3{30.0f, 16.0f, 30.0f});

    std::vector<uint8_t> first(static_cast<size_t>(width) * height * 4, 0);
    std::vector<uint8_t> second(first.size(), 0);
    vrt::RenderTarget target;
    target.width = width;
    target.height = height;
    target.pitch = width * 4;
    target.space = vrt::MemorySpace::Host;

    target.data = first.data();
    renderer.render(params, target);
    target.data = second.data();
    renderer.render(params, target);

    if (std::memcmp(first.data(), second.data(), first.size()) != 0) {
        fail("cpu-dda output is not deterministic");
        return;
    }
    // Structural sanity: a real render has many distinct colors, a wide
    // luminance range, and a horizon (top rows differ from the middle).
    std::set<uint32_t> uniqueColors;
    double luminanceSum = 0.0;
    double luminanceMin = 1e9;
    double luminanceMax = -1e9;
    for (uint32_t i = 0; i < width * height; ++i) {
        const uint8_t r = first[i * 4 + 0];
        const uint8_t g = first[i * 4 + 1];
        const uint8_t b = first[i * 4 + 2];
        uniqueColors.insert((static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b);
        const double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
        luminanceSum += lum;
        luminanceMin = std::min(luminanceMin, lum);
        luminanceMax = std::max(luminanceMax, lum);
    }
    const double meanLuminance = luminanceSum / (width * height);
    const size_t corner = 0;
    const size_t center = static_cast<size_t>(height / 2) * width + width / 2;
    const int cornerCenterDiff = std::abs(static_cast<int>(first[corner * 4 + 0]) -
                                          static_cast<int>(first[center * 4 + 0])) +
                                 std::abs(static_cast<int>(first[corner * 4 + 1]) -
                                          static_cast<int>(first[center * 4 + 1])) +
                                 std::abs(static_cast<int>(first[corner * 4 + 2]) -
                                          static_cast<int>(first[center * 4 + 2]));
    if (uniqueColors.size() < 16) {
        fail("cpu-dda produced only %zu distinct colors", uniqueColors.size());
        return;
    }
    if (luminanceMax - luminanceMin < 40.0) {
        fail("cpu-dda luminance range too narrow (%.1f)", luminanceMax - luminanceMin);
        return;
    }
    if (cornerCenterDiff < 30) {
        fail("cpu-dda horizon/object contrast too low (%d)", cornerCenterDiff);
        return;
    }
    ok("cpu-dda deterministic: %zu colors, luminance %.0f..%.0f (mean %.0f), contrast %d",
       uniqueColors.size(), luminanceMin, luminanceMax, meanLuminance, cornerCenterDiff);
}

}  // namespace

int runSelfTest(bool requireGpu, bool skipGpu) {
    std::printf("\nVOXELRT SELF-TEST\n");
    std::printf("==============================================================\n");
    std::printf("build        : voxelrt %s (%s, %s)\n", VRT_VERSION, VRT_BUILD_TYPE, VRT_COMPILER);
    std::printf("git          : %s\n", VRT_GIT_COMMIT);
    std::printf("team floors  : driver >= %s | CUDA %s | Vulkan SDK %s | SDL %s\n",
                VRT_DRIVER_BASELINE, VRT_CUDA_BASELINE, VRT_VULKAN_SDK_BASELINE, VRT_SDL_BASELINE);
    std::printf("compiled with: CUDA toolkit %s | Vulkan headers %s (target API %s)\n",
                VRT_CUDA_TOOLKIT_VERSION_STRING, VRT_VULKAN_HEADER_VERSION, VRT_VULKAN_API_TARGET);
    std::printf("--------------------------------------------------------------\n");

    // --- driver ---------------------------------------------------------------
    const auto driver = util::nvidiaDriverVersion();
    if (!driver.has_value()) {
        warn("NVIDIA driver: not visible (normal in CI/containers)");
    } else if (util::versionAtLeast(*driver, VRT_DRIVER_BASELINE)) {
        ok("NVIDIA driver %s (floor %s)", driver->c_str(), VRT_DRIVER_BASELINE);
    } else {
        fail("NVIDIA driver %s is below the team floor %s", driver->c_str(), VRT_DRIVER_BASELINE);
    }

    // --- SDL ------------------------------------------------------------------
    const auto sdlInfo = platform::querySdlInfo();
    const std::string sdlVersion = std::to_string(sdlInfo.major) + "." +
                                   std::to_string(sdlInfo.minor) + "." +
                                   std::to_string(sdlInfo.patch);
    const std::string backends = joinStrings(sdlInfo.videoDrivers);
    if (sdlVersion == VRT_SDL_BASELINE) {
        ok("SDL %s (pin) video backends: %s", sdlVersion.c_str(), backends.c_str());
    } else {
        warn("SDL %s differs from pinned %s", sdlVersion.c_str(), VRT_SDL_BASELINE);
    }

    // --- CPU renderer (always runnable) --------------------------------------
    cpuRendererChecks();

    // --- GPU checks -----------------------------------------------------------
    bool cudaDevicePresent = false;
    bool nvidiaVulkanPresent = false;
    if (skipGpu) {
        skip("GPU checks (--skip-gpu)");
    } else {
        const auto vk = present::vk::probeVulkan();
        if (!vk.loaderAvailable) {
            fail("Vulkan loader: %s", vk.error.c_str());
        } else {
            ok("Vulkan loader %s", formatVulkanVersion(vk.loaderApiVersion).c_str());
        }
        if (vk.instanceCreated) {
            ok("Vulkan instance created (requested API %s)",
               formatVulkanVersion(vk.instanceApiVersion).c_str());
        } else {
            const std::string detail = vk.error.empty() ? "vkCreateInstance failed" : vk.error;
            if (requireGpu) {
                fail("Vulkan instance: %s", detail.c_str());
            } else {
                warn("Vulkan instance: %s (no GPU/ICD visible?)", detail.c_str());
            }
        }
        for (const auto& device : vk.devices) {
            info("vk device: %s | vendor 0x%04x | API %s | extmem %s | ext sem %s | timeline %s",
                 device.name.c_str(), device.vendorId, formatVulkanVersion(device.apiVersion).c_str(),
                 device.externalMemoryFd ? "yes" : "no",
                 device.externalSemaphoreFd ? "yes" : "no",
                 device.timelineSemaphore ? "yes" : "no");
            if (device.vendorId == 0x10DE && device.externalMemoryFd &&
                device.externalSemaphoreFd && device.timelineSemaphore) {
                nvidiaVulkanPresent = true;
            }
        }
        if (vk.devices.empty()) {
            if (requireGpu) {
                fail("no Vulkan physical devices enumerated");
            } else {
                warn("no Vulkan physical devices enumerated");
            }
        } else if (!nvidiaVulkanPresent) {
            fail("no NVIDIA Vulkan device with external-memory fd + timeline semaphores");
        } else {
            ok("NVIDIA Vulkan device has the interop capabilities we need");
        }

        const auto cuda = render::cuda::probeCuda();
        if (!cuda.driverAvailable) {
            if (requireGpu) {
                fail("CUDA driver: %s", cuda.error.c_str());
            } else {
                warn("CUDA driver: %s", cuda.error.c_str());
            }
        } else {
            ok("CUDA driver API %s, runtime %s",
               formatCudaVersion(cuda.driverVersion).c_str(),
               formatCudaVersion(cuda.runtimeVersion).c_str());
            for (const auto& device : cuda.devices) {
                info("cuda device: %s | sm_%d%d | %.1f GiB", device.name.c_str(), device.major,
                     device.minor,
                     static_cast<double>(device.globalMemoryBytes) / (1024.0 * 1024.0 * 1024.0));
            }
            cudaDevicePresent = !cuda.devices.empty();
            if (!cudaDevicePresent) {
                if (requireGpu) {
                    fail("no CUDA devices enumerated");
                } else {
                    warn("no CUDA devices enumerated");
                }
            }
        }

        if (cudaDevicePresent && nvidiaVulkanPresent) {
            const auto match = interop::matchCudaVulkanDevices();
            if (match.matched) {
                ok("CUDA/Vulkan device match: %s (%s)", match.vulkanName.c_str(),
                   match.cudaUuid.c_str());
            } else if (requireGpu) {
                fail("CUDA/Vulkan device UUID mismatch (cuda %s, vulkan %s)", match.cudaUuid.c_str(),
                     match.vulkanUuid.c_str());
            } else {
                warn("CUDA/Vulkan device UUID mismatch (cuda %s, vulkan %s)",
                     match.cudaUuid.c_str(), match.vulkanUuid.c_str());
            }
        }
    }

    std::printf("--------------------------------------------------------------\n");
    std::printf("%d failure(s), %d warning(s)\n", g_failures, g_warnings);
    std::printf("RESULT: %s\n\n", g_failures == 0 ? "PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}

}  // namespace app
