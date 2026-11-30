#pragma once
#include <memory>
#include <string>

#include "vrt/renderer.h"
#include "vrt/scene.h"

namespace render {

// Returns nullptr and fills `error` when no usable CUDA device is present.
std::unique_ptr<vrt::IRenderer> makeCudaVoxelRenderer(const vrt::Scene& scene, std::string& error);

}  // namespace render
