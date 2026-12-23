#include "editor/actions.h"

#include "core/systems.h"
#include "core/voxel_ops.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <set>
#include <utility>

namespace vx::editor {
namespace {

const std::vector<Entity>& childrenOf(const ChildIndex& index, Uuid id) {
    static const std::vector<Entity> kNone;
    const auto it = index.find(id);
    return it == index.end() ? kNone : it->second;
}

template <class F> bool anyInSubtree(const entt::registry& registry, const ChildIndex& index, Entity entity, F&& f) {
    if (entity == entt::null) return false;
    if (f(entity)) return true;
    const std::vector<Entity>& children = childrenOf(index, idOf(registry, entity));
    return std::any_of(children.begin(), children.end(), [&](Entity child) { return anyInSubtree(registry, index, child, f); });
}

void appendDeletion(const entt::registry& registry, const ChildIndex& index, Uuid id, std::set<Uuid>& deleted, std::vector<Command>& commands) {
    for (const Entity child : childrenOf(index, id)) appendDeletion(registry, index, idOf(registry, child), deleted, commands);
    commands.push_back(DestroyEntity{id}); // children first: a parent cannot be destroyed
    deleted.insert(id);
}

const VoxelModelRef* voxelsOf(const World& world, Uuid entity) {
    const Entity e = world.find(entity);
    return e == entt::null ? nullptr : world.registry().try_get<VoxelModelRef>(e);
}

// Voxels that no entity shows any more would be out of reach.
void appendUnusedModels(const World& world, const std::set<Uuid>& deleted, std::vector<Command>& commands) {
    std::set<Uuid> models;
    for (const Uuid id : deleted)
        if (const VoxelModelRef* ref = voxelsOf(world, id); ref && !ref->model.isNull()) models.insert(ref->model);
    for (const Uuid model : models) {
        const std::vector<Uuid> users = entitiesUsing(world, model);
        if (std::all_of(users.begin(), users.end(), [&](Uuid user) { return deleted.contains(user); })) commands.push_back(DestroyModel{model});
    }
}

struct Copier {
    const World& world;
    ChildIndex index;
    bool linked;
    std::vector<Command> commands;
    std::map<Uuid, Uuid> models; // original -> copy: what shares its voxels in the original does so in the copy

