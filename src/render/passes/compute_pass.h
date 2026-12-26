// What the passes of the renderer have in common (design v4 12.1): one shader each, one small descriptor set with their
// images and buffers, and pipelines for the variants that are needed. Barriers follow from what each pass says it does.
#pragma once

#include "core/gpu_shared.h"
#include "gpu/resources.h"
#include "gpu/shader.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <future>
#include <initializer_list>
#include <map>
#include <span>
#include <vector>

namespace vx::render {

// The ids of the constants that several shaders have, see common.glsl and integrator.glsl. Those of one pass come after them.
enum class SpecId : uint32_t { Transparency, Water, Particles, Reflections, BlurryReflections, SurfaceShadows, FirstOfPass };
// The value of each constant, by its id.
using Variant = std::vector<uint32_t>;

class Barriers;

// Something on the GPU that passes write and others read.
class Tracked {
    friend class Barriers;
    uint64_t written_ = 0, read_ = 0; // in which stretch between two barriers
};
struct RenderImage : Tracked {
    gpu::Image image;
};
struct RenderBuffer : Tracked {
    gpu::Buffer buffer;
};

enum class As : uint8_t { Read, Write, ReadWrite, Sampled, BufferRead, BufferWrite, BufferReadWrite };

struct Use { // of one image or buffer by one pass
    Use(RenderImage& used, As how) : tracked(&used), view(used.image.view()), as(how) {}
    Use(RenderBuffer& used, As how) : tracked(&used), buffer(used.buffer.handle()), as(how) {}
    Tracked* tracked;
    VkImageView view = VK_NULL_HANDLE;
    VkBuffer buffer = VK_NULL_HANDLE;
    As as;
};

// Adds a barrier before a pass if, and only if, it uses something that an earlier one has written, or writes something that
// an earlier one has read. All passes are compute shaders, so one barrier covers everything that came before it.
class Barriers {
public:
    void before(VkCommandBuffer cmd, std::span<const Use> uses);

private:
    uint64_t stretch_ = 1;
};

class ComputePass {
public:
    // `name` is that of the shader, <name>.comp.spv, and in the Stats panel. `isTracing`: it looks at the scene, so it has
    // variants for what is in it.
    ComputePass(gpu::Context& context, VkDescriptorSetLayout sceneLayout, const std::filesystem::path& shaderDir, const char* name,
                std::initializer_list<As> bindings, bool isTracing, const char* shader = nullptr);

    const char* name() const { return name_; }

    // Starts to compile the pipeline if there is none yet. True: it is ready.
    bool request(const Variant& variant);
    void finishCompiling(); // waits. Throws gpu::Error if a shader is broken
    // Development builds: compiles everything again if the file has changed. Waits for the GPU.
    bool reloadIfChanged();

    // When images were replaced, and the GPU does not use them any more.
    void forgetSets();

    // Binds everything. The scene has to be bound with layout() before.
    void bind(VkCommandBuffer cmd, const Variant& variant, std::span<const Use> uses);
    void setStep(VkCommandBuffer cmd, const gpu::Step& step) const;
    void dispatch(VkCommandBuffer cmd, glm::uvec2 pixels) const; // one invocation for each
    VkPipelineLayout layout() const { return layout_.get(); }

private:
    Variant own(const Variant& variant) const; // without what makes no difference here
    gpu::UniquePipeline compile(const Variant& variant) const;
    VkDescriptorSet setFor(std::span<const Use> uses);

    gpu::Context& context_;
    const char* name_;
    std::filesystem::path file_;
    std::filesystem::file_time_type time_{};
    std::vector<As> bindings_;
    bool isTracing_;
    gpu::UniqueSampler sampler_; // for As::Sampled: between pixels, and not beyond the edges
    gpu::UniqueDescriptorSetLayout setLayout_;
    gpu::UniquePipelineLayout layout_;
    std::vector<gpu::UniqueDescriptorPool> pools_;
    uint32_t setsLeft_ = 0; // in the last pool
    std::map<std::vector<uint64_t>, VkDescriptorSet> sets_; // by what they contain
    std::map<Variant, gpu::UniquePipeline> pipelines_;
    std::map<Variant, std::future<gpu::UniquePipeline>> compiling_;
};

} // namespace vx::render
