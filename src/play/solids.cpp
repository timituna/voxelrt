#include "play/solids.h"

#include "core/voxel_ops.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace vx::play {
namespace {

struct Before { // a component: where a group was when they were collected the last time
    glm::mat4 worldFromLocal;
};

Box around(const CellBox& cells, const glm::mat4& pose) {
    const glm::vec3 half = glm::vec3(cells.size()) * 0.5f, middle(pose * glm::vec4(glm::vec3(cells.lo) + half, 1.0f));
    const glm::mat3 turn(pose);
    const glm::vec3 reach = glm::abs(turn[0]) * half.x + glm::abs(turn[1]) * half.y + glm::abs(turn[2]) * half.z;
    return {middle - reach, middle + reach};
}

// f(cell) for every solid cell in the box until it returns true; whether it did.
template <class F> bool anyCell(const VoxelVolume& volume, const CellBox& cells, F&& f) {
    if (cells.isEmpty()) return false;
    const ChunkCoord first = chunkOf(cells.lo), last = chunkOf(cells.hi - 1);
    for (int cz = first.z; cz <= last.z; ++cz)
        for (int cy = first.y; cy <= last.y; ++cy)
            for (int cx = first.x; cx <= last.x; ++cx) {
                const Chunk* const chunk = chunkAt(volume, {cx, cy, cz});
                if (!chunk) continue;
                const glm::ivec3 origin = firstCell({cx, cy, cz});
                const glm::ivec3 lo = glm::max(cells.lo - origin, glm::ivec3(chunk->lo)), hi = glm::min(cells.hi - origin, glm::ivec3(chunk->hi));
                constexpr int kBrick = int(gpu::kBrick), kPerChunk = int(kBricksPerChunk);
                for (int z = lo.z; z < hi.z; ++z)
                    for (int y = lo.y; y < hi.y; ++y)
                        for (int x = lo.x; x < hi.x; ++x) {
                            if ((chunk->occupancy >> (x / kBrick + kPerChunk * (y / kBrick + kPerChunk * (z / kBrick))) & 1u) == 0) {
                                x |= kBrick - 1; // the rest of the brick is empty, too
                                continue;
                            }
                            const glm::ivec3 cell(x, y, z);
                            if (chunk->at(indexInChunk(cell)) != kAir && f(origin + cell)) return true;
                        }
            }
    return false;
}
constexpr auto kAny = [](glm::ivec3) { return true; };

// An upright box as a turned group sees it. Two boxes overlap if there is no direction in which they are apart, and only
// 15 directions have to be tried: the edges of both, and what is at a right angle to one of each.
class TurnedBox {
public:
    TurnedBox(const Solid& solid, const Box& box) {
        const glm::mat3 turn(solid.localFromWorld);
        const glm::vec3 half = (box.hi - box.lo) * 0.5f;
        centre_ = glm::vec3(solid.localFromWorld * glm::vec4(box.centre(), 1.0f));
        const auto add = [&](glm::vec3 way) {
            const float length = glm::length(way);
            if (length < 1e-3f) return; // two edges in the same direction
            way /= length;
            float reach = (std::abs(way.x) + std::abs(way.y) + std::abs(way.z)) * 0.5f; // of a voxel
            for (int i = 0; i < 3; ++i) reach += half[i] * std::abs(glm::dot(turn[i], way));
            ways_[count_] = way;
            reach_[count_++] = reach;
        };
        for (int i = 0; i < 3; ++i) add(glm::vec3(i == 0, i == 1, i == 2));
        for (int i = 0; i < 3; ++i) add(turn[i]);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) add(glm::cross(glm::vec3(i == 0, i == 1, i == 2), turn[j]));
        const glm::vec3 all(reach_[0] - 0.5f, reach_[1] - 0.5f, reach_[2] - 0.5f);
        cells_ = {glm::ivec3(glm::floor(centre_ - all)), glm::ivec3(glm::ceil(centre_ + all))};
    }
    const CellBox& cells() const { return cells_; } // that it might overlap
    bool overlaps(glm::ivec3 cell) const {
        const glm::vec3 offset = glm::vec3(cell) + 0.5f - centre_;
        for (int i = 0; i < count_; ++i)
            if (std::abs(glm::dot(offset, ways_[std::size_t(i)])) >= reach_[std::size_t(i)]) return false;
        return true;
    }
    // How far it is inside of a cell along an axis of the group. Positive: it has to go up the axis to get out.
    float depth(glm::ivec3 cell, int axis) const {
        const float offset = centre_[axis] - (float(cell[axis]) + 0.5f);
        return std::copysign(reach_[std::size_t(axis)] - std::abs(offset), offset);
    }

private:
    glm::vec3 centre_;
    std::array<glm::vec3, 15> ways_;
    std::array<float, 15> reach_;
    int count_ = 0;
    CellBox cells_;
};

