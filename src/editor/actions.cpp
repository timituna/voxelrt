#include "editor/actions.h"

#include "core/volume_draft.h"
#include "core/voxel_ops.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>

namespace vx::editor {
namespace {

Plan impossible(std::string why) {
    return {.commands = {}, .problem = std::move(why), .result = {}};
}

const std::string& nameOf(const World& world, Uuid entity) {
    return vx::nameOf(world.registry(), world.find(entity));
}

const GroupRef* groupRefOf(const World& world, Uuid entity) {
    const Entity e = world.find(entity);
    return e == entt::null ? nullptr : world.registry().try_get<GroupRef>(e);
}

bool isMissing(const World& world, Uuid definition) {
    const AssetInfo* info = world.assets().groups.info(definition);
    return !info || info->missing;
}

// Whether an owner has an entity with this id already.
bool isTaken(const World& world, Uuid owner, Uuid id) {
    if (owner.isNull()) return world.find(id) != entt::null;
    const GroupDefinition* group = world.assets().groups.get(owner);
    return group && findRecord(*group, id);
}

// f(Entity) for the entity and everything in it.
template <class F> void forEachInside(const World& world, Uuid entity, F&& f) {
    const Entity e = world.find(entity);
    const TreeNode* node = e == entt::null ? nullptr : world.registry().try_get<TreeNode>(e);
    if (!node) return;
    const std::vector<SceneTree::Node>& nodes = world.tree().nodes;
    for (uint32_t i = node->index; i < nodes[node->index].end; ++i) f(nodes[i].entity);
}

std::vector<VisibleVolume> volumesIn(const World& world, Uuid entity, bool alsoHidden) {
    const entt::registry& registry = world.registry();
    std::vector<VisibleVolume> volumes;
    forEachInside(world, entity, [&](Entity e) {
        const GroupRef* ref = registry.try_get<GroupRef>(e);
        const VoxelVolume* volume = ref ? world.volume(ref->definition) : nullptr;
        if (!volume || volume->chunks.empty() || (!alsoHidden && registry.all_of<Hidden>(e))) return;
        const glm::ivec3 origin = gridOrigin(registry, e);
        volumes.push_back({{idOf(registry, e), ref->definition, volume, origin, 0}, solidBounds(*volume)->movedBy(origin)});
    });
    return volumes;
}

void include(std::optional<CellBox>& all, const CellBox& box) {
    all = all ? together(*all, box) : box;
}

// The place of an entity without voxels.
std::optional<CellBox> cellOf(const World& world, Uuid entity) {
    const Entity e = world.find(entity);
    const WorldTransform* pose = e == entt::null ? nullptr : world.registry().try_get<WorldTransform>(e);
    if (!pose || world.registry().all_of<SunLight>(e)) return std::nullopt;
    const glm::ivec3 cell(glm::floor(glm::vec3(pose->worldFromLocal[3])));
    return CellBox{cell, cell + 1};
}

bool shareCells(const VisibleVolume& a, const VisibleVolume& b) {
    if (!overlap(a.box, b.box)) return false;
    const CellBox both{glm::max(a.box.lo, b.box.lo), glm::min(a.box.hi, b.box.hi)};
    CellSet cells = solidCells(*a.volume, both.movedBy(-a.origin)).movedBy(a.origin);
    const std::size_t count = cells.count();
    cells.remove(solidCells(*b.volume, both.movedBy(-b.origin)).movedBy(b.origin));
    return cells.count() != count;
}
bool shareCells(const std::vector<VisibleVolume>& a, const std::vector<VisibleVolume>& b) {
    return std::any_of(a.begin(), a.end(), [&](const VisibleVolume& x) {
        return std::any_of(b.begin(), b.end(), [&](const VisibleVolume& y) { return shareCells(x, y); });
    });
}

// The members of the level that are selected, in order.
std::vector<Uuid> inOrder(const std::vector<Uuid>& members, const Selection& selection) {
    std::vector<Uuid> selected;
    std::copy_if(members.begin(), members.end(), std::back_inserter(selected), [&](Uuid id) { return selection.contains(id); });
    return selected;
}

std::vector<AnyComponent> movedComponents(const World& world, Uuid entity, glm::ivec3 movement) {
    std::vector<AnyComponent> components = snapshot(world.registry(), world.find(entity));
    for (AnyComponent& component : components)
        if (Transform* transform = std::get_if<Transform>(&component)) transform->position += glm::vec3(movement);
    return components;
}

// What is left of a group when its voxels and entries are taken out: its lights, scripts and so on. Empty: nothing.
std::vector<AnyComponent> restOfGroup(const World& world, Uuid group) {
    const GroupRef* ref = groupRefOf(world, group);
    std::vector<AnyComponent> rest = snapshot(world.registry(), world.find(group));
    if (const GroupDefinition* definition = world.assets().groups.get(ref->definition)) rest.insert(rest.end(), definition->components.begin(), definition->components.end());
    std::erase_if(rest, [](const AnyComponent& component) { return isOnlyForGroups(component.index()) || component.index() == componentIndex<GroupRef>(); });
    const bool hasAny = std::any_of(rest.begin(), rest.end(), [](const AnyComponent& component) {
        return component.index() != componentIndex<Name>() && component.index() != componentIndex<Transform>();
    });
    return hasAny ? rest : std::vector<AnyComponent>{};
}

// Why this entity has to stay on the level of the scene; empty = it need not.
std::string whyNotInGroup(const World& world, Uuid entity) {
    const Entity e = world.find(entity);
    if (world.registry().all_of<ActiveCamera>(e)) return "the active camera has to stay outside of groups. Make another camera active first, or leave this one out";
    if (world.registry().all_of<Environment>(e)) return "the scene settings belong to the scene and cannot be in a group";
    if (world.registry().all_of<Water>(e)) return "water belongs to the scene and cannot be in a group";
    return {};
}
std::string whyNotInside(const World& world, Uuid entity, Uuid definition) { // of a group with this definition
    const GroupRef* ref = groupRefOf(world, entity);
    if (ref && !definition.isNull() && containsDefinition(world, ref->definition, definition))
        return std::format("{} is or contains a linked copy of the group it would be in, and a group cannot contain itself", quoted(nameOf(world, entity)));
    return definition.isNull() ? std::string{} : whyNotInGroup(world, entity);
}

// Moves entities from one owner to another. Their ids stay the same where possible.
class Mover {
public:
    explicit Mover(const World& world) : world_(world) {}

