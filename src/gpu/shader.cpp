#include "gpu/shader.h"

#include <format>
#include <fstream>
#include <vector>

namespace vx::gpu {

UniqueShaderModule loadShaderModule(const Context& context, const std::filesystem::path& spirv) {
    std::ifstream file(spirv, std::ios::binary | std::ios::ate);
    if (!file) throw Error(std::format("cannot open shader {}", spirv.string()));
    const std::streamsize size = file.tellg();
    std::vector<uint32_t> code(static_cast<std::size_t>(size) / sizeof(uint32_t));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(code.data()), static_cast<std::streamsize>(code.size() * sizeof(uint32_t)));
    constexpr uint32_t kSpirvMagic = 0x07230203;
    if (!file || size % 4 != 0 || code.empty() || code[0] != kSpirvMagic)
        throw Error(std::format("{} is not a SPIR-V module", spirv.string()));

    VkShaderModuleCreateInfo info{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = code.size() * sizeof(uint32_t);
    info.pCode = code.data();
    VkShaderModule module = VK_NULL_HANDLE;
    check(vkCreateShaderModule(context.device(), &info, nullptr, &module), "create shader module");
    context.setName(VK_OBJECT_TYPE_SHADER_MODULE, module, spirv.filename().string());
    return {context.device(), module};
}

UniquePipeline createComputePipeline(const Context& context, VkPipelineLayout layout, VkShaderModule module,
                                     std::span<const SpecConstant> constants, const char* name) {
    std::vector<VkSpecializationMapEntry> entries;
    for (std::size_t i = 0; i < constants.size(); ++i) {
        const auto offset = static_cast<uint32_t>(i * sizeof(SpecConstant) + offsetof(SpecConstant, value));
        entries.push_back({constants[i].id, offset, sizeof(uint32_t)});
    }
    VkSpecializationInfo specialization{};
    specialization.mapEntryCount = static_cast<uint32_t>(entries.size());
    specialization.pMapEntries = entries.data();
    specialization.dataSize = constants.size_bytes();
    specialization.pData = constants.data();

    VkComputePipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = module;
    info.stage.pName = "main";
    info.stage.pSpecializationInfo = &specialization;
    info.layout = layout;
    VkPipeline pipeline = VK_NULL_HANDLE;
    check(vkCreateComputePipelines(context.device(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline),
          "create compute pipeline");
    context.setName(VK_OBJECT_TYPE_PIPELINE, pipeline, name);
    return {context.device(), pipeline};
}

} // namespace vx::gpu
