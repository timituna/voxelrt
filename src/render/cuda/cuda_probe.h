#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace render::cuda {

struct CudaDeviceProbe {
    std::string name;
    int major = 0;
    int minor = 0;
    size_t globalMemoryBytes = 0;
    std::array<uint8_t, 16> uuid{};
};

struct CudaProbeReport {
    bool driverAvailable = false;
    bool runtimeAvailable = false;
    int driverVersion = 0;
    int runtimeVersion = 0;
    std::string error;
    std::vector<CudaDeviceProbe> devices;
};

CudaProbeReport probeCuda();

}  // namespace render::cuda
