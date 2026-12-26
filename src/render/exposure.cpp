#include "render/exposure.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace vx::render {

void AutomaticExposure::add(std::span<const float> places, const CameraEffects& effects, float seconds) {
    if (places.empty()) return;
    // Neither the darkest corners nor a lamp or the sun decide.
    sorted_.assign(places.begin(), places.end());
    std::ranges::sort(sorted_);
    const auto first = sorted_.begin() + std::ptrdiff_t(sorted_.size() / 4), last = sorted_.end() - std::ptrdiff_t(sorted_.size() / 12);
    const float mean = std::accumulate(first, last, 0.0f) / float(last - first);
    constexpr float kMiddle = 0.18f; // so bright is the mean of an ordinary picture
    const float wanted = std::clamp(kMiddle * std::exp2(-mean), std::min(effects.lowestExposure, effects.highestExposure), effects.highestExposure);
    if (isNew_) value_ = wanted;
    isNew_ = false;
    // Eyes get used to light faster than to the dark.
    const float speed = effects.exposureSpeed * (wanted < value_ ? 3.0f : 1.2f);
    value_ = std::exp2(std::lerp(std::log2(value_), std::log2(wanted), 1.0f - std::exp(-speed * std::max(seconds, 0.0f))));
}

} // namespace vx::render