    Uuid copyOf(Uuid model) {
        const AssetInfo* info = world.assets().models.info(model);
        if (linked || !info || info->missing) return model;
        const auto [entry, isNew] = models.try_emplace(model, Uuid{});
        if (isNew) {
            entry->second = generateUuid();
            commands.push_back(CreateModel{entry->second, info->name, encodeModel(*world.assets().models.get(model))});
        }
        return entry->second;
    }
    Uuid copy(Entity entity, Hierarchy place) {
        const entt::registry& registry = world.registry();
        CreateEntity copied{generateUuid(), {place}};
        for (AnyComponent& component : snapshot(registry, entity)) {
            // A scene has one of these.
            const bool unique = std::holds_alternative<ActiveCamera>(component) || std::holds_alternative<Environment>(component);
            if (unique || std::holds_alternative<Hierarchy>(component)) continue;
            if (VoxelModelRef* ref = std::get_if<VoxelModelRef>(&component)) ref->model = copyOf(ref->model);
            copied.components.push_back(std::move(component));
        }
        const Uuid id = copied.id;
        commands.push_back(std::move(copied));
        uint32_t order = 0;
        for (const Entity child : childrenOf(index, idOf(registry, entity))) copy(child, {id, order++});
        return id;
    }
};

// The position below `parent` that is at this place in the world.
glm::vec3 positionBelow(const World& world, Uuid parent, glm::vec3 worldPosition) {
    const Entity p = world.find(parent);
    if (p == entt::null) return worldPosition;
    const WorldTransform* pose = world.registry().try_get<WorldTransform>(p);
    const glm::mat4 worldFromParent = pose ? pose->worldFromLocal : parentMatrix(world.registry(), p);
    glm::vec3 position(glm::inverse(worldFromParent) * glm::vec4(worldPosition, 1.0f));
    // Undoing a rotated parent leaves tiny errors; without one the numbers stay whole.
    const glm::vec3 whole = glm::round(position);
    for (int i = 0; i < 3; ++i)
        if (std::abs(position[i] - whole[i]) < 1e-4f) position[i] = whole[i];
    return position;
}

void include(std::optional<CellBox>& all, const CellBox& box) {
    all = all ? CellBox{glm::min(all->lo, box.lo), glm::max(all->hi, box.hi)} : box;
}

constexpr const char* kPaletteFull = "at most 255 materials are possible in one group";

} // namespace

std::string quoted(const std::string& name) {
    return "\"" + name + "\"";
}

// ---- entities -----------------------------------------------------------------------------------

bool holdsActiveCamera(const World& world, Uuid entity) {
    const entt::registry& registry = world.registry();
    return anyInSubtree(registry, buildChildIndex(registry), world.find(entity), [&](Entity e) { return registry.all_of<ActiveCamera>(e); });
}

Uuid parentOf(const World& world, Uuid entity) {
    const Entity e = world.find(entity);
    const Hierarchy* h = e == entt::null ? nullptr : world.registry().try_get<Hierarchy>(e);
    return h ? h->parent : Uuid{};
}

bool isBelow(const World& world, Uuid entity, Uuid ancestor) {
    for (Uuid up = entity; !up.isNull(); up = parentOf(world, up))
        if (up == ancestor) return true;
    return false;
}

std::vector<Command> deleteEntity(const World& world, Uuid entity) {
    std::vector<Command> commands;
    if (world.find(entity) == entt::null || entity == kLooseVoxels) return commands;
    std::set<Uuid> deleted;
    appendDeletion(world.registry(), buildChildIndex(world.registry()), entity, deleted, commands);
    appendUnusedModels(world, deleted, commands);
    return commands;
}

uint32_t nextOrder(const World& world, Uuid parent) {
    uint32_t order = 0;
    const ChildIndex index = buildChildIndex(world.registry());
    for (const Entity child : childrenOf(index, parent))
        if (const Hierarchy* h = world.registry().try_get<Hierarchy>(child)) order = std::max(order, h->order + 1);
    return order;
}

std::string unusedEntityName(const World& world, const std::string& wanted) {
    std::set<std::string> taken;
    for (const auto [entity, name] : world.registry().view<const Name>().each()) taken.insert(name.value);
    std::string name = wanted;
    for (int i = 2; taken.contains(name); ++i) name = std::format("{} {}", wanted, i);
    return name;
}

Plan duplicateEntity(const World& world, Uuid entity, bool linked) {
    const Entity original = world.find(entity);
    if (original == entt::null) return {};
    if (entity == kLooseVoxels) return {.commands = {}, .created = {}, .problem = "the loose voxels cannot be duplicated. Select some of them and group those"};
    const Uuid parent = parentOf(world, entity);
    Copier copier{world, buildChildIndex(world.registry()), linked, {}, {}};
    Plan plan;
    plan.created = copier.copy(original, {parent, nextOrder(world, parent)});
    plan.commands = std::move(copier.commands);
    const std::optional<CellBox> box = boundsOf(world, entity);
    const WorldTransform* pose = world.registry().try_get<WorldTransform>(original);
    if (box && pose) { // exactly on top of the original it could not be seen
        const glm::vec3 place = glm::vec3(pose->worldFromLocal[3]) + glm::vec3(box->size().x + 1, 0, 0);
        plan.commands.push_back(SetComponent{plan.created, movedTo(world, entity, place)});
    }
    return plan;
}

Transform inFrontOfCamera(const World& world, float distance) {
    const auto cameras = world.registry().view<const ActiveCamera, const WorldTransform>();
    for (const Entity entity : cameras) {
        const glm::mat4& m = cameras.get<const WorldTransform>(entity).worldFromLocal;
        return {glm::vec3(m[3]) - glm::normalize(glm::vec3(m[2])) * distance, {1, 0, 0, 0}};
    }
    return {};
}

bool snapsToVoxels(const World& world, Uuid entity) {
    const entt::registry& registry = world.registry();
    return anyInSubtree(registry, buildChildIndex(registry), world.find(entity), [&](Entity e) { return registry.all_of<VoxelModelRef>(e); });
}

Transform movedTo(const World& world, Uuid entity, glm::vec3 worldPosition) {
    if (snapsToVoxels(world, entity)) worldPosition = glm::round(worldPosition);
    Transform result = world.registry().get<Transform>(world.find(entity));
    result.position = positionBelow(world, parentOf(world, entity), worldPosition);
    return result;
}

// ---- voxels in the world --------------------------------------------------------------------------

std::optional<PlacedVoxels> placedVoxels(const World& world, Uuid entity) {
    const VoxelModelRef* ref = voxelsOf(world, entity);
    if (!ref) return std::nullopt;
    const AssetHandle<VoxelModel> handle = world.assets().models.find(ref->model);
    const VoxelModel* model = world.assets().models.get(handle);
    const std::optional<glm::ivec3> origin = gridOrigin(world.registry(), world.find(entity));
    if (!model || world.assets().models.info(handle)->missing || !origin) return std::nullopt;
    PlacedVoxels placed{entity, ref->model, model, *origin, {*origin, *origin}};
    if (const std::optional<CellBox> box = solidBounds(*model)) placed.box = {box->lo + *origin, box->hi + *origin};
    return placed;
}

std::vector<PlacedVoxels> visibleVoxels(const World& world, Uuid front) {
    std::vector<PlacedVoxels> all;
    for (const auto [entity, id, ref] : world.registry().view<const PersistentId, const VoxelModelRef>(entt::exclude<Hidden>).each()) {
        std::optional<PlacedVoxels> placed = placedVoxels(world, id.value);
        if (placed && !placed->voxels->chunks.empty()) all.push_back(*placed);
    }
    const auto rank = [&](Uuid entity) { return entity == front ? 0 : entity == kLooseVoxels ? 2 : 1; }; // as in render/extract.cpp
    std::sort(all.begin(), all.end(), [&](const PlacedVoxels& a, const PlacedVoxels& b) {
        return std::pair(rank(a.entity), a.entity) < std::pair(rank(b.entity), b.entity);
    });
    return all;
}

std::optional<CellBox> boundsOf(const World& world, Uuid entity) {
    std::optional<CellBox> all;
    const entt::registry& registry = world.registry();
    anyInSubtree(registry, buildChildIndex(registry), world.find(entity), [&](Entity e) {
        const std::optional<PlacedVoxels> placed = placedVoxels(world, idOf(registry, e));
        if (placed && !placed->voxels->chunks.empty()) include(all, placed->box);
        return false; // look at all of them
    });
    return all;
}

std::optional<CellBox> boundsOfScene(const World& world) {
    std::optional<CellBox> all;
    for (const PlacedVoxels& placed : visibleVoxels(world, {})) include(all, placed.box);
    return all;
}

std::optional<SceneHit> raycast(std::span<const PlacedVoxels> voxels, const Ray& ray) {
    std::optional<SceneHit> nearest;
    for (const PlacedVoxels& placed : voxels) {
        const std::optional<VoxelHit> hit = raycast(*placed.voxels, {ray.origin - glm::vec3(placed.origin), ray.direction});
        if (!hit) continue;
        const glm::ivec3 cell = hit->cell + placed.origin;
        // The distances were computed from different origins, so equal ones may differ in the last bits.
        const bool sameFace = nearest && nearest->cell == cell && nearest->normal == hit->normal;
        if (nearest && (sameFace || hit->distance >= nearest->distance)) continue;
        nearest = SceneHit{placed.entity, cell, hit->normal, hit->distance};
    }
    return nearest;
}

const PlacedVoxels* seenAt(std::span<const PlacedVoxels> voxels, glm::ivec3 cell) {
    for (const PlacedVoxels& placed : voxels)
        if (cellAt(*placed.voxels, cell - placed.origin) != 0) return &placed;
    return nullptr;
}

VoxelChanges::Target* VoxelChanges::targetFor(Uuid entity) {
    if (const auto known = targets_.find(entity); known != targets_.end()) return &known->second;
    const Entity e = world_.find(entity);
    const std::optional<glm::ivec3> origin = e == entt::null ? std::nullopt : gridOrigin(world_.registry(), e);
    if (!origin) {
        problem_ = "the group has no position";
        return nullptr;
    }
    Target target{.origin = *origin, .model = {}};
    if (const VoxelModelRef* ref = voxelsOf(world_, entity); ref && !ref->model.isNull()) {
        const AssetInfo* info = world_.assets().models.info(ref->model);
        if (!info || info->missing) {
            problem_ = "the file with these voxels is missing or damaged";
            return nullptr;
        }
        target.model = ref->model;
        const auto [palette, isNew] = palettes_.try_emplace(ref->model);
        const VoxelModel& model = *world_.assets().models.get(ref->model);
        for (std::size_t slot = 1; isNew && slot < gpu::kPaletteSize; ++slot) {
            palette->second.taken[slot] = model.usage[slot] > 0;
            if (!model.palette[slot].isNull()) palette->second.slots.try_emplace(model.palette[slot], uint8_t(slot));
        }
    } else {
        target.model = generateUuid();
        palettes_.try_emplace(target.model);
        before_.push_back(CreateModel{target.model, nameOf(world_.registry(), e), encodeModel({})});
        before_.push_back(SetComponent{entity, VoxelModelRef{target.model}});
    }
    return &targets_.emplace(entity, target).first->second;
}

bool VoxelChanges::add(const Target& target, glm::ivec3 cell, uint8_t slot, int length) {
    const glm::ivec3 local = cell - target.origin;
    if (!isInReach(local) || local.x + length > kReach) {
        problem_ = std::format("the world of a group ends {} voxels from its position", kReach);
        return false;
    }
    SetVoxels& edit = edits_.try_emplace(target.model, SetVoxels{target.model, {}}).first->second;
    if (!edit.runs.empty()) { // one run is smaller than many
        VoxelRun& last = edit.runs.back();
        if (last.material == slot && last.y == local.y && last.z == local.z && last.x + last.length == local.x) {
            last.length = uint16_t(last.length + length);
            return true;
        }
    }
    edit.runs.push_back(runAt(local, slot, length));
    return true;
}

bool VoxelChanges::set(Uuid entity, glm::ivec3 cell, Uuid material, int length) {
    Target* target = targetFor(entity);
    if (!target) return false;
    if (!world_.assets().materials.get(material)) material = kDefaultMaterial;
    Palette& palette = palettes_.at(target->model);
    const auto known = palette.slots.find(material);
    if (known != palette.slots.end()) {
        palette.taken[known->second] = true;
        return add(*target, cell, known->second, length);
    }
    // An unassigned slot, or one that no voxel uses any more.
    std::array<bool, gpu::kPaletteSize> assigned{};
    for (const auto& [id, slot] : palette.slots) assigned[slot] = true;
    std::size_t slot = 0;
    for (const bool mayReplace : {false, true})
        for (std::size_t i = 1; slot == 0 && i < gpu::kPaletteSize; ++i)
            if (!palette.taken[i] && (mayReplace || !assigned[i])) slot = i;
    if (slot == 0) {
        problem_ = kPaletteFull;
        return false;
    }
    std::erase_if(palette.slots, [&](const auto& entry) { return entry.second == slot; });
    palette.slots.emplace(material, uint8_t(slot));
    palette.taken[slot] = true;
    before_.push_back(SetPaletteSlot{target->model, uint32_t(slot), material});
    return add(*target, cell, uint8_t(slot), length);
}

bool VoxelChanges::erase(Uuid entity, glm::ivec3 cell, int length) {
    Target* target = targetFor(entity);
    return target && add(*target, cell, 0, length);
}

std::vector<Command> VoxelChanges::take() {
    std::vector<Command> commands = std::exchange(before_, {});
    for (auto& [model, edit] : edits_) commands.push_back(std::move(edit));
    edits_.clear();
    targets_.clear();
    palettes_.clear();
    return commands;
}

// ---- groups -------------------------------------------------------------------------------------

Uuid groupToSelect(const World& world, Uuid hit, Uuid open) {
    if (hit == open || hit == kLooseVoxels) return {};
    for (Uuid entity = hit; !entity.isNull();) {
        const Uuid up = parentOf(world, entity);
        if (up == open) return entity;
        entity = up;
    }
    return {};
}

namespace {

// The materials and voxels of a selection, in cells of the world.
template <class F> bool forEachSelected(const World& world, const VoxelSelection& selection, F&& f) {
    const std::optional<PlacedVoxels> from = placedVoxels(world, selection.entity);
    if (!from) return false;
    for (const VoxelRun& run : runsIn(*from->voxels, selection.cells)) {
        const Uuid material = from->voxels->palette[run.material];
        if (!f(glm::ivec3(run.x, run.y, run.z) + from->origin, int(run.length), material.isNull() ? kDefaultMaterial : material)) return false;
    }
    return true;
}

Plan finish(VoxelChanges& changes, bool ok) {
    if (!ok) return {.commands = {}, .created = {}, .problem = changes.problem().empty() ? "nothing is selected" : changes.problem()};
    return {.commands = changes.take(), .created = {}, .problem = {}};
}

} // namespace

Plan groupVoxels(const World& world, const VoxelSelection& selection, bool keepOriginals) {
    const std::optional<PlacedVoxels> from = placedVoxels(world, selection.entity);
    const std::vector<VoxelRun> runs = from ? runsIn(*from->voxels, selection.cells) : std::vector<VoxelRun>{};
    if (runs.empty()) return {.commands = {}, .created = {}, .problem = "no voxels are selected"};

    std::optional<CellBox> box;
    for (const VoxelRun& run : runs) include(box, {{run.x, run.y, run.z}, {run.x + run.length, run.y + 1, run.z + 1}});
    const glm::ivec3 size = box->size();
    const glm::ivec3 corner = box->lo + glm::ivec3(size.x / 2, 0, size.z / 2); // it stands on its position
    VoxelModel model;
    std::vector<VoxelRun> own, erased;
    for (const VoxelRun& run : runs) {
        const glm::ivec3 cell(run.x, run.y, run.z);
        model.palette[run.material] = from->voxels->palette[run.material];
        own.push_back(runAt(cell - corner, run.material, run.length));
        erased.push_back(runAt(cell, 0, run.length));
    }
    if (std::any_of(own.begin(), own.end(), [](const VoxelRun& run) { return !isInReach(run); }))
        return {.commands = {}, .created = {}, .problem = "the selected voxels are too far apart for one group"};
    applySetVoxels(model, own);

    const Uuid parent = selection.entity == kLooseVoxels ? Uuid{} : selection.entity;
    const std::string name = unusedEntityName(world, "Group");
    glm::ivec3 place = corner + from->origin;
    if (keepOriginals) place.x += size.x + 1; // next to them
    const Uuid modelId = generateUuid();
    Plan plan{.commands = {}, .created = generateUuid(), .problem = {}};
    plan.commands.push_back(CreateModel{modelId, name, encodeModel(model)});
    plan.commands.push_back(CreateEntity{plan.created, {Name{name}, Hierarchy{parent, nextOrder(world, parent)},
                                                        Transform{positionBelow(world, parent, glm::vec3(place)), {1.0f, 0.0f, 0.0f, 0.0f}},
                                                        VoxelModelRef{modelId}}});
    if (!keepOriginals) plan.commands.push_back(SetVoxels{from->model, std::move(erased)});
    return plan;
}

Plan moveVoxels(const World& world, const VoxelSelection& selection, Uuid to) {
    if (to == selection.entity) return {};
    VoxelChanges changes(world);
    const bool ok = forEachSelected(world, selection, [&](glm::ivec3 cell, int length, Uuid material) {
        return changes.erase(selection.entity, cell, length) && changes.set(to, cell, material, length);
    });
    return finish(changes, ok);
}

Plan shiftVoxels(const World& world, const VoxelSelection& selection, glm::ivec3 offset) {
    VoxelChanges changes(world); // first all of them go, then they come back: the two places may overlap
    const bool ok = forEachSelected(world, selection, [&](glm::ivec3 cell, int length, Uuid) { return changes.erase(selection.entity, cell, length); }) &&
                    forEachSelected(world, selection, [&](glm::ivec3 cell, int length, Uuid material) {
                        return changes.set(selection.entity, cell + offset, material, length);
                    });
    return finish(changes, ok);
}

Plan paintVoxels(const World& world, const VoxelSelection& selection, Uuid material) {
    VoxelChanges changes(world);
    const bool ok = forEachSelected(world, selection, [&](glm::ivec3 cell, int length, Uuid) { return changes.set(selection.entity, cell, material, length); });
    return finish(changes, ok);
}

Plan eraseVoxels(const World& world, const VoxelSelection& selection) {
    VoxelChanges changes(world);
    const bool ok = forEachSelected(world, selection, [&](glm::ivec3 cell, int length, Uuid) { return changes.erase(selection.entity, cell, length); });
    return finish(changes, ok);
}

Plan ungroup(const World& world, Uuid entity) {
    const entt::registry& registry = world.registry();
    const Entity e = world.find(entity);
    if (e == entt::null || entity == kLooseVoxels) return {};
    const Uuid parent = parentOf(world, entity);
    const Uuid home = parent.isNull() ? kLooseVoxels : parent;
    Plan plan;
    const std::optional<PlacedVoxels> own = placedVoxels(world, entity);
    if (own) {
        VoxelChanges changes(world);
        for (const VoxelRun& run : allRuns(*own->voxels)) {
            const Uuid material = own->voxels->palette[run.material];
            if (!changes.set(home, glm::ivec3(run.x, run.y, run.z) + own->origin, material, run.length))
                return {.commands = {}, .created = {}, .problem = changes.problem()};
        }
        plan.commands = changes.take();
    } else if (voxelsOf(world, entity)) {
        return {.commands = {}, .created = {}, .problem = "the file with these voxels is missing or damaged"};
    }
    // The entity goes away, unless it is more than a group.
    const ChildIndex index = buildChildIndex(registry);
    if (registry.any_of<Camera, SunLight, PointLight, Environment>(e)) {
        if (own) plan.commands.push_back(RemoveComponent{entity, componentIndex<VoxelModelRef>()});
    } else {
        uint32_t order = nextOrder(world, parent);
        for (const Entity child : childrenOf(index, entity)) {
            const Uuid id = idOf(registry, child);
            plan.commands.push_back(SetComponent{id, Hierarchy{parent, order++}});
            const WorldTransform* pose = registry.try_get<WorldTransform>(child);
            if (!pose) continue;
            const Entity above = world.find(parent);
            const WorldTransform* p = above == entt::null ? nullptr : registry.try_get<WorldTransform>(above);
            const glm::mat4 worldFromParent = p ? p->worldFromLocal : above == entt::null ? glm::mat4(1.0f) : parentMatrix(registry, above);
            plan.commands.push_back(SetComponent{id, toTransform(glm::inverse(worldFromParent) * pose->worldFromLocal)});
        }
        plan.commands.push_back(DestroyEntity{entity});
    }
    if (own) appendUnusedModels(world, {entity}, plan.commands);
    return plan;
}

std::size_t linkedCopies(const World& world, Uuid entity) {
    const VoxelModelRef* ref = voxelsOf(world, entity);
    return ref && !ref->model.isNull() ? entitiesUsing(world, ref->model).size() - 1 : 0;
}

Plan makeIndependent(const World& world, Uuid entity) {
    const VoxelModelRef* ref = voxelsOf(world, entity);
    const AssetInfo* info = ref ? world.assets().models.info(ref->model) : nullptr;
    if (!info || info->missing || linkedCopies(world, entity) == 0) return {}; // it already is
    const Uuid id = generateUuid();
    return {.commands = {CreateModel{id, info->name, encodeModel(*world.assets().models.get(ref->model))}, SetComponent{entity, VoxelModelRef{id}}},
            .created = {}, .problem = {}};
}

// ---- the sun ------------------------------------------------------------------------------------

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
    return glm::angleAxis(glm::radians(180.0f - angles.direction), glm::vec3(0, 1, 0)) *
           glm::angleAxis(glm::radians(-angles.height), glm::vec3(1, 0, 0));
}

