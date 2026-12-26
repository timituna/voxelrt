#include "render/blue_noise.h"

#include "core/gpu_shared.h"

#include <algorithm>
#include <cmath>

namespace vx::render {
namespace {

constexpr int kSize = int(gpu::kBlueNoiseSize), kCount = kSize * kSize;

class Pattern {
public:
    Pattern() : isSet_(kCount), energy_(kCount), kernel_(kCount) {
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x < kSize; ++x) {
                const int dx = std::min(x, kSize - x), dy = std::min(y, kSize - y);
                kernel_[std::size_t(x + kSize * y)] = std::exp(-float(dx * dx + dy * dy) / (2.0f * 1.5f * 1.5f));
            }
    }
    bool isSet(int at) const { return isSet_[std::size_t(at)] != 0; }
    void set(int at, bool value) {
        isSet_[std::size_t(at)] = value ? 1 : 0;
        const float sign = value ? 1.0f : -1.0f;
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x < kSize; ++x)
                energy_[std::size_t(x + kSize * y)] += sign * kernel_[std::size_t(((x - at) & (kSize - 1)) + kSize * ((y - at / kSize) & (kSize - 1)))];
    }
    int tightestCluster() const { return extreme(true); }
    int largestVoid() const { return extreme(false); }

private:
    int extreme(bool wanted) const { // the set one with the most others around it, or the free one with the fewest
        int best = -1;
        for (int i = 0; i < kCount; ++i) {
            if (isSet(i) != wanted) continue;
            const float energy = energy_[std::size_t(i)];
            if (best < 0 || (wanted ? energy > energy_[std::size_t(best)] : energy < energy_[std::size_t(best)])) best = i;
        }
        return best;
    }
    std::vector<char> isSet_;
    std::vector<float> energy_, kernel_;
};

} // namespace

std::vector<uint32_t> makeBlueNoise() {
    Pattern pattern;
    constexpr int kFirst = kCount / 10;
    uint32_t state = 1;
    for (int i = 0; i < kFirst;) { // anywhere to begin with
        state = state * 1664525u + 1013904223u;
        const int at = int(state >> 8) % kCount;
        if (pattern.isSet(at)) continue;
        pattern.set(at, true);
        ++i;
    }
    for (int i = 0; i < kCount; ++i) { // then evenly
        const int from = pattern.tightestCluster();
        pattern.set(from, false);
        const int to = pattern.largestVoid();
        pattern.set(to, true);
        if (from == to) break;
    }
    std::vector<uint32_t> ranks(kCount);
    Pattern rest = pattern;
    for (int rank = kFirst - 1; rank >= 0; --rank) {
        const int at = rest.tightestCluster();
        rest.set(at, false);
        ranks[std::size_t(at)] = uint32_t(rank);
    }
    for (int rank = kFirst; rank < kCount; ++rank) {
        const int at = pattern.largestVoid();
        pattern.set(at, true);
        ranks[std::size_t(at)] = uint32_t(rank);
    }
    return ranks;
}

} // namespace vx::render
