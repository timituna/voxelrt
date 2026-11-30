#pragma once
#include <memory>

#include "vrt/presenter.h"

namespace present::vk {

// M2: Vulkan presenter fed by the CUDA->Vulkan interop frame ring.
std::unique_ptr<vrt::IPresenter> makeVulkanPresenter();

}  // namespace present::vk
