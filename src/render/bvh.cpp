#include "render/bvh.h"

#include <algorithm>
#include <numeric>

namespace vx::render {
namespace {

struct Builder {
    std::span<const gpu::Instance> instances;
    std::vector<gpu::Node> nodes;

    glm::ivec3 middle(uint32_t i) const { return instances[i].lo + instances[i].hi; } // times two

    void add(std::span<uint32_t> members) {
        const std::size_t at = nodes.size();
        glm::ivec3 lo = instances[members[0]].lo, hi = instances[members[0]].hi;
        glm::ivec3 first = middle(members[0]), last = first;
        for (const uint32_t i : members) {
            lo = glm::min(lo, instances[i].lo);
            hi = glm::max(hi, instances[i].hi);
            first = glm::min(first, middle(i));
            last = glm::max(last, middle(i));
        }
        nodes.push_back({.lo = glm::vec3(lo), .next = 0, .hi = glm::vec3(hi), .instance = members.size() == 1 ? members[0] : gpu::kNone});
        if (members.size() > 1) { // in the middle of the longest side
            const glm::ivec3 spread = last - first;
            const int axis = spread.x >= spread.y ? (spread.x >= spread.z ? 0 : 2) : (spread.y >= spread.z ? 1 : 2);
            const std::size_t half = members.size() / 2;
            std::nth_element(members.begin(), members.begin() + std::ptrdiff_t(half), members.end(), [&](uint32_t a, uint32_t b) {
                const int ma = middle(a)[axis], mb = middle(b)[axis];
                return ma != mb ? ma < mb : a < b; // the same tree for the same instances
            });
            add(members.first(half));
            add(members.subspan(half));
        }
        nodes[at].next = static_cast<uint32_t>(nodes.size());
    }
};

} // namespace

std::vector<gpu::Node> buildTree(std::span<const gpu::Instance> instances) {
    if (instances.empty()) return {};
    std::vector<uint32_t> members(instances.size());
    std::iota(members.begin(), members.end(), 0u);
    Builder builder{instances, {}};
    builder.nodes.reserve(instances.size() * 2);
    builder.add(members);
    return std::move(builder.nodes);
}

} // namespace vx::render
