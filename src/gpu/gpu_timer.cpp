#include "gpu/gpu_timer.h"

#include <algorithm>
#include <cstring>
#include <format>

namespace vx::gpu {

GpuTimer::GpuTimer(Context& context) : context_(context), enabled_(context.deviceReport().timestamps) {
    if (!enabled_) return;
    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        VkQueryPoolCreateInfo info{.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        info.queryType = VK_QUERY_TYPE_TIMESTAMP;
        info.queryCount = kMaxMarks;
        VkQueryPool pool = VK_NULL_HANDLE;
        check(vkCreateQueryPool(context.device(), &info, nullptr, &pool), "create query pool");
        slots_[i].pool = UniqueQueryPool(context.device(), pool);
        context.setName(VK_OBJECT_TYPE_QUERY_POOL, pool, std::format("frame {} timestamps", i));
    }
}

std::vector<PassTime> GpuTimer::collect(uint32_t index) {
    Slot& slot = slots_[index];
    if (!slot.pending || slot.passes.empty()) return {};
    slot.pending = false;

    std::array<uint64_t, kMaxMarks> ticks{};
    const uint32_t count = static_cast<uint32_t>(slot.passes.size()) + 1;
    const VkResult result =
        vkGetQueryPoolResults(context_.device(), slot.pool.get(), 0, count, sizeof(uint64_t) * count, ticks.data(),
                              sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);
    if (result == VK_NOT_READY) return {};
    check(result, "read timestamps");

    std::vector<PassTime> times;
    for (uint32_t i = 0; i + 1 < count; ++i) {
        const double ticksSpent = ticks[i + 1] > ticks[i] ? static_cast<double>(ticks[i + 1] - ticks[i]) : 0.0;
        const double ms = ticksSpent * static_cast<double>(context_.limits().timestampPeriod) * 1e-6;
        const auto same = std::find_if(times.begin(), times.end(), [&](const PassTime& t) { return std::strcmp(t.name, slot.passes[i]) == 0; });
        if (same == times.end()) times.push_back({slot.passes[i], ms});
        else same->ms += ms;
    }
    return times;
}

void GpuTimer::write(VkCommandBuffer cmd, Slot& slot, uint32_t query) {
    vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, slot.pool.get(), query);
}

void GpuTimer::begin(VkCommandBuffer cmd, uint32_t index) {
    if (!enabled_) return;
    Slot& slot = slots_[index];
    slot.passes.clear();
    slot.pending = true;
    vkCmdResetQueryPool(cmd, slot.pool.get(), 0, kMaxMarks);
    write(cmd, slot, 0);
}

void GpuTimer::endPass(VkCommandBuffer cmd, uint32_t index, const char* name) {
    if (!enabled_) return;
    Slot& slot = slots_[index];
    if (slot.passes.size() + 1 >= kMaxMarks) return; // its time counts for the next one
    slot.passes.push_back(name);
    write(cmd, slot, static_cast<uint32_t>(slot.passes.size()));
}

} // namespace vx::gpu