    // Returns the id that it has there.
    Uuid move(Uuid entity, glm::ivec3 movement, Uuid to, uint32_t index, std::vector<Command>& commands) {
        const EntityKey from = keyOf(world_.registry(), world_.find(entity));
        if (gone_.insert({from.owner, from.id}).second) commands.push_back(DestroyEntity{from.id, from.owner});
        const Uuid id = (isTaken(world_, to, from.id) || !used_.insert(from.id).second) ? generateUuid() : from.id;
        commands.push_back(CreateEntity{id, movedComponents(world_, entity, movement), to, index});
        return id;
    }

private:
    const World& world_;
    std::set<std::pair<Uuid, Uuid>> gone_;
    std::set<Uuid> used_;
};

// Where a new group belongs in the order of the level, so that as little as possible of the picture changes: what
// was seen in front of a part of it stays in front, and the other way round (design v2.5 3.4). The index counts
// the members that are not selected.
uint32_t placeInOrder(const World& world, const std::vector<Uuid>& members, const Selection& selection, const VisibleVolume* looseOnes) {
    std::vector<std::vector<VisibleVolume>> selected; // in order
    struct Sibling {
        std::vector<VisibleVolume> volumes;
        std::size_t selectedBelow; // so many of `selected` come before it
    };
    std::vector<Sibling> siblings;
    std::size_t preferred = 0; // after the last selected group; loose voxels are the lowest of all
    for (const Uuid member : members) {
        std::vector<VisibleVolume> volumes = volumesIn(world, member, false);
        if (!selection.contains(member)) siblings.push_back({std::move(volumes), selected.size()});
        else {
            if (isGroup(world, member)) preferred = siblings.size();
            selected.push_back(std::move(volumes));
        }
    }
    const std::vector<VisibleVolume> loose = looseOnes ? std::vector{*looseOnes} : std::vector<VisibleVolume>{};
    std::vector<int> above(siblings.size(), 0), below(siblings.size(), 0); // how many selected ones want it there
    for (std::size_t s = 0; s < siblings.size(); ++s) {
        if (siblings[s].volumes.empty()) continue;
        above[s] += shareCells(siblings[s].volumes, loose);
        for (std::size_t i = 0; i < selected.size(); ++i) (i < siblings[s].selectedBelow ? above : below)[s] += shareCells(siblings[s].volumes, selected[i]);
    }
    int conflicts = 0;
    for (const int count : below) conflicts += count; // at index 0 everything else is above the group
    std::size_t best = 0;
    int fewest = conflicts;
    const auto distance = [&](std::size_t index) { return index > preferred ? index - preferred : preferred - index; };
    for (std::size_t index = 1; index <= siblings.size(); ++index) {
        conflicts += above[index - 1] - below[index - 1];
        if (conflicts < fewest || (conflicts == fewest && distance(index) < distance(best))) {
            fewest = conflicts;
            best = index;
        }
    }
    return uint32_t(best);
}

// Copies definitions with everything in them. What shares its contents among the originals does so among the copies.
struct Copier {
    const World& world;
    std::vector<Command> commands;
    std::map<Uuid, Uuid> copies; // by original

