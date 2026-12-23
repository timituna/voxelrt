#include "editor/actions.h"

#include "core/raycast.h"
#include "core/systems.h"
#include "core/voxel_ops.h"

#include <algorithm>
#include <cmath>
#include <format>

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

void appendDeletion(const entt::registry& registry, const ChildIndex& index, Uuid id, std::vector<Command>& commands) {
    for (const Entity child : childrenOf(index, id)) appendDeletion(registry, index, idOf(registry, child), commands);
    commands.push_back(DestroyEntity{id}); // children first: a parent cannot be destroyed
}

Uuid appendCopy(const entt::registry& registry, const ChildIndex& index, Entity entity, Hierarchy place, std::vector<Command>& commands) {
    CreateEntity copy{generateUuid(), {place}};
    for (AnyComponent& component : snapshot(registry, entity)) {
        // A scene has one of these.
        const bool unique = std::holds_alternative<ActiveCamera>(component) || std::holds_alternative<Environment>(component);
        if (!unique && !std::holds_alternative<Hierarchy>(component)) copy.components.push_back(std::move(component));
    }
    const Uuid id = copy.id;
    commands.push_back(std::move(copy));
    uint32_t order = 0;
    for (const Entity child : childrenOf(index, idOf(registry, entity))) appendCopy(registry, index, child, {id, order++}, commands);
    return id;
}

template <class T> std::string unusedName(const AssetTable<T>& assets, const std::string& wanted) {
    const auto taken = [&](const std::string& name) {
        bool found = false;
        assets.forEach([&](AssetHandle<T>, const AssetInfo& info, const T&) { found |= info.name == name; });
        return found;
    };
    std::string name = wanted;
    for (int i = 2; taken(name); ++i) name = std::format("{} {}", wanted, i);
    return name;
}

} // namespace

std::string quoted(const std::string& name) {
    return "\"" + name + "\"";
}

// ---- entities -----------------------------------------------------------------------------------

bool holdsActiveCamera(const World& world, Uuid entity) {
    const entt::registry& registry = world.registry();
    return anyInSubtree(registry, buildChildIndex(registry), world.find(entity), [&](Entity e) { return registry.all_of<ActiveCamera>(e); });
}

std::vector<Command> deleteEntity(const World& world, Uuid entity) {
    std::vector<Command> commands;
    if (world.find(entity) != entt::null) appendDeletion(world.registry(), buildChildIndex(world.registry()), entity, commands);
    return commands;
}

uint32_t nextOrder(const World& world, Uuid parent) {
    uint32_t order = 0;
    const ChildIndex index = buildChildIndex(world.registry());
    for (const Entity child : childrenOf(index, parent))
        if (const Hierarchy* h = world.registry().try_get<Hierarchy>(child)) order = std::max(order, h->order + 1);
    return order;
}

Creation duplicateEntity(const World& world, Uuid entity) {
    const entt::registry& registry = world.registry();
    const Entity original = world.find(entity);
    if (original == entt::null) return {};
    const Hierarchy* h = registry.try_get<Hierarchy>(original);
    const Uuid parent = h ? h->parent : Uuid{};
    Creation copy;
    copy.id = appendCopy(registry, buildChildIndex(registry), original, {parent, nextOrder(world, parent)}, copy.commands);
    return copy;
}

Transform inFrontOfCamera(const World& world, float distance) {
    const auto cameras = world.registry().view<const ActiveCamera, const WorldTransform>();
    for (const Entity entity : cameras) {
        const glm::mat4& m = cameras.get<const WorldTransform>(entity).worldFromLocal;
        return {glm::vec3(m[3]) - glm::normalize(glm::vec3(m[2])) * distance, {1, 0, 0, 0}};
    }
    return {};
}