// The part of the way that the box passes, a little narrower so that walls beside it do not count.
Box passed(const Box& box, int axis, float distance) {
    Box slab = box.grownBy(-kSkin);
    slab.lo[axis] = distance > 0.0f ? box.hi[axis] : box.lo[axis] + distance;
    slab.hi[axis] = distance > 0.0f ? box.hi[axis] + distance : box.lo[axis];
    return slab;
}

} // namespace

bool overlaps(const Solid& solid, const Box& box) {
    if (!solid.box.overlaps(box)) return false;
    const Box inner = box.grownBy(-kSkin);
    if (solid.isTurned) {
        const TurnedBox turned(solid, inner);
        return anyCell(*solid.volume, turned.cells(), [&](glm::ivec3 cell) { return turned.overlaps(cell); });
    }
    const glm::vec3 origin(solid.worldFromLocal[3]);
    return anyCell(*solid.volume, {glm::ivec3(glm::floor(inner.lo - origin)), glm::ivec3(glm::ceil(inner.hi - origin))}, kAny);
}

float freeWay(const Solid& solid, const Box& box, int axis, float distance) {
    if (distance == 0.0f || !solid.box.overlaps(passed(box, axis, distance))) return distance;
    if (solid.isTurned) {
        const auto isFree = [&](float way) {
            const TurnedBox turned(solid, passed(box, axis, way));
            return !anyCell(*solid.volume, turned.cells(), [&](glm::ivec3 cell) { return turned.overlaps(cell); });
        };
        if (isFree(distance)) return distance;
        float free = 0.0f, blocked = distance;
        for (int i = 0; i < 10; ++i) {
            const float middle = (free + blocked) * 0.5f;
            (isFree(middle) ? free : blocked) = middle;
        }
        return free;
    }
    const glm::vec3 origin(solid.worldFromLocal[3]);
    const Box slab = passed(box, axis, distance).movedBy(-origin);
    CellBox cells{glm::ivec3(glm::floor(slab.lo)), glm::ivec3(glm::ceil(slab.hi))};
    const float face = (distance > 0.0f ? box.hi[axis] : box.lo[axis]) - origin[axis];
    const int step = distance > 0.0f ? 1 : -1;
    const int first = distance > 0.0f ? cells.lo[axis] : cells.hi[axis] - 1, end = distance > 0.0f ? cells.hi[axis] : cells.lo[axis] - 1;
    for (int layer = first; layer != end; layer += step) { // the nearest one that is hit says how far it goes
        cells.lo[axis] = layer;
        cells.hi[axis] = layer + 1;
        if (!anyCell(*solid.volume, cells, kAny)) continue;
        const float way = float(distance > 0.0f ? layer : layer + 1) - face;
        return distance > 0.0f ? std::clamp(way, 0.0f, distance) : std::clamp(way, distance, 0.0f);
    }
    return distance;
}

glm::vec3 wallNormal(const Solid& solid, const Box& box) {
    const TurnedBox turned(solid, box);
    float deepest = 0.0f;
    glm::vec3 normal(0.0f); // in the group
    anyCell(*solid.volume, turned.cells(), [&](glm::ivec3 cell) {
        if (!turned.overlaps(cell)) return false;
        int axis = 0; // the shortest way out of this cell
        for (int i = 1; i < 3; ++i)
            if (std::abs(turned.depth(cell, i)) < std::abs(turned.depth(cell, axis))) axis = i;
        const float depth = turned.depth(cell, axis);
        if (std::abs(depth) <= deepest) return false; // at the edge of a wall, some cells are only just touched
        deepest = std::abs(depth);
        normal = glm::vec3(0.0f);
        normal[axis] = depth > 0.0f ? 1.0f : -1.0f;
        return false;
    });
    return glm::mat3(solid.worldFromLocal) * normal;
}

glm::vec3 movementAt(const Solid& solid, glm::vec3 point) {
    if (!solid.before || *solid.before == solid.worldFromLocal) return glm::vec3(0.0f);
    return glm::vec3(solid.worldFromLocal * (glm::inverse(*solid.before) * glm::vec4(point, 1.0f))) - point;
}

// ---- all of them ---------------------------------------------------------------------------------------

namespace {

void place(Solid& solid, const CellBox& bounds, const glm::mat4& pose) {
    solid.worldFromLocal = pose;
    solid.isTurned = glm::mat3(pose) != glm::mat3(1.0f);
    solid.localFromWorld = glm::inverse(pose);
    solid.box = around(bounds, pose);
}
const VoxelVolume* voxelsOf(const PlayWorld& play, Entity entity) { // nullptr: it is no group, or it has none
    const GroupRef* const group = play.registry().try_get<GroupRef>(entity);
    const VoxelVolume* const volume = group ? play.world().volume(group->definition) : nullptr;
    return volume && !volume->chunks.empty() ? volume : nullptr;
}
Solid looseOnes(const PlayWorld& play) {
    constexpr float kFar = 1e9f; // looking for their real size would take longer than it saves
    Solid loose;
    loose.volume = &play.world().looseVoxels();
    loose.box = {glm::vec3(-kFar), glm::vec3(kFar)};
    return loose;
}

} // namespace

