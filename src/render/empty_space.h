#pragma once

#include <cstdint>
#include <span>

#include <glm/vec3.hpp>

namespace vx::render {

// How far the space around each empty block of a grid is empty too, so that a ray can cross all of it in one step (design v4
// 11.3). `blocks` has gpu::kEmpty for each of them, and gets the box without anything in it that is around the block, as described
// there. All others stay as they are. x runs fastest, then y, then z.
void findEmptySpace(glm::uvec3 size, std::span<uint32_t> blocks);

} // namespace vx::render