Transform onSurfaceInView(const World& world) {
    const entt::registry& registry = world.registry();
    Transform result = inFrontOfCamera(world, 80.0f);
    float nearest = 1000.0f;
    for (const auto [camera, pose] : registry.view<const ActiveCamera, const WorldTransform>().each()) {
        const Ray ray{glm::vec3(pose.worldFromLocal[3]), -glm::normalize(glm::vec3(pose.worldFromLocal[2]))};
        for (const auto [entity, id, ref] : registry.view<const PersistentId, const VoxelModelRef>(entt::exclude<Disabled>).each()) {
            const std::optional<PlacedModel> placed = placedModel(world, id.value);
            if (!placed) continue;
            const std::optional<VoxelHit> hit = raycast(*placed->model, {ray.origin - placed->origin, ray.direction});
            if (!hit || hit->distance >= nearest) continue;
            nearest = hit->distance;
            result.position = ray.origin + ray.direction * hit->distance;
        }
    }
    result.position = glm::round(result.position);
    return result;
}

bool snapsToVoxels(const World& world, Uuid entity) {
    const entt::registry& registry = world.registry();
    return anyInSubtree(registry, buildChildIndex(registry), world.find(entity), [&](Entity e) { return registry.all_of<VoxelModelRef>(e); });
}

Transform movedTo(const World& world, Uuid entity, glm::vec3 worldPosition) {
    const entt::registry& registry = world.registry();
    const Entity e = world.find(entity);
    if (snapsToVoxels(world, entity)) worldPosition = glm::round(worldPosition);
    Transform result = registry.get<Transform>(e);
    result.position = glm::vec3(glm::inverse(parentMatrix(registry, e)) * glm::vec4(worldPosition, 1.0f));
    // Undoing a rotated parent leaves tiny errors; without one the numbers stay whole.
    const glm::vec3 whole = glm::round(result.position);
    for (int i = 0; i < 3; ++i)
        if (std::abs(result.position[i] - whole[i]) < 1e-4f) result.position[i] = whole[i];
    return result;
}

std::optional<PlacedModel> placedModel(const World& world, Uuid entity) {
    const Entity e = world.find(entity);
    if (e == entt::null) return std::nullopt;
    const auto [ref, transform] = world.registry().try_get<VoxelModelRef, WorldTransform>(e);
    if (!ref || !transform) return std::nullopt;
    const AssetHandle<VoxelModel> handle = world.assets().models.find(ref->model);
    const VoxelModel* model = world.assets().models.get(handle);
    if (!model || world.assets().models.info(handle)->missing) return std::nullopt;
    return PlacedModel{ref->model, model, glm::vec3(transform->worldFromLocal[3]) - glm::vec3(model->pivot)};
}

