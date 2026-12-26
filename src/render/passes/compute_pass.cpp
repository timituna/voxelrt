#include "render/passes/compute_pass.h"

#include "core/log.h"
#include "gpu/barrier.h"

#include <algorithm>
#include <chrono>
#include <string>

namespace vx::render {
namespace {

constexpr uint32_t kSetsPerPool = 16;

constexpr bool isBuffer(As as) { return as == As::BufferRead || as == As::BufferWrite || as == As::BufferReadWrite; }
constexpr bool reads(As as) { return as != As::Write && as != As::BufferWrite; }
constexpr bool writes(As as) { return as == As::Write || as == As::ReadWrite || as == As::BufferWrite || as == As::BufferReadWrite; }
constexpr VkDescriptorType typeOf(As as) {
    return isBuffer(as) ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : as == As::Sampled ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
}

} // namespace

void Barriers::before(VkCommandBuffer cmd, std::span<const Use> uses) {
    const bool isNeeded = std::any_of(uses.begin(), uses.end(), [&](const Use& use) {
        return use.tracked->written_ == stretch_ || (writes(use.as) && use.tracked->read_ == stretch_);
    });
    if (isNeeded) {
        gpu::memoryBarrier(cmd, {VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT},
                           {VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT});
        ++stretch_;
    }
    for (const Use& use : uses) {
        if (reads(use.as)) use.tracked->read_ = stretch_;
        if (writes(use.as)) use.tracked->written_ = stretch_;
    }
}

ComputePass::ComputePass(gpu::Context& context, VkDescriptorSetLayout sceneLayout, const std::filesystem::path& shaderDir, const char* name,
                         std::initializer_list<As> bindings, bool isTracing, const char* shader)
    : context_(context), name_(name), file_(shaderDir / (std::string(shader ? shader : name) + ".comp.spv")), bindings_(bindings), isTracing_(isTracing) {
    gpu::loadShaderModule(context_, file_); // if it is missing or broken, say so now
    time_ = std::filesystem::last_write_time(file_);
    const VkDevice device = context_.device();

    VkSamplerCreateInfo samplerInfo{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    samplerInfo.magFilter = samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.addressModeU = samplerInfo.addressModeV = samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler sampler = VK_NULL_HANDLE;
    gpu::check(vkCreateSampler(device, &samplerInfo, nullptr, &sampler), "create sampler");
    sampler_ = gpu::UniqueSampler(device, sampler);

    std::vector<VkDescriptorSetLayoutBinding> layoutBindings;
    for (const As as : bindings_) layoutBindings.push_back({static_cast<uint32_t>(layoutBindings.size()), typeOf(as), 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
    VkDescriptorSetLayoutCreateInfo setInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    setInfo.bindingCount = static_cast<uint32_t>(layoutBindings.size());
    setInfo.pBindings = layoutBindings.data();
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    gpu::check(vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &setLayout), "create descriptor set layout");
    setLayout_ = gpu::UniqueDescriptorSetLayout(device, setLayout);
    context_.setName(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, setLayout, std::string(name) + " set layout");

    const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(gpu::Step)};
    const std::array<VkDescriptorSetLayout, 2> setLayouts{sceneLayout, setLayout};
    VkPipelineLayoutCreateInfo layoutInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = static_cast<uint32_t>(setLayouts.size());
    layoutInfo.pSetLayouts = setLayouts.data();
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &range;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    gpu::check(vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout), "create pipeline layout");
    layout_ = gpu::UniquePipelineLayout(device, layout);
    context_.setName(VK_OBJECT_TYPE_PIPELINE_LAYOUT, layout, std::string(name) + " pipeline layout");
}

Variant ComputePass::own(const Variant& variant) const {
    Variant result = variant;
    if (!isTracing_) std::fill_n(result.begin(), std::min(result.size(), std::size_t(SpecId::FirstOfPass)), 0u);
    return result;
}

gpu::UniquePipeline ComputePass::compile(const Variant& variant) const {
    const gpu::UniqueShaderModule module = gpu::loadShaderModule(context_, file_);
    std::vector<gpu::SpecConstant> constants;
    for (const uint32_t value : variant) constants.push_back({static_cast<uint32_t>(constants.size()), value});
    return gpu::createComputePipeline(context_, layout_.get(), module.get(), constants, name_);
}

bool ComputePass::request(const Variant& variant) {
    const Variant wanted = own(variant);
    if (pipelines_.contains(wanted)) return true;
    const auto found = compiling_.find(wanted);
    if (found == compiling_.end()) {
        compiling_.emplace(wanted, std::async(std::launch::async, [this, wanted] { return compile(wanted); }));
        return false;
    }
    if (found->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
    std::future<gpu::UniquePipeline> done = std::move(found->second);
    compiling_.erase(found);
    pipelines_.emplace(wanted, done.get());
    return true;
}

void ComputePass::finishCompiling() {
    while (!compiling_.empty()) {
        auto next = compiling_.extract(compiling_.begin());
        pipelines_.emplace(next.key(), next.mapped().get());
    }
}

bool ComputePass::reloadIfChanged() {
    std::error_code error;
    const auto time = std::filesystem::last_write_time(file_, error);
    if (error || time == time_) return false;
    time_ = time;
    try {
        finishCompiling();
        std::map<Variant, gpu::UniquePipeline> fresh;
        for (const auto& [variant, old] : pipelines_) fresh.emplace(variant, compile(variant));
        context_.waitIdle();
        pipelines_ = std::move(fresh);
    } catch (const gpu::Error& failure) {
        log::error("shader reload failed, keeping the old one: {}", failure.what());
        return false;
    }
    log::info("reloaded {}", file_.filename().string());
    return true;
}

void ComputePass::forgetSets() {
    sets_.clear();
    pools_.clear();
    setsLeft_ = 0;
}

VkDescriptorSet ComputePass::setFor(std::span<const Use> uses) {
    std::vector<uint64_t> key;
    for (const Use& use : uses) key.push_back(use.view ? reinterpret_cast<uint64_t>(use.view) : reinterpret_cast<uint64_t>(use.buffer));
    if (const auto known = sets_.find(key); known != sets_.end()) return known->second;

    const VkDevice device = context_.device();
    if (setsLeft_ == 0) {
        std::vector<VkDescriptorPoolSize> sizes;
        for (const As as : bindings_) sizes.push_back({typeOf(as), kSetsPerPool});
        VkDescriptorPoolCreateInfo info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        info.maxSets = kSetsPerPool;
        info.poolSizeCount = static_cast<uint32_t>(sizes.size());
        info.pPoolSizes = sizes.data();
        VkDescriptorPool pool = VK_NULL_HANDLE;
        gpu::check(vkCreateDescriptorPool(device, &info, nullptr, &pool), "create descriptor pool");
        pools_.emplace_back(device, pool);
        setsLeft_ = kSetsPerPool;
    }
    const VkDescriptorSetLayout layout = setLayout_.get();
    VkDescriptorSetAllocateInfo info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    info.descriptorPool = pools_.back().get();
    info.descriptorSetCount = 1;
    info.pSetLayouts = &layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    gpu::check(vkAllocateDescriptorSets(device, &info, &set), "allocate descriptor set");
    --setsLeft_;
    context_.setName(VK_OBJECT_TYPE_DESCRIPTOR_SET, set, std::string(name_) + " set");

    std::vector<VkDescriptorImageInfo> images(uses.size());
    std::vector<VkDescriptorBufferInfo> buffers(uses.size());
    std::vector<VkWriteDescriptorSet> writeInfos;
    for (std::size_t i = 0; i < uses.size(); ++i) {
        VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = set;
        write.dstBinding = static_cast<uint32_t>(i);
        write.descriptorCount = 1;
        write.descriptorType = typeOf(bindings_[i]);
        images[i] = {sampler_.get(), uses[i].view, VK_IMAGE_LAYOUT_GENERAL};
        buffers[i] = {uses[i].buffer, 0, VK_WHOLE_SIZE};
        if (isBuffer(bindings_[i])) write.pBufferInfo = &buffers[i];
        else write.pImageInfo = &images[i];
        writeInfos.push_back(write);
    }
    vkUpdateDescriptorSets(device, static_cast<uint32_t>(writeInfos.size()), writeInfos.data(), 0, nullptr);
    sets_.emplace(std::move(key), set);
    return set;
}

void ComputePass::bind(VkCommandBuffer cmd, const Variant& variant, std::span<const Use> uses) {
    if (uses.size() != bindings_.size()) throw gpu::Error(std::string(name_) + ": wrong number of images");
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.at(own(variant)).get());
    if (uses.empty()) return;
    const VkDescriptorSet set = setFor(uses);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout_.get(), 1, 1, &set, 0, nullptr);
}

void ComputePass::setStep(VkCommandBuffer cmd, const gpu::Step& step) const {
    vkCmdPushConstants(cmd, layout_.get(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(step), &step);
}

void ComputePass::dispatch(VkCommandBuffer cmd, glm::uvec2 pixels) const {
    const glm::uvec2 groups = (pixels + gpu::kLocalSize - 1u) / gpu::kLocalSize;
    vkCmdDispatch(cmd, groups.x, groups.y, 1);
}

} // namespace vx::render