Transform sunTurnedTo(const World& world, Uuid sun, SunAngles angles) {
    const Entity entity = world.find(sun);
    Transform result = world.registry().get<Transform>(entity);
    const glm::quat parent = toTransform(parentMatrix(world.registry(), entity)).rotation;
    result.rotation = glm::normalize(glm::inverse(parent) * sunRotation(angles));
    return result;
}

// ---- materials ----------------------------------------------------------------------------------

std::string unusedMaterialName(const World& world, const std::string& wanted) {
    std::set<std::string> taken;
    world.assets().materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo& info, const MaterialAsset&) { taken.insert(info.name); });
    std::string name = wanted;
    for (int i = 2; taken.contains(name); ++i) name = std::format("{} {}", wanted, i);
    return name;
}

Plan duplicateMaterial(const World& world, Uuid material) {
    const AssetInfo* info = world.assets().materials.info(material);
    if (!info) return {};
    const Uuid id = generateUuid();
    return {.commands = {CreateMaterial{id, unusedMaterialName(world, info->name + " copy"), *world.assets().materials.get(material)}},
            .created = id, .problem = {}};
}

std::vector<Command> deleteMaterial(const World& world, Uuid material) {
    std::vector<Command> commands;
    for (const PaletteUse use : palettesUsing(world, material)) commands.push_back(SetPaletteSlot{use.model, use.slot, kDefaultMaterial});
    commands.push_back(DestroyMaterial{material});
    return commands;
}

