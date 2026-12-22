// SPIR-V modules and compute pipelines.
#pragma once

#include "gpu/context.h"

#include <cstdint>
#include <filesystem>
#include <span>

namespace vx::gpu {

UniqueShaderModule loadShaderModule(const Context& context, const std::filesystem::path& spirv);

struct SpecConstant {
    uint32_t id;
    uint32_t value; // bool constants take 0 or 1
};

UniquePipeline createComputePipeline(const Context& context, VkPipelineLayout layout, VkShaderModule module,
                                     std::span<const SpecConstant> constants, const char* name);

} // namespace vx::gpu
