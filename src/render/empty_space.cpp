#include "render/empty_space.h"

#include "core/gpu_shared.h"

#include <cassert>
#include <vector>

#include <glm/common.hpp>

namespace vx::render {
namespace {

// With more blocks than this, their boxes stay small: every step of each box takes time.
constexpr std::size_t kManyBlocks = 4096;
constexpr int kSmallReach = 3;

} // namespace

void findEmptySpace(glm::uvec3 size, std::span<uint32_t> blocks) {
    const std::size_t count = std::size_t(size.x) * size.y * size.z;
    assert(blocks.size() == count);

    // How many blocks have something in them, of all from the first corner up to each of them. That tells it for any box at once.
    const glm::ivec3 end(size);
    const std::size_t row = size.x + 1, layer = row * (size.y + 1);
    std::vector<uint32_t> sums(layer * (size.z + 1));
    const auto sumAt = [&](int x, int y, int z) -> uint32_t& { return sums[std::size_t(x) + row * std::size_t(y) + layer * std::size_t(z)]; };
    std::size_t at = 0;
    for (int z = 1; z <= end.z; ++z)
        for (int y = 1; y <= end.y; ++y) {
            uint32_t inRow = 0;
            for (int x = 1; x <= end.x; ++x) {
                inRow += blocks[at++] == gpu::kEmpty ? 0 : 1;
                sumAt(x, y, z) = inRow + sumAt(x, y - 1, z) + sumAt(x, y, z - 1) - sumAt(x, y - 1, z - 1);
            }
        }
    const auto isBoxEmpty = [&](glm::ivec3 lo, glm::ivec3 hi) { // hi is not part of it
        return sumAt(hi.x, hi.y, hi.z) - sumAt(lo.x, hi.y, hi.z) - sumAt(hi.x, lo.y, hi.z) - sumAt(hi.x, hi.y, lo.z) +
                   sumAt(lo.x, lo.y, hi.z) + sumAt(lo.x, hi.y, lo.z) + sumAt(hi.x, lo.y, lo.z) - sumAt(lo.x, lo.y, lo.z) == 0;
    };

    const int most = count > kManyBlocks ? kSmallReach : int(gpu::kMostEmpty);
    at = 0;
    for (int z = 0; z < end.z; ++z)
        for (int y = 0; y < end.y; ++y)
            for (int x = 0; x < end.x; ++x, ++at) {
                if (blocks[at] != gpu::kEmpty) continue;
                // It grows by one block in each direction in turns, as long as that works.
                const glm::ivec3 self(x, y, z);
                glm::ivec3 lo = self, hi = self + 1;
                uint32_t growing = 0b111111;
                while (growing != 0)
                    for (int side = 0; side < 6; ++side) {
                        if ((growing >> side & 1u) == 0) continue;
                        const int axis = side / 2;
                        glm::ivec3 partLo = lo, partHi = hi; // what would be new
                        if (side % 2 == 0) {
                            partHi[axis] = lo[axis];
                            partLo[axis] = lo[axis] - 1;
                        } else {
                            partLo[axis] = hi[axis];
                            partHi[axis] = hi[axis] + 1;
                        }
                        const bool isInside = partLo[axis] >= 0 && partHi[axis] <= end[axis];
                        const int reach = side % 2 == 0 ? self[axis] - partLo[axis] : partHi[axis] - 1 - self[axis];
                        if (!isInside || reach > most || !isBoxEmpty(partLo, partHi)) {
                            growing &= ~(1u << side);
                            continue;
                        }
                        lo = glm::min(lo, partLo);
                        hi = glm::max(hi, partHi);
                    }
                uint32_t code = gpu::kEmpty;
                for (int axis = 0; axis < 3; ++axis) {
                    code |= uint32_t(self[axis] - lo[axis]) << (10 * axis);
                    code |= uint32_t(hi[axis] - 1 - self[axis]) << (10 * axis + 5);
                }
                blocks[at] = code;
            }
}

} // namespace vx::render
