#include "play/shore.h"

#include "core/voxel_ops.h"

#include <algorithm>
#include <cmath>

namespace vx::play {
namespace {

constexpr int kLayers = 64;

uint64_t layers(int first, int end) { // the bits from `first` to `end`, which may lie outside
    first = std::clamp(first, 0, kLayers);
    end = std::clamp(end, first, kLayers);
    const uint64_t below = end == kLayers ? ~uint64_t{0} : (uint64_t{1} << end) - 1;
    return first == kLayers ? 0 : below & ~((uint64_t{1} << first) - 1);
}

CellBox common(const CellBox& a, const CellBox& b) {
    return {glm::max(a.lo, b.lo), glm::min(a.hi, b.hi)};
}

// Adds the voxels in `area`, a box of the world, to the columns.
template <class AddAt> void addVoxels(const VoxelVolume& volume, glm::ivec3 origin, const CellBox& area, int lowest, AddAt&& addAt) {
    const CellBox cells = area.movedBy(-origin);
    if (cells.isEmpty()) return;
    const ChunkCoord first = chunkOf(cells.lo), last = chunkOf(cells.hi - 1);
    for (int cz = first.z; cz <= last.z; ++cz)
        for (int cy = first.y; cy <= last.y; ++cy)
            for (int cx = first.x; cx <= last.x; ++cx) {
                const Chunk* const chunk = chunkAt(volume, {cx, cy, cz});
                if (!chunk) continue;
                const glm::ivec3 corner = firstCell({cx, cy, cz});
                const glm::ivec3 lo = glm::max(cells.lo - corner, glm::ivec3(chunk->lo)), hi = glm::min(cells.hi - corner, glm::ivec3(chunk->hi));
                const glm::ivec3 world = corner + origin;
                if (chunk->cells.empty()) {
                    const uint64_t bits = layers(world.y + lo.y - lowest, world.y + hi.y - lowest);
                    for (int z = lo.z; z < hi.z; ++z)
                        for (int x = lo.x; x < hi.x; ++x) addAt(world.x + x, world.z + z) |= bits;
                    continue;
                }
                for (int z = lo.z; z < hi.z; ++z)
                    for (int y = lo.y; y < hi.y; ++y) {
                        const uint64_t bit = uint64_t{1} << (world.y + y - lowest);
                        const MaterialNumber* const row = &chunk->cells[indexInChunk({0, y, z})];
                        for (int x = lo.x; x < hi.x; ++x)
                            if (row[x] != kAir) addAt(world.x + x, world.z + z) |= bit;
                    }
            }
}

} // namespace

Shore::Shore(const PlayWorld& play) {
    const entt::registry& registry = play.registry();
    for (const SceneTree::Node& node : play.world().tree().nodes) {
        if (!registry.all_of<GroupRef, WorldTransform>(node.entity)) continue;
        bool walks = false;
        for (Entity outer = node.entity; outer != entt::null; outer = play.parentOf(outer)) walks |= registry.all_of<Character>(outer);
        if (!walks) groups_.push_back({node.entity, registry.get<WorldTransform>(node.entity).worldFromLocal});
    }
}

bool Shore::isPartNow(const PlayWorld& play, const Group& group) const {
    const entt::registry& registry = play.registry();
    if (!registry.valid(group.entity) || registry.all_of<Hidden>(group.entity) || !registry.all_of<GroupRef, WorldTransform>(group.entity)) return false;
    if (registry.get<WorldTransform>(group.entity).worldFromLocal != group.pose || !isOnGrid(group.pose)) return false;
    for (Entity outer = group.entity; outer != entt::null; outer = play.parentOf(outer))
        if (const Collision* collision = registry.try_get<Collision>(outer); collision && !collision->solid) return false;
    return play.world().volume(registry.get<GroupRef>(group.entity).definition) != nullptr;
}

void Shore::findSolid(const PlayWorld& play, Coast& coast, const CellBox& area) const {
    CellBox inside = common(area, coast.box());
    if (inside.isEmpty()) return;
    inside.lo.y = coast.box().lo.y, inside.hi.y = coast.box().hi.y; // whole columns
    const auto at = [&](int x, int z) -> uint64_t& { return coast.at(x, z); };
    for (int z = inside.lo.z; z < inside.hi.z; ++z) std::fill_n(&at(inside.lo.x, z), inside.size().x, uint64_t{0});
    if (!coast.looseHidden) addVoxels(play.world().looseVoxels(), glm::ivec3(0), inside, coast.lowest, at);
    for (const Seen& seen : coast.groups) {
        if (!seen.isPart || !overlap(seen.box, inside)) continue;
        const glm::mat4& pose = groups_[seen.group].pose;
        const VoxelVolume* const volume = play.world().volume(play.registry().get<GroupRef>(groups_[seen.group].entity).definition);
        addVoxels(*volume, glm::ivec3(pose[3]), common(seen.box, inside), coast.lowest, at);
    }
}

// Also of the columns beside the area: they have a new neighbour.
void Shore::findEdges(Coast& coast, const CellBox& area) {
    const auto at = [&](int x, int z) { return coast.at(x, z); };
    const CellBox inside = common(area, coast.box());
    if (inside.isEmpty()) return;
    const glm::ivec2 lo = glm::max(glm::ivec2(inside.lo.x, inside.lo.z) - 1, coast.first), hi = glm::min(glm::ivec2(inside.hi.x, inside.hi.z) + 1, coast.first + coast.size);
    for (int z = lo.y; z < hi.y; ++z) {
        std::vector<Column>& row = coast.rows[std::size_t(z - coast.first.y)];
        const auto from = std::lower_bound(row.begin(), row.end(), lo.x, [](const Column& c, int x) { return c.x < x; });
        const auto to = std::lower_bound(from, row.end(), hi.x, [](const Column& c, int x) { return c.x < x; });
        std::vector<Column> now;
        auto old = from;
        for (int x = lo.x; x < hi.x; ++x) {
            const uint64_t own = at(x, z), touched = own << 1 | at(x - 1, z) | at(x + 1, z) | at(x, z - 1) | at(x, z + 1);
            while (old != to && old->x < x) ++old;
            const uint64_t edges = touched & ~own & coast.reached;
            if (edges == 0) continue;
            const auto before = [&] { return int(std::floor(coast.level + waveHeight(coast.shape, coast.phases, glm::vec2(x, z) + 0.5f) + 0.5f)); };
            now.push_back({x, edges, old != to && old->x == x ? old->top : before()});
        }
        const auto gap = row.erase(from, to);
        row.insert(gap, now.begin(), now.end());
    }
}

void Shore::build(const WaterSurface& surface, Coast& coast) {
    coast.first = surface.first();
    coast.size = surface.size;
    coast.lowest = int(std::round(surface.position.y)) - kLayers / 2;
    coast.solid.assign(std::size_t(coast.size.x + 2) * std::size_t(coast.size.y + 2), 0);
    coast.rows.assign(std::size_t(coast.size.y), {});
    coast.groups.clear();
    for (std::size_t i = 0; i < groups_.size(); ++i) coast.groups.push_back({.group = i, .box = {}});
    const CellBox box = coast.box();
    coast.firstChunk = chunkOf(box.lo);
    const ChunkCoord last = chunkOf(box.hi - 1);
    coast.chunks = glm::ivec3(last.x - coast.firstChunk.x, last.y - coast.firstChunk.y, last.z - coast.firstChunk.z) + 1;
    coast.loose.assign(std::size_t(coast.chunks.x) * std::size_t(coast.chunks.y) * std::size_t(coast.chunks.z), nullptr);
    coast.looseRevision = ~uint64_t{0};
    coast.reached = 0;
}

// What has changed on the land: only there the columns are calculated again.
void Shore::lookAgain(const PlayWorld& play, Coast& coast, uint64_t reached) {
    const World& world = play.world();
    const VoxelVolume& loose = world.looseVoxels();
    const bool isNew = coast.looseRevision == ~uint64_t{0};
    std::vector<CellBox> areas;
    const bool isHidden = world.registry().all_of<Hidden>(world.find(kLooseVoxels));
    if (coast.looseHidden != isHidden) areas.push_back(coast.box());
    coast.looseHidden = isHidden;
    if (coast.looseRevision != loose.revision) {
        coast.looseRevision = loose.revision;
        for (std::size_t i = 0; i < coast.loose.size(); ++i) {
            const auto x = std::size_t(coast.chunks.x), y = std::size_t(coast.chunks.y);
            const ChunkCoord coord{coast.firstChunk.x + int(i % x), coast.firstChunk.y + int(i / x % y), coast.firstChunk.z + int(i / x / y)};
            const auto chunk = loose.chunks.find(coord);
            const std::shared_ptr<const Chunk> now = chunk == loose.chunks.end() ? nullptr : chunk->second;
            if (coast.loose[i] == now) continue;
            coast.loose[i] = now; // kept, so that no other chunk gets the same address
            areas.push_back({firstCell(coord), firstCell(coord) + int(gpu::kChunk)});
        }
    }
    for (Seen& seen : coast.groups) {
        const Group& group = groups_[seen.group];
        const bool isPart = isPartNow(play, group);
        const VoxelVolume* const volume = isPart ? world.volume(world.registry().get<GroupRef>(group.entity).definition) : nullptr;
        if (isPart == seen.isPart && (!isPart || volume->revision == seen.revision)) continue;
        if (seen.isPart) areas.push_back(seen.box);
        seen.isPart = isPart;
        const std::optional<CellBox> box = isPart ? solidBounds(*volume) : std::nullopt;
        seen.box = box ? box->movedBy(glm::ivec3(group.pose[3])) : CellBox{};
        seen.revision = isPart ? volume->revision : 0;
        if (box) areas.push_back(seen.box);
    }
    if (isNew) areas = {coast.box()};
    for (const CellBox& area : areas) findSolid(play, coast, area);
    if ((reached & ~coast.reached) != 0) { // higher waves, or the tide: with some room, so that this is rare
        coast.reached = reached;
        for (int i = 0; i < 2; ++i) coast.reached |= coast.reached << 1 | coast.reached >> 1;
        areas = {coast.box()};
    }
    for (const CellBox& area : areas) findEdges(coast, area);
}

std::vector<ShoreContact> Shore::update(const PlayWorld& play) {
    const entt::registry& registry = play.registry();
    std::vector<ShoreContact> contacts;
    std::erase_if(coasts_, [&](const Coast& coast) { return !registry.valid(coast.water) || !registry.all_of<WaterSurface>(coast.water); });
    for (const Uuid id : play.world().sceneEntities()) {
        const Entity entity = play.find(id);
        const WaterSurface* const surface = registry.try_get<WaterSurface>(entity);
        if (!surface) continue;
        auto coast = std::find_if(coasts_.begin(), coasts_.end(), [&](const Coast& c) { return c.water == entity; });
        float reach = 0.0f;
        for (const Wave& wave : surface->water.waves) reach += wave.height * 0.5f;
        const float level = surface->position.y;
        const bool isNew = coast == coasts_.end();
        if (isNew) coast = coasts_.insert(coasts_.end(), Coast{.water = entity, .firstChunk = {}});
        const bool isOutside = level + reach > float(coast->lowest + kLayers - 1) || level - reach < float(coast->lowest + 1);
        const bool isFar = std::abs(level - float(coast->lowest + kLayers / 2)) > 8.0f;
        const bool startsAgain = isNew || coast->first != surface->first() || coast->size != surface->size || (isOutside && isFar);
        const auto remember = [&] {
            coast->shape = surface->water;
            coast->level = level;
            coast->phases = surface->phases;
        };
        if (startsAgain) {
            build(*surface, *coast);
            remember();
        }
        lookAgain(play, *coast, layers(int(std::floor(level - reach)) - 1 - coast->lowest, int(std::ceil(level + reach)) + 2 - coast->lowest));

        std::vector<ShoreContact> found;
        if (!startsAgain) {
            for (std::size_t z = 0; z < coast->rows.size(); ++z)
                for (Column& column : coast->rows[z]) {
                    const glm::ivec2 cell(column.x, coast->first.y + int(z));
                    const int before = std::exchange(column.top, surface->top(cell));
                    if (column.top > before && (layers(before - coast->lowest, column.top - coast->lowest) & column.edges) != 0)
                        found.push_back({entity, glm::vec3(cell.x, column.top, cell.y) + glm::vec3(0.5f, 0.0f, 0.5f), 0.0f});
                }
        }
        const std::size_t count = std::min(found.size(), kMostContacts);
        for (std::size_t i = 0; i < count; ++i) {
            ShoreContact contact = found[i * found.size() / count];
            const glm::vec2 place(contact.position.x, contact.position.z);
            const float now = level + waveHeight(surface->water, surface->phases, place), before = coast->level + waveHeight(coast->shape, coast->phases, place);
            contact.strength = play.seconds() > 0.0f ? std::max(0.0f, now - before) / play.seconds() : 0.0f;
            contacts.push_back(contact);
        }
        remember();
    }
    return contacts;
}

} // namespace vx::play
