// GPU time per pass from timestamp queries (design F10: performance is judged by these, not by fps).
#pragma once

#include "gpu/context.h"
#include "gpu/frame_ring.h"

#include <array>
#include <vector>

namespace vx::gpu {

struct PassTime {
    const char* name; // string literal
    double ms;
};

class GpuTimer {
public:
    explicit GpuTimer(Context& context);

    // Results of the frame that last used this slot: one for each name, in the order in which they came first. Call after
    // its fence has signalled.
    std::vector<PassTime> collect(uint32_t slot);

    void begin(VkCommandBuffer cmd, uint32_t slot);                   // start of the frame
    void endPass(VkCommandBuffer cmd, uint32_t slot, const char* name); // time since the previous mark

private:
    static constexpr uint32_t kMaxMarks = 256;
    struct Slot {
        UniqueQueryPool pool;
        std::vector<const char*> passes;
        bool pending = false;
    };
    void write(VkCommandBuffer cmd, Slot& slot, uint32_t query);

    Context& context_;
    bool enabled_;
    std::array<Slot, kFramesInFlight> slots_;
};

} // namespace vx::gpu
