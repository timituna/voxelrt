// What scripts can do with voxels and water (design v3 5.3, 8).
#include "core/water.h"
#include "script/fields.h"
#include "script/host.h"

#include <format>

namespace vx::script {
namespace {

using Arguments = std::span<const ScriptValue>;

struct Place { // whose voxels, and where they may be
    Entity entity;
    glm::ivec3 lo, hi;
};
Place placeAt(ApiContext& c, Arguments a, std::size_t i) {
    const Entity loose = c.play.find(kLooseVoxels);
    const Entity entity = isGiven(a, i) ? objectAt(c, a, i) : loose;
    if (entity == loose) return {loose, kWorldLo, kWorldHi};
    const GroupRef* const group = c.play.registry().try_get<GroupRef>(entity);
    if (!group) throw ScriptError(std::format("{} has no voxels: it is not a group", quotedName(c, entity)));
    if (!c.play.world().volume(group->definition)) throw ScriptError(std::format("the file with the voxels of {} is missing", quotedName(c, entity)));
    return {entity, -kReach, kReach};
}
glm::ivec3 cellOf(glm::vec3 position) {
    return glm::ivec3(glm::floor(glm::clamp(position, -1e6f, 1e6f)));
}
bool isIn(const Place& place, glm::ivec3 cell) {
    return glm::all(glm::greaterThanEqual(cell, place.lo)) && glm::all(glm::lessThan(cell, place.hi));
}

void change(ApiContext& c, std::string_view function, const Place& place, glm::vec3 from, glm::vec3 to, MaterialNumber material) {
    const glm::ivec3 a = cellOf(from), b = cellOf(to);
    const CellBox cells{glm::min(a, b), glm::max(a, b) + 1};
    if (!isIn(place, cells.lo) || !isIn(place, cells.hi - 1))
        throw ScriptError(std::format("voxels.{}: that is outside of the world, which goes from ({}, {}, {}) to ({}, {}, {})", function, place.lo.x, place.lo.y, place.lo.z, place.hi.x - 1, place.hi.y - 1, place.hi.z - 1));
    const ChunkCoord first = chunkOf(cells.lo), last = chunkOf(cells.hi - 1);
    const glm::ivec3 chunks = glm::ivec3(last.x - first.x, last.y - first.y, last.z - first.z) + 1, inner = glm::max(chunks - 2, 0);
    const int64_t all = int64_t(chunks.x) * chunks.y * chunks.z, partly = all - int64_t(inner.x) * inner.y * inner.z;
    constexpr int64_t kMost = 65'536, kMostPartly = 4096;
    if (all > kMost || partly > kMostPartly) throw ScriptError(std::format("voxels.{}: the box is too large. Up to 512 x 512 x 512 cells are always possible", function));
    constexpr std::size_t kMostMemory = 49'152; // chunks: 3 GiB
    if (c.play.mixedChunks() + std::size_t(partly) > kMostMemory) throw ScriptError(std::format("voxels.{}: there are too many voxels in the scene", function));
    c.play.setVoxels(place.entity, cells, material);
}

} // namespace

void addVoxelApi(std::vector<ApiEntry>& entries) {
    const auto function = [&](std::string_view area, std::string_view name, std::vector<ApiParam> params, ApiType returns, std::string_view description, ApiCall call) {
        entries.push_back({area, name, ApiKind::Function, std::move(params), returns, description, call});
    };
    const ApiParam cell{"cell", ApiType::Vec3, "where it is"}, from{"from", ApiType::Vec3, "one corner of a box"}, to{"to", ApiType::Vec3, "the opposite corner, which belongs to the box, too"},
        material{"material", ApiType::Text, "a name in the Materials panel"}, group{"group", ApiType::Object, "whose voxels; the loose ones of the scene if it is left out", true};

    function("voxels", "get", {cell, group}, ApiType::Text, "The material of a voxel, or nothing if there is none.", [](ApiContext& c, Arguments a) -> ScriptValue {
        const Place place = placeAt(c, a, 1);
        const glm::ivec3 at = cellOf(vec3At(a, 0));
        const MaterialNumber found = isIn(place, at) ? c.play.voxelAt(place.entity, at) : kAir;
        if (found == kAir) return {};
        const auto& materials = c.play.world().assets().materials;
        return materials.info(materials.find(c.play.world().materialId(found)))->name;
    });
    function("voxels", "place", {cell, material, group}, ApiType::Nothing, "Puts a voxel there, also in the place of another one.", [](ApiContext& c, Arguments a) -> ScriptValue {
        change(c, "place", placeAt(c, a, 2), vec3At(a, 0), vec3At(a, 0), materialFrom(c.play.world(), "the material", a[1]));
        return {};
    });
    function("voxels", "remove", {cell, group}, ApiType::Nothing, "Takes a voxel away, if there is one.", [](ApiContext& c, Arguments a) -> ScriptValue {
        change(c, "remove", placeAt(c, a, 1), vec3At(a, 0), vec3At(a, 0), kAir);
        return {};
    });
    function("voxels", "fill", {from, to, material, group}, ApiType::Nothing, "Fills a box with voxels. This is much faster than one after another.", [](ApiContext& c, Arguments a) -> ScriptValue {
        change(c, "fill", placeAt(c, a, 3), vec3At(a, 0), vec3At(a, 1), materialFrom(c.play.world(), "the material", a[2]));
        return {};
    });
    function("voxels", "clear", {from, to, group}, ApiType::Nothing, "Takes all voxels in a box away.", [](ApiContext& c, Arguments a) -> ScriptValue {
        change(c, "clear", placeAt(c, a, 2), vec3At(a, 0), vec3At(a, 1), kAir);
        return {};
    });

    function("water", "height", {{"position", ApiType::Vec3, "in the world; its height does not count"}}, ApiType::Number,
             "How high the surface of the water is there, with its waves, or nothing if there is no water.", [](ApiContext& c, Arguments a) -> ScriptValue {
                 const std::optional<float> height = waterHeightAt(c.play.world(), {vec3At(a, 0).x, vec3At(a, 0).z});
                 return height ? ScriptValue(*height) : ScriptValue();
             });
}

} // namespace vx::script