void Solids::collect(PlayWorld& play) {
    all_.clear();
    entt::registry& registry = play.registry();
    if (!registry.all_of<Disabled>(play.find(kLooseVoxels)) && !play.world().looseVoxels().chunks.empty()) all_.push_back(looseOnes(play));
    play.forEachShown([&](Entity entity, const glm::mat4& pose) {
        const VoxelVolume* const volume = voxelsOf(play, entity);
        if (!volume) return;
        Solid solid{.entity = entity, .volume = volume, .before = {}, .box = {}};
        place(solid, *solidBounds(*volume), pose);
        for (Entity group = entity; group != entt::null && solid.isSolid; group = play.parentOf(group))
            if (const Collision* const collision = registry.try_get<Collision>(group)) solid.isSolid = collision->solid;
        if (Before* const before = registry.try_get<Before>(entity)) {
            solid.before = before->worldFromLocal;
            before->worldFromLocal = pose;
        } else {
            registry.emplace<Before>(entity, pose);
        }
        all_.push_back(solid);
    });
}

void Solids::moved(const PlayWorld& play, Entity group) {
    for (Solid& solid : all_)
        if (solid.entity != entt::null && play.isIn(solid.entity, group)) place(solid, *solidBounds(*solid.volume), play.pose(solid.entity));
}

const Solid* Solids::find(Entity group) const {
    const auto found = std::find_if(all_.begin(), all_.end(), [&](const Solid& solid) { return solid.entity == group; });
    return found == all_.end() ? nullptr : &*found;
}

std::vector<const Solid*> Solids::near(const PlayWorld& play, const Box& box, Entity without) const {
    std::vector<const Solid*> found;
    for (const Solid& solid : all_)
        if (solid.box.overlaps(box) && (solid.entity == entt::null || !play.isIn(solid.entity, without))) found.push_back(&solid);
    return found;
}

// ---- rays ---------------------------------------------------------------------------------------------

std::optional<RayHit> castRay(const PlayWorld& play, const Ray& ray, float maxDistance, Entity without) {
    std::optional<RayHit> nearest;
    const auto test = [&](Entity entity, const VoxelVolume& volume, const glm::mat4& pose) {
        const glm::mat4 localFromWorld = glm::inverse(pose);
        const Ray local{glm::vec3(localFromWorld * glm::vec4(ray.origin, 1.0f)), glm::normalize(glm::mat3(localFromWorld) * ray.direction)};
        const std::optional<VoxelHit> hit = raycast(volume, local);
        if (hit && hit->distance <= maxDistance && (!nearest || hit->distance < nearest->distance))
            nearest = RayHit{entity, hit->cell, glm::mat3(pose) * glm::vec3(hit->normal), hit->distance};
    };
    const Entity loose = play.find(kLooseVoxels);
    if (!play.registry().all_of<Disabled>(loose)) test(loose, play.world().looseVoxels(), glm::mat4(1.0f));
    play.forEachShown([&](Entity entity, const glm::mat4& pose) {
        const VoxelVolume* const volume = voxelsOf(play, entity);
        if (!volume) return;
        const CellBox bounds = *solidBounds(*volume);
        const glm::vec3 half = glm::vec3(bounds.size()) * 0.5f, middle(pose * glm::vec4(glm::vec3(bounds.lo) + half, 1.0f)), way = middle - ray.origin;
        const float along = std::max(glm::dot(way, ray.direction), 0.0f), radius = glm::length(half); // of a ball around it
        const glm::vec3 beside = way - ray.direction * along;
        if (glm::dot(beside, beside) > radius * radius || along - radius > (nearest ? nearest->distance : maxDistance)) return;
        if (without == entt::null || !play.isIn(entity, without)) test(entity, *volume, pose);
    });
    return nearest;
}

glm::vec3 footOf(const PlayWorld& play, Entity group) {
    std::optional<Box> box;
    if (const VoxelVolume* const own = voxelsOf(play, group)) {
        box = around(*solidBounds(*own), glm::mat4(1.0f));
    } else {
        const auto add = [&](const auto& self, Entity entity, const glm::mat4& pose) -> void {
            for (const Entity child : play.childrenOf(entity)) {
                const Transform* const local = play.registry().try_get<Transform>(child);
                const glm::mat4 inside = local ? pose * toMatrix(*local) : pose;
                if (const VoxelVolume* const volume = voxelsOf(play, child)) {
                    const Box one = around(*solidBounds(*volume), inside);
                    box = box ? Box{glm::min(box->lo, one.lo), glm::max(box->hi, one.hi)} : one;
                }
                self(self, child, inside);
            }
        };
        add(add, group, glm::mat4(1.0f));
    }
    return box ? glm::vec3(box->centre().x, box->lo.y, box->centre().z) : glm::vec3(0.0f);
}

} // namespace vx::play
