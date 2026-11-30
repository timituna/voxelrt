// CUDA backend for the voxel renderer. Shares traversal/shading with the CPU
// renderer through render/voxel_trace.h.
#include "render/cuda/cuda_voxel_renderer.h"

#include <cuda_runtime.h>

#include <cstdio>
#include <stdexcept>
#include <utility>

#include "render/voxel_trace.h"

namespace {

__global__ void renderKernel(vrt::SceneView view, vrt::Camera camera, uint32_t width,
                             uint32_t height, uint8_t* out, uint32_t pitch) {
    const uint32_t x = blockIdx.x * blockDim.x + threadIdx.x;
    const uint32_t y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= width || y >= height) return;
    const vrt::Ray ray =
        vrt::cameraRay(camera, static_cast<float>(x), static_cast<float>(y), width, height);
    const vrt::VoxelHit hit = vrt::traceVoxels(view, ray, 4096.0f);
    const vrt::Vec3 color =
        hit.hit ? vrt::shadeSurface(view, hit, ray) : vrt::skyColor(view, ray.direction);
    uint8_t* pixel = out + static_cast<size_t>(y) * pitch + static_cast<size_t>(x) * 4;
    pixel[0] = vrt::toSrgb8(color.x);
    pixel[1] = vrt::toSrgb8(color.y);
    pixel[2] = vrt::toSrgb8(color.z);
    pixel[3] = 255;
}

class CudaVoxelRenderer final : public vrt::IRenderer {
public:
    explicit CudaVoxelRenderer(vrt::Scene scene) : scene_(std::move(scene)) {}

    ~CudaVoxelRenderer() override {
        if (stream_ != nullptr) cudaStreamDestroy(stream_);
        if (deviceCells_ != nullptr) cudaFree(deviceCells_);
        if (deviceOut_ != nullptr) cudaFree(deviceOut_);
    }

    bool initialize(std::string& error) {
        cudaError_t err = cudaSetDevice(0);
        if (err != cudaSuccess) {
            error = cudaGetErrorString(err);
            return false;
        }
        deviceView_ = scene_.view();
        const size_t cellsBytes = scene_.cells.size();
        err = cudaMalloc(&deviceCells_, cellsBytes);
        if (err != cudaSuccess) {
            error = cudaGetErrorString(err);
            return false;
        }
        err = cudaMemcpy(deviceCells_, scene_.cells.data(), cellsBytes, cudaMemcpyHostToDevice);
        if (err != cudaSuccess) {
            error = cudaGetErrorString(err);
            return false;
        }
        deviceView_.cells = static_cast<const uint8_t*>(deviceCells_);
        err = cudaStreamCreateWithFlags(&stream_, cudaStreamNonBlocking);
        if (err != cudaSuccess) {
            error = cudaGetErrorString(err);
            return false;
        }
        initialized_ = true;
        return true;
    }

    const char* name() const override { return "cuda-dda"; }

    void resize(uint32_t width, uint32_t height) override {
        width_ = width;
        height_ = height;
        ensureOutputBuffer(width, height, width * 4);
    }

    void render(const vrt::FrameParams& params, vrt::RenderTarget& target) override {
        if (!initialized_) throw std::runtime_error("cuda renderer not initialized");
        if (target.data == nullptr || target.width == 0 || target.height == 0) {
            throw std::runtime_error("invalid render target");
        }
        const dim3 block(16, 16, 1);
        const dim3 grid((target.width + block.x - 1) / block.x,
                        (target.height + block.y - 1) / block.y, 1);
        if (target.space == vrt::MemorySpace::Device) {
            renderKernel<<<grid, block, 0, stream_>>>(deviceView_, params.camera, target.width,
                                                      target.height,
                                                      static_cast<uint8_t*>(target.data),
                                                      target.pitch);
            return;
        }
        ensureOutputBuffer(target.width, target.height, target.width * 4);
        renderKernel<<<grid, block, 0, stream_>>>(deviceView_, params.camera, target.width,
                                                  target.height, deviceOut_, width_ * 4);
        cudaError_t err = cudaGetLastError();
        if (err == cudaSuccess) {
            err = cudaMemcpy2DAsync(target.data, target.pitch, deviceOut_, width_ * 4, width_ * 4,
                                    target.height, cudaMemcpyDeviceToHost, stream_);
        }
        if (err == cudaSuccess) err = cudaStreamSynchronize(stream_);
        if (err != cudaSuccess) {
            char message[256];
            std::snprintf(message, sizeof(message), "cuda render failed: %s", cudaGetErrorString(err));
            cudaGetLastError();
            throw std::runtime_error(message);
        }
    }

private:
    void ensureOutputBuffer(uint32_t width, uint32_t height, uint32_t pitch) {
        const size_t needed = static_cast<size_t>(pitch) * height;
        if (deviceOut_ != nullptr && needed <= outputBytes_) return;
        if (deviceOut_ != nullptr) cudaFree(deviceOut_);
        deviceOut_ = nullptr;
        if (cudaMalloc(&deviceOut_, needed) != cudaSuccess) {
            cudaGetLastError();
            throw std::runtime_error("cudaMalloc failed for output buffer");
        }
        outputBytes_ = needed;
    }

    vrt::Scene scene_;
    vrt::SceneView deviceView_{};
    void* deviceCells_ = nullptr;
    uint8_t* deviceOut_ = nullptr;
    size_t outputBytes_ = 0;
    cudaStream_t stream_ = nullptr;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    bool initialized_ = false;
};

}  // namespace

namespace render {

std::unique_ptr<vrt::IRenderer> makeCudaVoxelRenderer(const vrt::Scene& scene, std::string& error) {
    auto renderer = std::make_unique<CudaVoxelRenderer>(scene);
    if (!renderer->initialize(error)) return nullptr;
    return renderer;
}

}  // namespace render
