#pragma once
#include <memory>
#include <string>

#include "vrt/renderer.h"
#include "vxe/world.h"

// Renderers for the cube engine. Both keep a reference to the World (it must
// outlive them) and pick up changes through World::version().
namespace vxe {

std::unique_ptr<vrt::IRenderer> makeCpuCubeRenderer(const World& world);

// Returns nullptr and fills `error` when no usable CUDA device is present.
std::unique_ptr<vrt::IRenderer> makeCudaCubeRenderer(const World& world, std::string& error);

}  // namespace vxe
