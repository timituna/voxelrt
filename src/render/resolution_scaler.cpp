#include "render/resolution_scaler.h"

#include <algorithm>
#include <cmath>

namespace vx::render {
namespace {

constexpr uint32_t kSlowFrames = 2, kFastFrames = 45;
constexpr float kReserve = 0.92f; // of the time: a frame that needs more is slow, because the next one may need a bit more

} // namespace

float ResolutionScaler::scale(const Limits& limits) const {
    const float lowest = std::min(limits.lowest, limits.highest);
    return std::clamp(scale_ == 0.0f ? limits.highest : scale_, lowest, limits.highest);
}

void ResolutionScaler::add(double gpuMs, float drawnWith, const Limits& limits) {
    const float now = scale(limits);
    if (std::abs(drawnWith - now) > 0.001f) return; // from before the last change
    const float budget = limits.targetMs * kReserve, ms = static_cast<float>(gpuMs);
    // What another scale would need: most of the time grows with the number of pixels.
    const auto fits = [&](float scale) { return ms * (scale * scale) / (now * now) <= budget; };
    slow_ = ms > budget ? slow_ + 1 : 0;
    const float next = std::min(now + kStep, limits.highest);
    fast_ = next > now && fits(next + kStep * 0.5f) ? fast_ + 1 : 0;
    if (slow_ >= kSlowFrames) {
        const float needed = now * std::sqrt(budget / ms);
        scale_ = std::max(std::floor(needed / kStep + 0.01f) * kStep, std::min(limits.lowest, limits.highest));
        slow_ = fast_ = 0;
    } else if (fast_ >= kFastFrames) {
        scale_ = next;
        slow_ = fast_ = 0;
    }
}

} // namespace vx::render
