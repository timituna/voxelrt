#include "render/bvh.h"

#include <algorithm>

namespace vx::render {
namespace {

struct Member {
    glm::vec3 middle; // times two
    uint32_t index;
};

struct Builder {
    std::span<const Box> boxes;
    std::vector<gpu::Node> nodes;

    template <int kAxis> static void divide(std::span<Member> members, std::size_t half) {
        std::nth_element(members.begin(), members.begin() + std::ptrdiff_t(half), members.end(), [](const Member& a, const Member& b) {
            return a.middle[kAxis] != b.middle[kAxis] ? a.middle[kAxis] < b.middle[kAxis] : a.index < b.index; // the same tree for the same instances
        });
    }

    void add(std::span<Member> members) {
        const std::size_t at = nodes.size();
        if (members.size() == 1) {
            const Box& box = boxes[members[0].index];
            nodes.push_back({.lo = box.lo, .next = static_cast<uint32_t>(at + 1), .hi = box.hi, .instance = members[0].index});
            return;
        }
        glm::vec3 first = members[0].middle, last = first;
        for (const Member& member : members) {
            first = glm::min(first, member.middle);
            last = glm::max(last, member.middle);
        }
        nodes.push_back({.lo = {}, .next = 0, .hi = {}, .instance = gpu::kNone});
        const glm::vec3 spread = last - first; // it is divided in the middle of the longest side
        const std::size_t half = members.size() / 2;
        if (spread.x >= spread.y && spread.x >= spread.z) divide<0>(members, half);
        else if (spread.y >= spread.z && spread.y > spread.x) divide<1>(members, half);
        else divide<2>(members, half);
        add(members.first(half));
        const std::size_t second = nodes.size();
        add(members.subspan(half));
        gpu::Node& node = nodes[at];
        node.lo = glm::min(nodes[at + 1].lo, nodes[second].lo);
        node.hi = glm::max(nodes[at + 1].hi, nodes[second].hi);
        node.next = static_cast<uint32_t>(nodes.size());
    }
};

} // namespace

std::vector<gpu::Node> buildTree(std::span<const Box> boxes, std::size_t waters) {
    std::vector<Member> members(boxes.size());
    for (std::size_t i = 0; i < boxes.size(); ++i) members[i] = {boxes[i].lo + boxes[i].hi, uint32_t(i)};
    Builder builder{boxes, {}};
    builder.nodes.reserve(boxes.size() * 2);
    const std::span<Member> all(members);
    if (waters > 0) builder.add(all.last(waters));
    if (waters < all.size()) builder.add(all.first(all.size() - waters));
    return std::move(builder.nodes);
}

} // namespace vx::render