    Uuid copy(Uuid definition) {
        if (isMissing(world, definition)) return definition;
        if (const auto known = copies.find(definition); known != copies.end()) return known->second;
        const GroupDefinition& original = *world.assets().groups.get(definition);
        CreateDefinition created{generateUuid(), world.assets().groups.info(definition)->name, encodeVolume(original.voxels), original.children, false,
                                 original.components, original.imageOffset};
        for (EntityRecord& child : created.children) // the inner ones have to exist first
            for (AnyComponent& component : child.components)
                if (GroupRef* ref = std::get_if<GroupRef>(&component)) ref->definition = copy(ref->definition);
        copies.emplace(definition, created.id);
        commands.push_back(std::move(created));
        return copies.at(definition);
    }
};

std::set<Uuid> definitionsIn(const World& world, Uuid definition) { // itself, and those of all inner groups
    std::set<Uuid> found{definition};
    std::vector<Uuid> waiting{definition};
    while (!waiting.empty()) {
        const GroupDefinition* group = world.assets().groups.get(waiting.back());
        waiting.pop_back();
        if (!group) continue;
        for (const EntityRecord& child : group->children)
            if (const GroupRef* ref = componentOf<GroupRef>(child); ref && found.insert(ref->definition).second) waiting.push_back(ref->definition);
    }
    return found;
}

template <class Names> std::string unusedName(const Names& taken, const std::string& wanted) {
    std::string name = wanted;
    for (int i = 2; taken.contains(name); ++i) name = std::format("{} {}", wanted, i);
    return name;
}

// Chunks in which one material is replaced by another.
EditVolume replaceMaterial(const VoxelVolume& volume, Uuid owner, MaterialNumber from, MaterialNumber to) {
    EditVolume edit{owner, {}};
    if (!volume.usage.contains(from)) return edit;
    for (const auto& [coord, shared] : volume.chunks) {
        const Chunk& chunk = *shared;
        Chunk changed = chunk;
        if (chunk.cells.empty()) {
            if (chunk.uniform != from) continue;
            changed.uniform = to;
        } else {
            if (std::find(chunk.cells.begin(), chunk.cells.end(), from) == chunk.cells.end()) continue;
            std::replace(changed.cells.begin(), changed.cells.end(), from, to);
        }
        settle(changed);
        edit.chunks.push_back({coord, encodeChunk(changed)});
    }
    return edit;
}

} // namespace

std::string quoted(const std::string& name) {
    return "\"" + name + "\"";
}

// ---- levels ---------------------------------------------------------------------------------------

bool Selection::contains(Uuid entity) const {
    return std::find(entities.begin(), entities.end(), entity) != entities.end();
}

std::string whyClosed(const World& world, Uuid group) {
    const GroupRef* ref = groupRefOf(world, group);
    if (!ref) return "it is no group";
    if (isMissing(world, ref->definition)) return "the file of " + quoted(nameOf(world, group)) + " is missing or damaged";
    // Further away than any group whose voxels are in the world. Only an edited file can have that, and the numbers of
    // cells would not be large enough.
    if (glm::any(glm::greaterThan(glm::abs(gridOrigin(world.registry(), world.find(group))), kReach * 2)))
        return quoted(nameOf(world, group)) + " is far outside of the world. Give it another position first";
    return {};
}

std::optional<Level> levelOf(const World& world, Uuid group) {
    if (group.isNull()) return Level{.group = {}, .owner = {}, .voxels = &world.looseVoxels()};
    if (!whyClosed(world, group).empty()) return std::nullopt;
    const Uuid definition = groupRefOf(world, group)->definition;
    return Level{group, definition, gridOrigin(world.registry(), world.find(group)), world.volume(definition), world.assets().groups.get(definition)->imageOffset};
}

namespace {
// Loose voxels can only be in the world. Those of a group may stick out of it, if a file says so.
bool isRoomFor(const Level& to, const std::optional<CellBox>& inWorld) {
    return !to.group.isNull() || !inWorld || vx::contains({kWorldLo, kWorldHi}, *inWorld);
}
constexpr const char* kSticksOut = " reaches over the edge of the world. Move it inside first";
} // namespace

MaterialAsset withLayout(MaterialAsset material, TextureLayout layout) {
    const MaterialAsset before = material;
    material.layout = layout;
    for (std::size_t k = 0; k < kImageKinds; ++k) {
        SideImages& images = imagesOf(material, ImageKind(k));
        for (std::size_t i = 0; i < kSides; ++i)
            if (imageSide(layout, Side(i)) == Side(i) && images[i].isNull()) images[i] = imageOn(before, Side(i), ImageKind(k));
    }
    return material;
}

std::vector<Uuid> membersOf(const World& world, const Level& level) {
    if (level.group.isNull()) return world.sceneEntities();
    std::vector<Uuid> members;
    const std::vector<SceneTree::Node>& nodes = world.tree().nodes;
    const TreeNode* node = world.registry().try_get<TreeNode>(world.find(level.group));
    if (!node) return members;
    for (uint32_t i = node->index + 1; i < nodes[node->index].end; i = nodes[i].end) members.push_back(idOf(world.registry(), nodes[i].entity));
    return members;
}

Uuid memberId(const Level& level, Uuid record) {
    return level.group.isNull() ? record : combine(level.group, record);
}

Uuid groupAround(const World& world, Uuid entity) {
    const Entity e = world.find(entity), parent = e == entt::null ? e : parentOf(world, e);
    return parent == entt::null ? Uuid{} : idOf(world.registry(), parent);
}

Uuid memberWith(const World& world, const Level& level, Uuid entity) {
    if (entity == level.voxelEntity() || entity == kLooseVoxels) return {};
    for (Uuid inner = entity; !inner.isNull();) {
        const Uuid around = groupAround(world, inner);
        if (around == level.group) return inner;
        inner = around;
    }
    return {};
}

// ---- voxels in the world --------------------------------------------------------------------------

std::vector<VisibleVolume> visibleVolumes(const World& world, Uuid openGroup) {
    std::vector<VisibleVolume> volumes;
    for (const PlacedVolume& placed : placedVolumes(world, openGroup))
        if (const std::optional<CellBox> box = solidBounds(*placed.volume)) volumes.push_back({placed, box->movedBy(placed.origin)});
    return volumes;
}

std::optional<SceneHit> raycast(std::span<const VisibleVolume> volumes, const Ray& ray) {
    std::optional<SceneHit> nearest;
    for (const VisibleVolume& placed : volumes) { // later ones are in front of earlier ones in the same place
        const glm::vec3 a = (glm::vec3(placed.box.lo) - ray.origin) / ray.direction, b = (glm::vec3(placed.box.hi) - ray.origin) / ray.direction;
        const glm::vec3 enter = glm::min(a, b), leave = glm::max(a, b);
        const float from = std::max({enter.x, enter.y, enter.z, 0.0f}), to = std::min({leave.x, leave.y, leave.z});
        if (from > to || (nearest && from > nearest->distance + 0.5f)) continue; // false for not-a-number: then look closely
        const std::optional<VoxelHit> hit = vx::raycast(*placed.volume, {ray.origin - glm::vec3(placed.origin), ray.direction});
        if (!hit) continue;
        const glm::ivec3 cell = hit->cell + placed.origin;
        // The distances were computed from different origins, so equal ones may differ in the last bits.
        const bool sameFace = nearest && nearest->cell == cell && nearest->normal == hit->normal;
        if (nearest && !sameFace && hit->distance >= nearest->distance) continue;
        nearest = SceneHit{placed.entity, cell, hit->normal, hit->distance};
    }
    return nearest;
}

const VisibleVolume* seenAt(std::span<const VisibleVolume> volumes, glm::ivec3 cell) {
    for (std::size_t i = volumes.size(); i-- > 0;)
        if (cellAt(*volumes[i].volume, cell - volumes[i].origin) != kAir) return &volumes[i];
    return nullptr;
}

std::optional<CellBox> boundsOf(const World& world, Uuid entity) {
    std::optional<CellBox> all;
    if (entity == kLooseVoxels) return solidBounds(world.looseVoxels());
    for (const VisibleVolume& volume : volumesIn(world, entity, true)) include(all, volume.box);
    return all;
}

std::optional<CellBox> boundsOf(const World& world, const Level& level, const Selection& selection) {
    std::optional<CellBox> all;
    if (const std::optional<CellBox> cells = selection.cells.bounds()) include(all, cells->movedBy(level.origin));
    for (const Uuid entity : selection.entities) {
        std::optional<CellBox> box = boundsOf(world, entity);
        if (!box) box = cellOf(world, entity);
        if (box) include(all, *box);
    }
    return all;
}

std::optional<CellBox> boundsOfContents(const World& world, Uuid definition) {
    const GroupDefinition* group = world.assets().groups.get(definition);
    if (!group) return std::nullopt;
    std::optional<CellBox> all = solidBounds(group->voxels);
    for (const EntityRecord& child : group->children) {
        const GroupRef* ref = componentOf<GroupRef>(child);
        const Transform* place = componentOf<Transform>(child);
        if (const std::optional<CellBox> box = ref ? boundsOfContents(world, ref->definition) : std::nullopt)
            include(all, box->movedBy(place ? glm::ivec3(glm::round(place->position)) : glm::ivec3(0)));
    }
    return all;
}

Selection selectionIn(const World& world, const Level& level, const CellBox& box) {
    const entt::registry& registry = world.registry();
    Selection found;
    if (!registry.all_of<Hidden>(world.find(level.voxelEntity()))) found.cells = solidCells(*level.voxels, box.movedBy(-level.origin));
    for (const Uuid member : membersOf(world, level)) {
        if (registry.any_of<Hidden, ActiveCamera>(world.find(member))) continue;
        const std::optional<CellBox> bounds = boundsOf(world, level, {{}, {member}});
        if (bounds && contains(box, *bounds)) found.entities.push_back(member);
    }
    return found;
}

std::optional<CellBox> boundsOfScene(const World& world) {
    std::optional<CellBox> all;
    for (const VisibleVolume& volume : visibleVolumes(world, {})) include(all, volume.box);
    return all;
}

glm::ivec3 movementWithinWorld(const CellBox& box, glm::ivec3 movement) {
    // What sticks out already may at least come back.
    return glm::clamp(movement, glm::min(kWorldLo - box.lo, glm::ivec3(0)), glm::max(kWorldHi - box.hi, glm::ivec3(0)));
}

EditVolume setCells(const World& world, Uuid owner, const CellSet& cells, MaterialNumber material) {
    VolumeDraft draft(world.volume(owner));
    draft.set(cells, material);
    return {owner, draft.changes()};
}

VoxelVolume copyOf(const VoxelVolume& volume, const CellSet& cells, glm::ivec3 offset) {
    if (offset == glm::ivec3(0)) { // chunk by chunk: a selection can be as large as a landscape
        ChunkMap copy;
        for (const auto& [coord, bits] : cells.chunks()) {
            const Chunk* source = chunkAt(volume, coord);
            if (!source) continue;
            Chunk chunk = *source;
            MaterialNumber* row = nullptr;
            for (std::size_t i = 0; i < bits.size(); ++i) {
                if (bits[i] == ~0u) continue;
                if (!row) row = writableCells(chunk);
                for (uint32_t left = ~bits[i]; left != 0; left &= left - 1) row[i * gpu::kChunk + uint32_t(std::countr_zero(left))] = kAir;
            }
            copy.emplace_hint(copy.end(), coord, std::move(chunk));
        }
        return makeVolume(std::move(copy));
    }
    std::vector<VoxelRun> runs = runsIn(volume, cells);
    for (VoxelRun& run : runs) run = runAt(run.cell() + offset, run.material, run.length);
    VoxelVolume copy;
    applyRuns(copy, runs);
    return copy;
}

// ---- entities ---------------------------------------------------------------------------------------

bool isGroup(const World& world, Uuid entity) {
    return groupRefOf(world, entity) != nullptr;
}

std::string unusedEntityName(const World& world, const std::string& wanted) {
    std::set<std::string> taken;
    for (const auto [entity, name] : world.registry().view<const Name>().each()) taken.insert(name.value);
    return unusedName(taken, wanted);
}

Transform inFrontOfCamera(const World& world, const Level& level, float distance) {
    const auto cameras = world.registry().view<const ActiveCamera, const WorldTransform>();
    for (const Entity entity : cameras) {
        const glm::mat4& m = cameras.get<const WorldTransform>(entity).worldFromLocal;
        return {glm::vec3(m[3]) - glm::normalize(glm::vec3(m[2])) * distance - glm::vec3(level.origin), {1, 0, 0, 0}};
    }
    return {};
}

Plan addEntity(const World& world, const Level& level, const std::string& name, std::vector<AnyComponent> components) {
    const Uuid id = generateUuid();
    components.insert(components.begin(), Name{unusedEntityName(world, name)});
    return {.commands = {CreateEntity{id, std::move(components), level.owner}}, .problem = {}, .result = {{}, {memberId(level, id)}}};
}

Plan renameEntity(const World& world, Uuid entity, const std::string& name) {
    const EntityKey key = keyOf(world.registry(), world.find(entity));
    Plan plan{.commands = {SetComponent{key.id, Name{name}, key.owner}}, .problem = {}, .result = {}};
    // The contents of a group that is not linked follow its name. That is what the Blueprints panel shows later.
    if (const GroupRef* ref = groupRefOf(world, entity); ref && !isMissing(world, ref->definition))
        if (!world.assets().groups.get(ref->definition)->savedAsBlueprint && groupsUsing(world, ref->definition).size() == 1)
            plan.commands.push_back(RenameAsset{ref->definition, name});
    return plan;
}

Plan moveInTree(const World& world, std::span<const Uuid> entities, Uuid group, uint32_t index) {
    const std::optional<Level> to = levelOf(world, group);
    if (!to) return impossible(whyClosed(world, group));
    const std::vector<Uuid> members = membersOf(world, *to);
    index = std::min(index, uint32_t(members.size()));
    std::set<Uuid> moved; // members that are taken out of the order first
    for (const Uuid entity : entities)
        if (keyOf(world.registry(), world.find(entity)).owner == to->owner) moved.insert(entity);
    uint32_t next = 0; // the place of the next one, among those that are not moved
    for (uint32_t i = 0; i < index; ++i) next += !moved.contains(members[i]);

    Plan plan;
    Mover mover(world);
    std::vector<Uuid> order; // of the target, by record
    for (const Uuid member : members) order.push_back(keyOf(world.registry(), world.find(member)).id);
    std::vector<Uuid> movedRecords;
    for (const Uuid entity : entities) {
        const Entity e = world.find(entity);
        const EntityKey key = keyOf(world.registry(), e);
        if (key.owner == to->owner) {
            movedRecords.push_back(key.id);
            continue;
        }
        if (const std::string problem = whyNotInside(world, entity, to->owner); !problem.empty()) return impossible(problem);
        if (!group.isNull() && isInside(world, world.find(group), e)) return impossible("a group cannot be moved into itself");
    }
    std::vector<Uuid> after = order;
    std::erase_if(after, [&](Uuid id) { return std::find(movedRecords.begin(), movedRecords.end(), id) != movedRecords.end(); });
    after.insert(after.begin() + next, movedRecords.begin(), movedRecords.end());
    if (after == order && movedRecords.size() == entities.size()) return plan; // they are there already
    // Those that stay with their owner go to the end first, so that the others can be put in one after another.
    for (const Uuid id : movedRecords) plan.commands.push_back(MoveEntity{id, uint32_t(members.size()) - 1, to->owner});
    for (const Uuid entity : entities) {
        const EntityKey key = keyOf(world.registry(), world.find(entity));
        if (key.owner == to->owner) plan.commands.push_back(MoveEntity{key.id, next++, to->owner});
        else {
            const Uuid around = groupAround(world, entity);
            const glm::ivec3 from = around.isNull() ? glm::ivec3(0) : gridOrigin(world.registry(), world.find(around));
            plan.result.entities.push_back(memberId(*to, mover.move(entity, from - to->origin, to->owner, next++, plan.commands)));
            continue;
        }
        plan.result.entities.push_back(memberId(*to, key.id));
    }
    return plan;
}

// ---- groups -----------------------------------------------------------------------------------------

Plan groupSelection(const World& world, const Level& level, const Selection& selection) {
    const std::vector<Uuid> members = membersOf(world, level), selected = inOrder(members, selection);
    for (const Uuid entity : selected)
        if (const std::string problem = whyNotInGroup(world, entity); !problem.empty()) return impossible(problem);
    const std::optional<CellBox> box = boundsOf(world, level, selection);
    if (selected.empty() && selection.cells.empty()) return impossible("nothing is selected");

    const glm::ivec3 origin = box ? bottomCentre(*box) - level.origin : glm::ivec3(0); // in the level
    const VoxelVolume voxels = copyOf(*level.voxels, selection.cells, -origin);
    CreateDefinition definition{generateUuid(), unusedEntityName(world, "Group"), encodeVolume(voxels), {}, false, {}, level.imageOffset + origin};
    VisibleVolume loose{{{}, {}, &voxels, level.origin + origin, 0}, {}};
    if (const std::optional<CellBox> bounds = solidBounds(voxels)) loose.box = bounds->movedBy(loose.origin);
    const uint32_t index = placeInOrder(world, members, selection, voxels.chunks.empty() ? nullptr : &loose);

    Plan plan;
    if (!selection.cells.empty()) plan.commands.push_back(setCells(world, level.owner, selection.cells, kAir));
    for (const Uuid entity : selected) {
        const EntityKey key = keyOf(world.registry(), world.find(entity));
        plan.commands.push_back(DestroyEntity{key.id, key.owner});
        definition.children.push_back({key.id, movedComponents(world, entity, -origin)});
    }
    const Uuid id = generateUuid();
    CreateEntity group{id, {Name{definition.name}, Transform{glm::vec3(origin), {1, 0, 0, 0}}, GroupRef{definition.id}}, level.owner, index};
    plan.commands.push_back(std::move(definition));
    plan.commands.push_back(std::move(group));
    plan.result.entities = {memberId(level, id)};
    return plan;
}

Plan addToGroup(const World& world, const Level& level, const Selection& selection, Uuid group) {
    const std::optional<Level> to = levelOf(world, group);
    if (!to || group.isNull()) return impossible(whyClosed(world, group));
    if (world.registry().all_of<Hidden>(world.find(group))) return impossible("that group is hidden. Show it first");
    const std::vector<Uuid> members = membersOf(world, level);
    std::vector<Uuid> selected = inOrder(members, selection);
    std::erase(selected, group);
    if (selected.empty() && selection.cells.empty()) return impossible("nothing is selected");
    for (const Uuid entity : selected)
        if (const std::string problem = whyNotInside(world, entity, to->owner); !problem.empty()) return impossible(problem);

    Plan plan;
    const glm::ivec3 movement = level.origin - to->origin;
    if (!selection.cells.empty()) {
        // Where both have a voxel, the one of the group was visible, so it is kept.
        CellSet added = selection.cells.movedBy(movement);
        added.remove(solidCells(*to->voxels, *added.bounds()));
        plan.commands.push_back(setCells(world, level.owner, selection.cells, kAir));
        VolumeDraft draft(to->voxels);
        for (const VoxelRun& run : runsIn(*level.voxels, added.movedBy(-movement))) draft.set(runAt(run.cell() + movement, run.material, run.length));
        plan.commands.push_back(EditVolume{to->owner, draft.changes()});
    }
    Mover mover(world);
    uint32_t below = 0; // what was behind the group stays behind what is in it
    const auto place = std::find(members.begin(), members.end(), group);
    for (const Uuid entity : selected) {
        const bool isBelow = std::find(members.begin(), place, entity) != place;
        mover.move(entity, movement, to->owner, isBelow ? below++ : kAtTheEnd, plan.commands);
    }
    plan.result.entities = {group};
    return plan;
}

Plan takeOut(const World& world, const Level& level, const Selection& selection) {
    if (level.group.isNull()) return impossible("it is not in a group");
    const std::optional<Level> to = levelOf(world, groupAround(world, level.group));
    const std::vector<Uuid> selected = inOrder(membersOf(world, level), selection);
    if (!to || (selected.empty() && selection.cells.empty())) return impossible("nothing is selected");
    if (!selection.cells.empty() && world.registry().all_of<Hidden>(world.find(to->voxelEntity()))) return impossible("the loose voxels are hidden. Show them first");
    const glm::ivec3 movement = level.origin - to->origin;
    if (!selection.cells.empty() && !isRoomFor(*to, selection.cells.bounds()->movedBy(level.origin))) return impossible(quoted(nameOf(world, level.group)) + kSticksOut);
    Plan plan;
    if (!selection.cells.empty()) { // they were in front of the voxels around the group
        VolumeDraft draft(to->voxels);
        for (const VoxelRun& run : runsIn(*level.voxels, selection.cells)) draft.set(runAt(run.cell() + movement, run.material, run.length));
        plan.commands.push_back(setCells(world, level.owner, selection.cells, kAir));
        plan.commands.push_back(EditVolume{to->owner, draft.changes()});
        plan.result.cells = selection.cells.movedBy(movement);
    }
    const std::vector<Uuid> around = membersOf(world, *to);
    uint32_t index = uint32_t(std::find(around.begin(), around.end(), level.group) - around.begin()) + 1;
    Mover mover(world);
    for (const Uuid entity : selected) plan.result.entities.push_back(memberId(*to, mover.move(entity, movement, to->owner, index++, plan.commands)));
    return plan;
}

Plan ungroup(const World& world, const Level& level, std::span<const Uuid> groups) {
    Plan plan;
    Mover mover(world);
    VolumeDraft draft(level.voxels);
    std::vector<Uuid> order = membersOf(world, level); // as it changes on the way
    for (std::size_t i = 0; i < order.size(); ++i) { // from the lowest to the highest: that one is seen
        const Uuid group = order[i];
        if (std::find(groups.begin(), groups.end(), group) == groups.end()) continue;
        const Entity entity = world.find(group);
        const GroupRef* ref = groupRefOf(world, group);
        if (!ref) continue;
        const std::optional<Level> inside = levelOf(world, group);
        if (!inside) return impossible(whyClosed(world, group));
        if (world.registry().all_of<Hidden>(entity)) return impossible(quoted(nameOf(world, group)) + " is hidden. Show it first");
        if (!inside->voxels->chunks.empty() && world.registry().all_of<Hidden>(world.find(level.voxelEntity())))
            return impossible("the loose voxels are hidden. Show them first");
        const std::optional<CellBox> box = solidBounds(*inside->voxels);
        if (box && !isRoomFor(level, box->movedBy(inside->origin))) return impossible(quoted(nameOf(world, group)) + kSticksOut);

        const glm::ivec3 movement = inside->origin - level.origin;
        for (const VoxelRun& run : allRuns(*inside->voxels)) draft.set(runAt(run.cell() + movement, run.material, run.length));
        if (box) plan.result.cells.add(solidCells(*inside->voxels, *box).movedBy(movement));
        const EntityKey key = keyOf(world.registry(), entity);
        plan.commands.push_back(DestroyEntity{key.id, key.owner});
        order.erase(order.begin() + std::ptrdiff_t(i));
        if (std::vector<AnyComponent> rest = restOfGroup(world, group); !rest.empty()) {
            plan.commands.push_back(CreateEntity{key.id, std::move(rest), key.owner, uint32_t(i)});
            plan.result.entities.push_back(group);
            order.insert(order.begin() + std::ptrdiff_t(i++), group);
        }
        for (const Uuid child : membersOf(world, *inside)) {
            // Copies, not moves: other linked copies keep their contents.
            const Uuid record = keyOf(world.registry(), world.find(child)).id;
            const Uuid id = isTaken(world, level.owner, record) || std::find(order.begin(), order.end(), memberId(level, record)) != order.end() ? generateUuid() : record;
            plan.commands.push_back(CreateEntity{id, movedComponents(world, child, movement), level.owner, uint32_t(i)});
            plan.result.entities.push_back(memberId(level, id));
            order.insert(order.begin() + std::ptrdiff_t(i++), memberId(level, id));
        }
        --i; // the next one moved up
    }
    if (std::vector<ChunkChange> changes = draft.changes(); !changes.empty()) plan.commands.push_back(EditVolume{level.owner, std::move(changes)});
    if (plan.commands.empty()) return impossible("no group is selected");
    return plan;
}

Plan deleteSelection(const World& world, const Level& level, const Selection& selection) {
    Plan plan;
    if (!selection.cells.empty()) plan.commands.push_back(setCells(world, level.owner, selection.cells, kAir));
    for (const Uuid entity : inOrder(membersOf(world, level), selection)) {
        const EntityKey key = keyOf(world.registry(), world.find(entity));
        if (world.registry().all_of<ActiveCamera>(world.find(entity))) return impossible("the active camera is needed. Make another camera active first");
        plan.commands.push_back(DestroyEntity{key.id, key.owner});
    }
    return plan;
}

glm::ivec3 besideIt(const World& world, const Level& level, const Selection& selection) {
    const std::optional<CellBox> box = boundsOf(world, level, selection);
    if (!box) return {};
    const int width = box->size().x + 1;
    if (box->hi.x + width <= kWorldHi.x) return {width, 0, 0};
    return {box->lo.x - width >= kWorldLo.x ? -width : 0, 0, 0};
}

Plan duplicateEntities(const World& world, const Level& level, const Selection& selection, bool linked) {
    const std::vector<Uuid> members = membersOf(world, level), selected = inOrder(members, selection);
    if (selected.empty()) return {};
    const glm::ivec3 movement = besideIt(world, level, selection); // exactly on top of the original it could not be seen
    std::set<std::string> taken;
    for (const auto [entity, name] : world.registry().view<const Name>().each()) taken.insert(name.value);
    uint32_t index = uint32_t(std::find(members.begin(), members.end(), selected.back()) - members.begin()) + 1;
    Copier copier{world, {}, {}};
    Plan plan;
    std::vector<Command> created;
    for (const Uuid entity : selected) {
        if (world.registry().all_of<Environment>(world.find(entity))) return impossible("a scene has only one set of scene settings");
        std::vector<AnyComponent> components = movedComponents(world, entity, movement);
        std::erase_if(components, [](const AnyComponent& c) { return std::holds_alternative<ActiveCamera>(c); });
        for (AnyComponent& component : components) {
            if (Name* name = std::get_if<Name>(&component)) {
                name->value = unusedName(taken, name->value);
                taken.insert(name->value);
            }
            if (GroupRef* ref = std::get_if<GroupRef>(&component); ref && !linked) ref->definition = copier.copy(ref->definition);
        }
        const Uuid id = generateUuid();
        created.push_back(CreateEntity{id, std::move(components), level.owner, index++});
        plan.result.entities.push_back(memberId(level, id));
    }
    plan.commands = std::move(copier.commands);
    plan.commands.insert(plan.commands.end(), std::make_move_iterator(created.begin()), std::make_move_iterator(created.end()));
    return plan;
}

std::size_t linkedCopies(const World& world, Uuid definition) {
    std::size_t count = 0;
    for (const auto [entity, ref] : world.registry().view<const GroupRef>().each()) count += ref.definition == definition;
    return count;
}

namespace {
using Users = std::unordered_map<Uuid, std::vector<EntityKey>>; // from usersOfGroups(): it takes a moment, so only once for many groups

bool isShared(const World& world, const Users& users, Uuid group) {
    const GroupRef* ref = groupRefOf(world, group);
    if (!ref || isMissing(world, ref->definition)) return false;
    const EntityKey self = keyOf(world.registry(), world.find(group));
    const std::set<Uuid> inside = definitionsIn(world, ref->definition);
    return std::any_of(inside.begin(), inside.end(), [&](Uuid definition) {
        const GroupDefinition* contents = world.assets().groups.get(definition);
        if (contents && contents->savedAsBlueprint) return true;
        const auto all = users.find(definition);
        return all != users.end() && std::any_of(all->second.begin(), all->second.end(), [&](const EntityKey& user) { return user != self && !inside.contains(user.owner); });
    });
}
} // namespace

bool isAnyShared(const World& world, std::span<const Uuid> groups) {
    const Users users = usersOfGroups(world);
    return std::any_of(groups.begin(), groups.end(), [&](Uuid group) { return isShared(world, users, group); });
}
bool isShared(const World& world, Uuid group) {
    return isAnyShared(world, std::array{group});
}

Plan makeIndependent(const World& world, std::span<const Uuid> groups) {
    Copier copier{world, {}, {}};
    std::vector<Command> changes;
    std::set<std::pair<Uuid, Uuid>> done; // several entities can show one record
    const Users users = usersOfGroups(world);
    for (const Uuid group : groups) {
        if (!isShared(world, users, group)) continue;
        const EntityKey key = keyOf(world.registry(), world.find(group));
        if (!done.insert({key.owner, key.id}).second) continue;
        changes.push_back(SetComponent{key.id, GroupRef{copier.copy(groupRefOf(world, group)->definition)}, key.owner});
        copier.copies.clear(); // also of each other
    }
    Plan plan{.commands = std::move(copier.commands), .problem = {}, .result = {{}, {groups.begin(), groups.end()}}};
    plan.commands.insert(plan.commands.end(), std::make_move_iterator(changes.begin()), std::make_move_iterator(changes.end()));
    return plan;
}

// ---- blueprints ---------------------------------------------------------------------------------------

std::vector<Blueprint> blueprints(const World& world) {
    std::map<Uuid, std::size_t> uses;
    const std::vector<Uuid> inUse = definitionsInUse(world);
    for (const Uuid id : world.sceneEntities())
        if (const GroupRef* ref = groupRefOf(world, id)) ++uses[ref->definition];
    for (const Uuid owner : inUse)
        if (const GroupDefinition* group = world.assets().groups.get(owner))
            for (const EntityRecord& child : group->children)
                if (const GroupRef* ref = componentOf<GroupRef>(child)) ++uses[ref->definition];
    std::vector<Blueprint> list;
    for (const Uuid id : inUse) {
        const AssetInfo& info = *world.assets().groups.info(id);
        const bool isSaved = world.assets().groups.get(id)->savedAsBlueprint;
        if (isSaved || uses[id] > 1) list.push_back({id, info.name, uses[id], isSaved, info.missing});
    }
    std::sort(list.begin(), list.end(), [](const Blueprint& a, const Blueprint& b) { return std::tie(a.name, a.id) < std::tie(b.name, b.id); });
    return list;
}

Plan placeBlueprint(const World& world, const Level& level, Uuid definition, glm::ivec3 position) {
    const AssetInfo* info = world.assets().groups.info(definition);
    if (!info) return impossible("it does not exist any more");
    if (!level.owner.isNull() && containsDefinition(world, definition, level.owner))
        return impossible(quoted(info->name) + " is or contains the open group, and a group cannot contain itself");
    return addEntity(world, level, info->name, {Transform{glm::vec3(position - level.origin), {1, 0, 0, 0}}, GroupRef{definition}});
}

Plan deleteBlueprint(const World& world, Uuid definition, bool deleteCopies) {
    const GroupDefinition* group = world.assets().groups.get(definition);
    if (!group) return {};
    Plan plan;
    std::vector<EntityKey> users = groupsUsing(world, definition);
    if (deleteCopies) {
        for (const EntityKey& user : users) plan.commands.push_back(DestroyEntity{user.id, user.owner});
    } else if (!isMissing(world, definition)) {
        for (std::size_t i = 1; i < users.size(); ++i) { // the first one keeps the original
            Copier copier{world, {}, {}};
            const Uuid copy = copier.copy(definition);
            plan.commands.insert(plan.commands.end(), std::make_move_iterator(copier.commands.begin()), std::make_move_iterator(copier.commands.end()));
            plan.commands.push_back(SetComponent{users[i].id, GroupRef{copy}, users[i].owner});
        }
    }
    if (group->savedAsBlueprint) plan.commands.push_back(SaveBlueprint{definition, false});
    return plan;
}

// ---- the sun --------------------------------------------------------------------------------------------

SunAngles sunAngles(glm::vec3 towards) {
    towards = glm::normalize(towards);
    const float direction = glm::degrees(std::atan2(towards.x, -towards.z));
    return {direction < 0.0f ? direction + 360.0f : direction, glm::degrees(std::asin(glm::clamp(towards.y, -1.0f, 1.0f)))};
}

glm::vec3 towardsSun(SunAngles angles) {
    const float d = glm::radians(angles.direction), h = glm::radians(angles.height);
    return {std::cos(h) * std::sin(d), std::sin(h), -std::cos(h) * std::cos(d)};
}

glm::quat sunRotation(SunAngles angles) { // light travels along -z, so +z points to the sun
    return glm::normalize(glm::angleAxis(glm::radians(180.0f - angles.direction), glm::vec3(0, 1, 0)) *
                          glm::angleAxis(glm::radians(-angles.height), glm::vec3(1, 0, 0)));
}

// ---- materials ------------------------------------------------------------------------------------------

std::string unusedMaterialName(const World& world, const std::string& wanted) {
    std::set<std::string> taken;
    world.assets().materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo& info, const MaterialAsset&) { taken.insert(info.name); });
    return unusedName(taken, wanted);
}