Plan makeMaterialUnique(const World& world, Uuid entity, Uuid material) {
    const std::optional<PlacedVoxels> placed = placedVoxels(world, entity);
    Plan plan = duplicateMaterial(world, material);
    for (uint32_t slot = 1; placed && !plan.created.isNull() && slot < gpu::kPaletteSize; ++slot)
        if (placed->voxels->palette[slot] == material) plan.commands.push_back(SetPaletteSlot{placed->model, slot, plan.created});
    return plan;
}

Plan makeMaterialUnique(const World& world, const VoxelSelection& selection, Uuid material) {
    const std::optional<PlacedVoxels> placed = placedVoxels(world, selection.entity);
    if (!placed) return {};
    Plan plan = duplicateMaterial(world, material);
    const uint32_t slot = freeSlot(*placed->voxels);
    if (slot == 0) return {.commands = {}, .created = {}, .problem = kPaletteFull};
    std::vector<VoxelRun> runs = runsIn(*placed->voxels, selection.cells);
    std::erase_if(runs, [&](const VoxelRun& run) {
        const Uuid used = placed->voxels->palette[run.material];
        return (used.isNull() ? kDefaultMaterial : used) != material;
    });
    if (runs.empty()) return {.commands = {}, .created = {}, .problem = "none of the selected voxels has this material"};
    for (VoxelRun& run : runs) run.material = uint8_t(slot);
    plan.commands.push_back(SetPaletteSlot{placed->model, slot, plan.created});
    plan.commands.push_back(SetVoxels{placed->model, std::move(runs)});
    return plan;
}

} // namespace vx::editor
