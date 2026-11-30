#include "render/cuda/cuda_probe.h"

#include <cuda_runtime.h>

namespace render::cuda {

CudaProbeReport probeCuda() {
    CudaProbeReport report;
    cudaError_t err = cudaDriverGetVersion(&report.driverVersion);
    if (err != cudaSuccess) {
        report.error = cudaGetErrorString(err);
        return report;
    }
    report.driverAvailable = true;
    cudaRuntimeGetVersion(&report.runtimeVersion);

    int deviceCount = 0;
    err = cudaGetDeviceCount(&deviceCount);
    if (err != cudaSuccess) {
        report.error = cudaGetErrorString(err);
        cudaGetLastError();
        return report;
    }
    report.runtimeAvailable = true;
    for (int i = 0; i < deviceCount; ++i) {
        cudaDeviceProp props{};
        if (cudaGetDeviceProperties(&props, i) != cudaSuccess) {
            cudaGetLastError();
            continue;
        }
        CudaDeviceProbe device;
        device.name = props.name;
        device.major = props.major;
        device.minor = props.minor;
        device.globalMemoryBytes = props.totalGlobalMem;
        for (int b = 0; b < 16; ++b) {
            device.uuid[static_cast<size_t>(b)] = static_cast<uint8_t>(props.uuid.bytes[b]);
        }
        report.devices.push_back(std::move(device));
    }
    cudaGetLastError();
    return report;
}

}  // namespace render::cuda
