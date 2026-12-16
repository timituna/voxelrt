// src/render/extract.cpp
#include "render/extract.h"
#include "core/world.h"
#include <algorithm>
#include <cstring>

namespace vx::render {

SceneView extract(World& world) {
    SceneView out;
    const auto& reg = world.registry();

    // 1. Environment
    for (auto [e, env] : reg.view<Environment>(entt::exclude<Disabled>).each()) {
        out.scene.skyTop    = env.skyTop;
        out.scene.skyBottom = env.skyBottom;
        out.scene.ambient   = env.ambient;
        out.scene.maxSteps  = env.maxSteps;
        break;
    }

    // 2. ActiveCamera
    for (auto [e, cam, wt] : reg.view<Camera, WorldTransform, ActiveCamera>(entt::exclude<Disabled>).each()) {
        out.camPos      = glm::vec3(wt.worldFromLocal[3]);
        out.camRight    = glm::normalize(glm::vec3(wt.worldFromLocal[0]));
        out.camUp       = glm::normalize(glm::vec3(wt.worldFromLocal[1]));
        out.camForward  = -glm::normalize(glm::vec3(wt.worldFromLocal[2]));
        out.fovY        = cam.fovY;
        out.maxDistance = cam.maxDistance;
        break;
    }

    // 3. SunLight
    out.scene.sunDirection = glm::normalize(glm::vec3(0.4f, 0.85f, 0.35f));
    out.scene.sunColor     = glm::vec3(1.0f, 0.96f, 0.90f);
    out.scene.sunIntensity = 3.0f;
    for (auto [e, sun, wt] : reg.view<SunLight, WorldTransform>(entt::exclude<Disabled>).each()) {
        out.scene.sunDirection = -glm::normalize(glm::vec3(wt.worldFromLocal[2]));
        out.scene.sunColor     = sun.color;
        out.scene.sunIntensity = sun.intensity;
        break;
    }

    // 4. Nearest PointLights (up to kMaxPointLights)
    struct LightCandidate { float distSq; gpu::PointLight data; };
    std::vector<LightCandidate> lights;
    for (auto [e, pl, wt] : reg.view<PointLight, WorldTransform>(entt::exclude<Disabled>).each()) {
        glm::vec3 pos = glm::vec3(wt.worldFromLocal[3]);
        float d2 = glm::dot(pos - out.camPos, pos - out.camPos);
        lights.push_back({d2, {pos, pl.intensity, pl.color, pl.range}});
    }
    std::sort(lights.begin(), lights.end(), [](const auto& a, const auto& b) { return a.distSq < b.distSq; });
    out.scene.pointLightCount = static_cast<uint32_t>(std::min<size_t>(lights.size(), gpu::kMaxPointLights));
    for (uint32_t i = 0; i < out.scene.pointLightCount; ++i) {
        out.pointLights[i] = lights[i].data;
    }

    // 5. VoxelModelRef entities & dirty chunk draining
    for (auto [e, ref, wt] : reg.view<VoxelModelRef, WorldTransform>(entt::exclude<Disabled>).each()) {
        if (out.models.size() >= gpu::kMaxModels) break;
        auto handle = world.assets().find(ref.model);
        VoxelModel* model = world.assets().get(handle);
        if (!model) continue;

        out.volumeCapacity = model->capacity;
        gpu::ModelInstance inst{};
        inst.worldFromLocal = wt.worldFromLocal;
        inst.localFromWorld = glm::inverse(wt.worldFromLocal);
        inst.dims           = model->dims;
        inst.cellSize       = model->cellSize;
        inst.atlasOffset    = {0, 0, 0};
        inst.entityIndex    = static_cast<uint32_t>(entt::to_integral(e));
        for (uint32_t m = 0; m < gpu::kMaterialCount; ++m) {
            inst.palette[m] = model->palette[m];
        }
        out.models.push_back(inst);

        // Drain dirty chunks
        glm::uvec3 brickDims = (model->capacity + gpu::kBrick - 1u) / gpu::kBrick;
        for (ChunkCoord cc : model->dirtyChunks) {
            glm::uvec3 cMin = glm::uvec3(cc.x, cc.y, cc.z) * gpu::kEditChunk;
            if (cMin.x >= model->dims.x || cMin.y >= model->dims.y || cMin.z >= model->dims.z) continue;
            glm::uvec3 cMax = glm::min(cMin + gpu::kEditChunk, model->dims);
            glm::uvec3 ext  = cMax - cMin;

            DirtyChunkUpload up;
            up.coord  = cc;
            up.extent = ext;
            up.cellBytes.resize(size_t(ext.x) * ext.y * ext.z);
            for (uint32_t z = 0; z < ext.z; ++z)
                for (uint32_t y = 0; y < ext.y; ++y)
                    std::memcpy(&up.cellBytes[size_t(ext.x) * (y + size_t(ext.y) * z)],
                                &model->cells[model->cellIndex(cMin.x, cMin.y + y, cMin.z + z)],
                                ext.x);

            up.brickOffset = cMin / gpu::kBrick;
            up.brickExtent = (ext + gpu::kBrick - 1u) / gpu::kBrick;
            up.occupancyBytes.resize(size_t(up.brickExtent.x) * up.brickExtent.y * up.brickExtent.z);
            for (uint32_t bz = 0; bz < up.brickExtent.z; ++bz)
                for (uint32_t by = 0; by < up.brickExtent.y; ++by)
                    for (uint32_t bx = 0; bx < up.brickExtent.x; ++bx) {
                        size_t srcIdx = (up.brickOffset.x + bx) + brickDims.x * ((up.brickOffset.y + by) + brickDims.y * (up.brickOffset.z + bz));
                        size_t dstIdx = bx + up.brickExtent.x * (by + up.brickExtent.y * bz);
                        up.occupancyBytes[dstIdx] = model->occupancy[srcIdx];
                    }

            out.dirtyUploads.push_back(std::move(up));
        }
        model->dirtyChunks.clear();
    }
    out.scene.modelCount = static_cast<uint32_t>(out.models.size());
    return out;
}

} // namespace vx::render