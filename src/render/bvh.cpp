#include "render/bvh.h"

#include <algorithm>
#include <array>
#include <limits>

namespace vx::render {
namespace {

struct Member {
    glm::vec3 middle; // times two
    uint32_t index;
};
struct Part {
    Box box;
    uint32_t instance = gpu::kNone;     // of a leaf
    uint32_t lower = 0, upper = 0;      // the two halves of the others, below and above along `axis`
    int axis = 0;
};

constexpr Box kNothing{glm::vec3(std::numeric_limits<float>::max()), glm::vec3(std::numeric_limits<float>::lowest())};
Box together(const Box& a, const Box& b) { return {glm::min(a.lo, b.lo), glm::max(a.hi, b.hi)}; }
// A ray that meets a box meets one inside of it as often as their areas say.
float areaOf(const Box& box) {
    const glm::vec3 size = box.hi - box.lo;
    return size.x * size.y + size.y * size.z + size.z * size.x;
}

struct Builder {
    std::span<const Box> boxes;
    std::vector<Part> parts;

    uint32_t add(std::span<Member> members) {
        const auto at = static_cast<uint32_t>(parts.size());
        parts.emplace_back();
        if (members.size() == 1) {
            parts[at].box = boxes[members[0].index];
            parts[at].instance = members[0].index;
            return at;
        }
        const auto [axis, half] = divide(members);
        const uint32_t lower = add(members.first(half)), upper = add(members.subspan(half));
        parts[at] = {together(parts[lower].box, parts[upper].box), gpu::kNone, lower, upper, axis};
        return at;
    }

    struct Division {
        int axis;
        std::size_t half; // so many members come first
    };
    // Where the two boxes are met least often (Wald 2007): at one of the borders between slices of equal width.
    Division divide(std::span<Member> members) const {
        glm::vec3 first = members[0].middle, last = first;
        for (const Member& member : members) {
            first = glm::min(first, member.middle);
            last = glm::max(last, member.middle);
        }
        constexpr int kSlices = 12;
        struct Slice {
            Box box = kNothing;
            uint32_t count = 0;
        };
        float best = std::numeric_limits<float>::max();
        int bestAxis = -1, bestBorder = 0;
        const auto sliceOf = [&](const Member& member, int axis) {
            return std::min(int(float(kSlices) * (member.middle[axis] - first[axis]) / (last[axis] - first[axis])), kSlices - 1);
        };
        for (int axis = 0; axis < 3; ++axis) {
            if (last[axis] <= first[axis]) continue;
            std::array<Slice, kSlices> slices{};
            for (const Member& member : members) {
                Slice& slice = slices[std::size_t(sliceOf(member, axis))];
                slice.box = together(slice.box, boxes[member.index]);
                ++slice.count;
            }
            std::array<float, kSlices> above{}; // the cost of all from here on
            Slice sum;
            for (std::size_t i = kSlices - 1; i > 0; --i) {
                sum = {together(sum.box, slices[i].box), sum.count + slices[i].count};
                above[i] = sum.count > 0 ? areaOf(sum.box) * float(sum.count) : 0.0f;
            }
            sum = {};
            for (std::size_t i = 1; i < kSlices; ++i) {
                sum = {together(sum.box, slices[i - 1].box), sum.count + slices[i - 1].count};
                if (sum.count == 0 || sum.count == members.size()) continue;
                const float cost = areaOf(sum.box) * float(sum.count) + above[i];
                if (cost >= best) continue;
                best = cost;
                bestAxis = axis;
                bestBorder = int(i);
            }
        }
        if (bestAxis < 0) return {0, members.size() / 2}; // all in the same place
        const auto middle = std::stable_partition(members.begin(), members.end(), [&](const Member& member) { return sliceOf(member, bestAxis) < bestBorder; });
        return {bestAxis, static_cast<std::size_t>(middle - members.begin())};
    }

    void write(uint32_t part, uint32_t order, std::size_t start, std::vector<gpu::Node>& nodes) const {
        const Part& p = parts[part];
        const std::size_t at = nodes.size();
        nodes.push_back({.lo = p.box.lo, .next = 0, .hi = p.box.hi, .instance = p.instance});
        if (p.instance == gpu::kNone) {
            const bool goesUp = (order >> p.axis & 1u) != 0;
            write(goesUp ? p.lower : p.upper, order, start, nodes);
            write(goesUp ? p.upper : p.lower, order, start, nodes);
        }
        nodes[at].next = static_cast<uint32_t>(nodes.size() - start);
    }
};

} // namespace

std::vector<gpu::Node> buildTree(std::span<const Box> boxes, std::size_t waters, uint32_t orders) {
    std::vector<Member> members(boxes.size());
    for (std::size_t i = 0; i < boxes.size(); ++i) members[i] = {boxes[i].lo + boxes[i].hi, uint32_t(i)};
    Builder builder{boxes, {}};
    builder.parts.reserve(boxes.size() * 2);
    std::vector<uint32_t> roots;
    const std::span<Member> all(members);
    if (waters > 0) roots.push_back(builder.add(all.last(waters)));
    if (waters < all.size()) roots.push_back(builder.add(all.first(all.size() - waters)));
    std::vector<gpu::Node> nodes;
    nodes.reserve(builder.parts.size() * orders);
    for (uint32_t order = 0; order < orders; ++order) {
        const std::size_t start = nodes.size();
        for (const uint32_t root : roots) builder.write(root, order, start, nodes);
    }
    return nodes;
}

} // namespace vx::render