namespace {
Plan createMaterial(const World& world, const std::string& name, const MaterialAsset& value) {
    const MaterialNumber number = world.nextMaterialNumber();
    if (number == kAir) return impossible(std::format("a project can have at most {} materials", kMaxMaterials));
    return {.commands = {CreateMaterial{generateUuid(), unusedMaterialName(world, name), number, value}}, .problem = {}, .result = {}, .material = number};
}
} // namespace

Plan newWater(const World& world) {
    const char* const kName = "Water";
    Water water{.rippleStrength = 0.3f};
    Plan plan;
    water.material = world.materialNamed(kName);
    if (water.material.isNull()) {
        plan = createMaterial(world, kName, {.albedo = {0.08f, 0.36f, 0.42f}, .roughness = 0.1f, .transmission = 0.85f, .tintDistance = 24.0f, .bending = 1.33f});
        if (!plan.problem.empty()) return plan;
        water.material = std::get<CreateMaterial>(plan.commands[0]).id;
    }
    Transform place;
    if (const std::optional<CellBox> scene = boundsOfScene(world)) place.position = glm::vec3((scene->lo.x + scene->hi.x) / 2, std::min(scene->lo.y + 4, scene->hi.y), (scene->lo.z + scene->hi.z) / 2);
    Plan entity = addEntity(world, {}, kName, {place, water});
    plan.commands.push_back(std::move(entity.commands[0]));
    plan.result = std::move(entity.result);
    return plan;
}