std::optional<Box> voxelBounds(const World& world) {
    std::optional<Box> all;
    for (const auto [entity, id, ref] : world.registry().view<const PersistentId, const VoxelModelRef>(entt::exclude<Disabled>).each()) {
        const std::optional<PlacedModel> placed = placedModel(world, id.value);
        if (!placed) continue;
        const Box box{placed->origin, placed->origin + glm::vec3(placed->model->dims)};
        all = all ? Box{glm::min(all->lo, box.lo), glm::max(all->hi, box.hi)} : box;
    }
    return all;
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

// ---- models -------------------------------------------------------------------------------------

std::string unusedModelName(const World& world, const std::string& wanted) {
    return unusedName(world.assets().models, wanted);
}
std::string unusedMaterialName(const World& world, const std::string& wanted) {
    return unusedName(world.assets().materials, wanted);
}

Creation duplicateModel(const World& world, Uuid model) {
    const AssetInfo* info = world.assets().models.info(model);
    if (!info || info->missing) return {};
    const Uuid id = generateUuid();
    return {id, {CreateModel{id, unusedModelName(world, info->name + " copy"), encodeModel(*world.assets().models.get(model))}}};
}

std::vector<Command> deleteModel(const World& world, Uuid model) {
    std::vector<Command> commands;
    for (const Uuid entity : entitiesUsing(world, model)) commands.push_back(RemoveComponent{entity, componentIndex<VoxelModelRef>()});
    commands.push_back(DestroyModel{model});
    return commands;
}

Creation makeModelUnique(const World& world, Uuid entity) {
    const Entity e = world.find(entity);
    const VoxelModelRef* ref = e == entt::null ? nullptr : world.registry().try_get<VoxelModelRef>(e);
    if (!ref) return {};
    Creation copy = duplicateModel(world, ref->model);
    if (!copy.id.isNull()) copy.commands.push_back(SetComponent{entity, VoxelModelRef{copy.id}});
    return copy;
}

ResizeModel resizeAt(Uuid model, glm::uvec3 from, glm::uvec3 to, glm::ivec3 sides) {
    ResizeModel resize{.model = model, .dims = to};
    for (int i = 0; i < 3; ++i) {
        const int growth = int(to[i]) - int(from[i]);
        if (sides[i] < 0) resize.offset[i] = growth;
        else if (sides[i] == 0) resize.offset[i] = growth / 2;
    }
    return resize;
}

// ---- materials ----------------------------------------------------------------------------------

Creation duplicateMaterial(const World& world, Uuid material) {
    const AssetInfo* info = world.assets().materials.info(material);
    if (!info) return {};
    const Uuid id = generateUuid();
    return {id, {CreateMaterial{id, unusedMaterialName(world, info->name + " copy"), *world.assets().materials.get(material)}}};
}

std::vector<Command> deleteMaterial(const World& world, Uuid material) {
    std::vector<Command> commands;
    for (const PaletteUse use : palettesUsing(world, material)) commands.push_back(SetPaletteSlot{use.model, use.slot, kDefaultMaterial});
    commands.push_back(DestroyMaterial{material});
    return commands;
}

std::optional<uint8_t> slotFor(const World& world, Uuid model, Uuid material, std::vector<Command>& commands) {
    const VoxelModel* m = world.assets().models.get(model);
    if (!m) return std::nullopt;
    if (const uint32_t slot = slotOf(*m, material)) return uint8_t(slot);
    const uint32_t slot = freeSlot(*m);
    if (slot == 0) return std::nullopt;
    commands.push_back(SetPaletteSlot{model, slot, material});
    return uint8_t(slot);
}

std::vector<Command> removeUnusedSlots(const World& world, Uuid model) {
    std::vector<Command> commands;
    const VoxelModel* m = world.assets().models.get(model);
    for (uint32_t slot = 1; m && slot < gpu::kPaletteSize; ++slot)
        if (m->usage[slot] == 0 && !m->palette[slot].isNull()) commands.push_back(SetPaletteSlot{model, slot, Uuid{}});
    return commands;
}

Creation makeMaterialUnique(const World& world, Uuid model, Uuid material) {
    Creation copy = duplicateMaterial(world, material);
    const VoxelModel* m = world.assets().models.get(model);
    for (uint32_t slot = 1; m && !copy.id.isNull() && slot < gpu::kPaletteSize; ++slot)
        if (m->palette[slot] == material) copy.commands.push_back(SetPaletteSlot{model, slot, copy.id});
    return copy;
}

std::optional<Creation> makeMaterialUnique(const World& world, Uuid model, glm::ivec3 cell) {
    const VoxelModel* m = world.assets().models.get(model);
    if (!m || !isInside(*m, cell)) return std::nullopt;
    const glm::uvec3 p(cell);
    const Uuid material = m->palette[cellAt(*m, p.x, p.y, p.z)];
    const uint32_t slot = freeSlot(*m);
    if (slot == 0) return std::nullopt;
    Creation copy = duplicateMaterial(world, material.isNull() ? kDefaultMaterial : material);
    copy.commands.push_back(SetPaletteSlot{model, slot, copy.id});
    copy.commands.push_back(SetVoxels{model, {{uint16_t(p.x), uint16_t(p.y), uint16_t(p.z), uint8_t(slot)}}});
    return copy;
}

} // namespace vx::editor
