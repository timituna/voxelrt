// CUDA renderer for the cube engine: one thread per pixel, shading shared with
// the CPU renderer through engine/cube_trace.h. World data (occupancy bits,
// position->cube table, cubes, materials) lives on the device and is
// re-uploaded only when World::version() changes.
#include <cuda_runtime.h>

#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

#include "engine/cube_renderer.h"
#include "engine/cube_trace.h"
#include "vrt/camera.h"

namespace vxe {
namespace {

__global__ void renderKernel(WorldView view, vrt::Camera camera, ShadeSettings settings,
                             uint32_t width, uint32_t height, uint8_t* out, uint32_t pitch) {
    const uint32_t x = blockIdx.x * blockDim.x + threadIdx.x;
    const uint32_t y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= width || y >= height) return;
    const vrt::Ray ray =
        vrt::cameraRay(camera, static_cast<float>(x), static_cast<float>(y), width, height);
    writePixel(out + static_cast<size_t>(y) * pitch + static_cast<size_t>(x) * 4,
               radiance(view, ray, settings, y * width + x), view.environment.exposure);
}

void check(cudaError_t err, const char* what) {
    if (err == cudaSuccess) return;
    cudaGetLastError();
    throw std::runtime_error(std::string(what) + ": " + cudaGetErrorString(err));
}

// Grow-only device buffer.
struct DeviceBuffer {
    void* ptr = nullptr;
    size_t capacity = 0;

    void upload(const void* src, size_t bytes, cudaStream_t stream) {
        if (bytes == 0) return;
        if (bytes > capacity) {
            if (ptr != nullptr) cudaFree(ptr);
            ptr = nullptr;
            check(cudaMalloc(&ptr, bytes), "cudaMalloc");
            capacity = bytes;
        }
        check(cudaMemcpyAsync(ptr, src, bytes, cudaMemcpyHostToDevice, stream), "upload");
    }
    void release() {
        if (ptr != nullptr) cudaFree(ptr);
        ptr = nullptr;
        capacity = 0;
    }
};

class CudaCubeRenderer final : public vrt::IRenderer {
public:
    explicit CudaCubeRenderer(const World& world) : world_(world) {}

    ~CudaCubeRenderer() override {
        grid_.release();
        keys_.release();
        values_.release();
        cubes_.release();
        materials_.release();
        out_.release();
        if (stream_ != nullptr) cudaStreamDestroy(stream_);
    }

    bool initialize(std::string& error) {
        int count = 0;
        cudaError_t err = cudaGetDeviceCount(&count);
        if (err != cudaSuccess || count == 0) {
            error = err != cudaSuccess ? cudaGetErrorString(err) : "no CUDA device";
            cudaGetLastError();
            return false;
        }
        err = cudaSetDevice(0);
        if (err == cudaSuccess) err = cudaStreamCreateWithFlags(&stream_, cudaStreamNonBlocking);
        if (err != cudaSuccess) {
            error = cudaGetErrorString(err);
            cudaGetLastError();
            return false;
        }
        try {
            syncWorld();
            check(cudaStreamSynchronize(stream_), "initial upload");
        } catch (const std::exception& e) {
            error = e.what();
            return false;
        }
        return true;
    }

    const char* name() const override { return "cube-cuda"; }

    void resize(uint32_t, uint32_t) override {}

    void render(const vrt::FrameParams& params, vrt::RenderTarget& target) override {
        if (target.data == nullptr || target.width == 0 || target.height == 0) {
            throw std::runtime_error("invalid render target");
        }
        syncWorld();
        const dim3 block(16, 8, 1);
        const dim3 grid((target.width + block.x - 1) / block.x,
                        (target.height + block.y - 1) / block.y, 1);
        const ShadeSettings settings{};
        if (target.space == vrt::MemorySpace::Device) {
            renderKernel<<<grid, block, 0, stream_>>>(deviceView_, params.camera, settings,
                                                      target.width, target.height,
                                                      static_cast<uint8_t*>(target.data),
                                                      target.pitch);
            check(cudaGetLastError(), "renderKernel launch");
            return;
        }
        const uint32_t pitch = target.width * 4;
        const size_t bytes = static_cast<size_t>(pitch) * target.height;
        if (bytes > out_.capacity) {
            out_.release();
            check(cudaMalloc(&out_.ptr, bytes), "cudaMalloc output");
            out_.capacity = bytes;
        }
        renderKernel<<<grid, block, 0, stream_>>>(deviceView_, params.camera, settings,
                                                  target.width, target.height,
                                                  static_cast<uint8_t*>(out_.ptr), pitch);
        check(cudaGetLastError(), "renderKernel launch");
        check(cudaMemcpy2DAsync(target.data, target.pitch, out_.ptr, pitch, pitch, target.height,
                                cudaMemcpyDeviceToHost, stream_),
              "download frame");
        check(cudaStreamSynchronize(stream_), "renderKernel");
    }

private:
    void syncWorld() {
        if (uploadedVersion_ == world_.version()) return;
        const auto& bits = world_.gridBits();
        const auto& keys = world_.tableKeys();
        const auto& values = world_.tableValues();
        const auto& cubes = world_.cubes();
        const auto& materials = world_.materials();
        grid_.upload(bits.data(), bits.size() * sizeof(uint32_t), stream_);
        keys_.upload(keys.data(), keys.size() * sizeof(uint64_t), stream_);
        values_.upload(values.data(), values.size() * sizeof(uint32_t), stream_);
        cubes_.upload(cubes.data(), cubes.size() * sizeof(Cube), stream_);
        materials_.upload(materials.data(), materials.size() * sizeof(Material), stream_);
        // The host vectors must stay alive until the async copies finish.
        check(cudaStreamSynchronize(stream_), "world upload");

        deviceView_ = world_.view();
        deviceView_.grid.bits = static_cast<const uint32_t*>(grid_.ptr);
        deviceView_.table.keys = static_cast<const uint64_t*>(keys_.ptr);
        deviceView_.table.values = static_cast<const uint32_t*>(values_.ptr);
        deviceView_.cubes = static_cast<const Cube*>(cubes_.ptr);
        deviceView_.materials = static_cast<const Material*>(materials_.ptr);
        uploadedVersion_ = world_.version();
    }

    const World& world_;
    WorldView deviceView_{};
    DeviceBuffer grid_;
    DeviceBuffer keys_;
    DeviceBuffer values_;
    DeviceBuffer cubes_;
    DeviceBuffer materials_;
    DeviceBuffer out_;
    cudaStream_t stream_ = nullptr;
    uint64_t uploadedVersion_ = 0;
};

}  // namespace

std::unique_ptr<vrt::IRenderer> makeCudaCubeRenderer(const World& world, std::string& error) {
    auto renderer = std::make_unique<CudaCubeRenderer>(world);
    if (!renderer->initialize(error)) return nullptr;
    return renderer;
}

}  // namespace vxe