Plan newMaterial(const World& world) {
    return createMaterial(world, "Material", {});
}

Plan duplicateMaterial(const World& world, MaterialNumber material) {
    const MaterialAsset* original = world.material(material);
    return original ? createMaterial(world, world.assets().materials.info(world.materialId(material))->name + " copy", *original) : Plan{};
}

Plan deleteMaterial(const World& world, MaterialNumber material) {
    Plan plan;
    if (EditVolume edit = replaceMaterial(world.looseVoxels(), {}, material, kDefaultNumber); !edit.chunks.empty()) plan.commands.push_back(std::move(edit));
    // Also in groups that only the undo history still knows.
    world.assets().groups.forEach([&](AssetHandle<GroupDefinition>, const AssetInfo& info, const GroupDefinition& group) {
        if (EditVolume edit = replaceMaterial(group.voxels, info.id, material, kDefaultNumber); !edit.chunks.empty()) plan.commands.push_back(std::move(edit));
    });
    plan.commands.push_back(DestroyMaterial{world.materialId(material)});
    return plan;
}

Plan makeMaterialUnique(const World& world, Uuid owner, MaterialNumber material, const CellSet* cells) {
    const VoxelVolume* volume = world.volume(owner);
    Plan plan = duplicateMaterial(world, material);
    if (!volume || !plan.problem.empty() || plan.commands.empty()) return plan;
    EditVolume edit{owner, {}};
    if (cells) {
        VolumeDraft draft(volume);
        for (VoxelRun run : runsIn(*volume, *cells)) {
            if (run.material != material) continue;
            run.material = plan.material;
            draft.set(run);
        }
        edit.chunks = draft.changes();
    } else {
        edit = replaceMaterial(*volume, owner, material, plan.material);
    }
    if (edit.chunks.empty()) return impossible("none of these voxels has this material");
    plan.commands.push_back(std::move(edit));
    return plan;
}

AnyComponent firstValue(const World& world, Entity entity, std::size_t type) {
    const entt::registry& registry = world.registry();
    if (type == componentIndex<Character>()) {
        Character character;
        if (const std::optional<CellBox> box = boundsOf(world, idOf(registry, entity))) {
            const glm::vec3 size(box->size());
            character.width = std::clamp(std::max(size.x, size.z), 1.0f, 256.0f);
            character.height = std::clamp(size.y, 1.0f, 256.0f);
        }
        return character;
    }
    if (type == componentIndex<FollowCamera>()) {
        FollowCamera camera;
        for (const SceneTree::Node& node : world.tree().nodes) {
            const Character* const character = registry.try_get<Character>(node.entity);
            if (!character || node.parent != SceneTree::kTopLevel) continue;
            camera.target = idOf(registry, node.entity);
            camera.height = std::round(character->height * 0.9f);
            break;
        }
        return camera;
    }
    // Those of old projects do not say it and keep the other one.
    if (type == componentIndex<PointLight>()) return PointLight{.falloff = Falloff::Physical};
    if (type == componentIndex<SpotLight>()) return SpotLight{.falloff = Falloff::Physical};
    if (type == componentIndex<CameraEffects>()) return kNewCameraEffects;
    return defaultComponent(type);
}

} // namespace vx::editor
