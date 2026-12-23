#include "core/world.h"

#include "core/reflect.h"
#include "core/voxel_ops.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <format>
#include <utility>

namespace vx {
namespace {

ApplyResult fail(std::string error) {
    return {.ok = false, .error = std::move(error), .inverse = {}};
}
ApplyResult done(Command inverse) {
    return {.ok = true, .error = {}, .inverse = std::move(inverse)};
}

// Checks every field against the attribute given in its visit() entry.
struct FieldValidator {
    std::string error;

    void reject(const char* field, const char* why) {
        if (error.empty()) error = std::format("{} {}", field, why);
    }
    void operator()(const char*, const std::string&) {}
    void operator()(const char*, uint32_t) {}
    void operator()(const char*, bool) {}
    void operator()(const char*, Uuid, EntityRef) {}
    void operator()(const char*, Uuid, AssetRef) {}
    void operator()(const char* field, const glm::vec3& v) {
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) reject(field, "is not finite");
    }
    void operator()(const char* field, const glm::vec3& v, Color) {
        (*this)(field, v);
        if (v.x < 0.0f || v.y < 0.0f || v.z < 0.0f) reject(field, "has a negative component");
    }
    void operator()(const char* field, const glm::quat& q) {
        if (!(std::abs(glm::dot(q, q) - 1.0f) < 1e-3f)) reject(field, "is not a unit quaternion");
    }
    void operator()(const char* field, float value, Range r) {
        if (!(value >= r.min && value <= r.max))
            reject(field, std::format("must be between {} and {}", r.min, r.max).c_str());
    }
    void operator()(const char* field, float value, Angle a) { (*this)(field, value, Range{a.min, a.max}); }
    void operator()(const char* field, uint32_t value, Range r) { (*this)(field, static_cast<float>(value), r); }
};

void emplace(entt::registry& registry, Entity entity, const AnyComponent& component) {
    std::visit(
        [&]<class T>(const T& value) {
            if constexpr (std::is_empty_v<T>) registry.emplace_or_replace<T>(entity); // tags carry no value
            else registry.emplace_or_replace<T>(entity, value);
        },
        component);
}

// The entity that holds T, or entt::null. For the tags and settings that exist at most once.
template <class T> Entity holderOf(const entt::registry& registry) {
    const auto view = registry.view<const T>();
    return view.begin() == view.end() ? Entity{entt::null} : *view.begin();
}

bool hasChildren(const entt::registry& registry, Uuid id) {
    for (const auto [entity, hierarchy] : registry.view<const Hierarchy>().each()) {
        if (hierarchy.parent == id) return true;
    }
    return false;
}

} // namespace

World::World() {
    registry_.on_construct<PersistentId>().connect<&World::onIdAdded>(*this);
    registry_.on_destroy<PersistentId>().connect<&World::onIdRemoved>(*this);

    // What every World contains.
    assets_.materials.create({}, {.id = kDefaultMaterial, .name = "Default"});
    AssetInfo info{.id = kLooseModel, .name = "Loose voxels"};
    touch(info);
    assets_.materialsRevision = ++revision_;
    assets_.models.create({}, std::move(info));
    const Entity loose = registry_.create();
    registry_.emplace<PersistentId>(loose, kLooseVoxels);
    registry_.emplace<Name>(loose, "Loose voxels");
    registry_.emplace<VoxelModelRef>(loose, kLooseModel);
}

World::~World() {
    registry_.on_construct<PersistentId>().disconnect(this);
    registry_.on_destroy<PersistentId>().disconnect(this);
}

void World::onIdAdded(entt::registry& registry, Entity entity) {
    index_.emplace(registry.get<PersistentId>(entity).value, entity);
}

void World::onIdRemoved(entt::registry& registry, Entity entity) {
    index_.erase(registry.get<PersistentId>(entity).value);
}

Entity World::find(Uuid id) const {
    const auto it = index_.find(id);
    return it == index_.end() ? Entity{entt::null} : it->second;
}

ApplyResult World::apply(const Command& command) {
    return std::visit([this](const auto& c) { return applyOne(c); }, command);
}

std::string World::check(Uuid id, const AnyComponent& component) const {
    FieldValidator fields;
    AnyComponent copy = component; // visit() takes a mutable reference
    std::visit([&](auto& c) { visit(c, fields); }, copy);
    if (!fields.error.empty()) return fields.error;

    // Whatever moves them or gives them children would only be in the way of drawing (ADR-0032).
    if (id == kLooseVoxels && !std::holds_alternative<Disabled>(component)) return "the loose voxels can only be hidden";
    if (const auto* h = std::get_if<Hierarchy>(&component); h && !h->parent.isNull()) {
        if (find(h->parent) == entt::null) return "parent does not exist";
        if (h->parent == kLooseVoxels) return "the loose voxels cannot have children";
        for (Uuid ancestor = h->parent; !ancestor.isNull();) {
            if (ancestor == id) return "an entity cannot be its own ancestor";
            const Entity entity = find(ancestor);
            const Hierarchy* up = entity == entt::null ? nullptr : registry_.try_get<Hierarchy>(entity);
            ancestor = up ? up->parent : Uuid{};
        }
    }
    if (const auto* ref = std::get_if<VoxelModelRef>(&component)) {
        if (!ref->model.isNull() && !assets_.models.find(ref->model).isValid()) return "voxel model does not exist";
        if (ref->model == kLooseModel) return "the loose voxels belong to no group";
    }
    if (std::holds_alternative<Environment>(component)) {
        const Entity holder = holderOf<Environment>(registry_);
        if (holder != entt::null && holder != find(id)) return "the scene already has an Environment";
    }
    return {};
}

ApplyResult World::applyOne(const CreateEntity& c) {
    if (c.id.isNull()) return fail("CreateEntity: the id is null");
    if (find(c.id) != entt::null) return fail("CreateEntity: the id is already in use");
    std::bitset<kComponentTypeCount> seen;
    for (const AnyComponent& component : c.components) {
        const std::string_view name = componentName(component.index());
        if (seen.test(component.index())) return fail(std::format("CreateEntity: {} given twice", name));
        seen.set(component.index());
        if (const std::string error = check(c.id, component); !error.empty())
            return fail(std::format("CreateEntity: {}: {}", name, error));
    }
    if (!seen.test(componentIndex<Name>())) return fail("CreateEntity: a Name is required");
    if (seen.test(componentIndex<ActiveCamera>()) && holderOf<ActiveCamera>(registry_) != entt::null)
        return fail("CreateEntity: another entity is the active camera");

    const Entity entity = registry_.create();
    registry_.emplace<PersistentId>(entity, c.id);
    for (const AnyComponent& component : c.components) emplace(registry_, entity, component);
    return done(DestroyEntity{c.id});
}

ApplyResult World::applyOne(const DestroyEntity& c) {
    const Entity entity = find(c.id);
    if (entity == entt::null) return fail("DestroyEntity: the entity does not exist");
    if (c.id == kLooseVoxels) return fail("the loose voxels are always there");
    if (hasChildren(registry_, c.id)) return fail("DestroyEntity: the entity still has children");

    CreateEntity inverse{c.id, snapshot(registry_, entity)};
    registry_.destroy(entity);
    events_.enqueue(EntityDestroyed{c.id});
    return done(std::move(inverse));
}

ApplyResult World::applyOne(const SetComponent& c) {
    const Entity entity = find(c.id);
    if (entity == entt::null) return fail("SetComponent: the entity does not exist");
    if (const std::string error = check(c.id, c.value); !error.empty())
        return fail(std::format("SetComponent: {}: {}", componentName(c.value.index()), error));

    // Exactly one active camera: setting the tag moves it, and moving it back is the inverse.
    if (std::holds_alternative<ActiveCamera>(c.value)) {
        const Entity previous = holderOf<ActiveCamera>(registry_);
        if (previous != entt::null) registry_.remove<ActiveCamera>(previous);
        registry_.emplace<ActiveCamera>(entity);
        if (previous != entt::null) return done(SetComponent{idOf(registry_, previous), ActiveCamera{}});
        return done(RemoveComponent{c.id, c.value.index()});
    }

    std::optional<AnyComponent> previous = getComponent(registry_, entity, c.value.index());
    emplace(registry_, entity, c.value);
    if (previous) return done(SetComponent{c.id, std::move(*previous)});
    return done(RemoveComponent{c.id, c.value.index()});
}

ApplyResult World::applyOne(const RemoveComponent& c) {
    const Entity entity = find(c.id);
    if (entity == entt::null) return fail("RemoveComponent: the entity does not exist");
    if (c.type >= kComponentTypeCount) return fail("RemoveComponent: unknown component type");
    if (c.type == componentIndex<Name>()) return fail("RemoveComponent: every entity has a Name");
    if (c.id == kLooseVoxels && c.type != componentIndex<Disabled>()) return fail("the loose voxels can only be hidden");
    std::optional<AnyComponent> previous = getComponent(registry_, entity, c.type);
    if (!previous) return fail(std::format("RemoveComponent: the entity has no {}", componentName(c.type)));

    std::visit([&]<class T>(const T&) { registry_.remove<T>(entity); }, *previous);
    return done(SetComponent{c.id, std::move(*previous)});
}

// ---- voxels -------------------------------------------------------------------------------------

VoxelModel* World::editableModel(Uuid id) {
    const AssetHandle<VoxelModel> handle = assets_.models.find(id);
    const AssetInfo* info = assets_.models.info(handle);
    return info && !info->missing ? assets_.models.get(handle) : nullptr;
}

ApplyResult World::applyOne(const SetVoxels& c) {
    VoxelModel* model = editableModel(c.model);
    if (!model) return fail("SetVoxels: the voxel model does not exist");
    for (const VoxelRun& run : c.runs) {
        if (!isInReach(run)) return fail(std::format("voxels can be at most {} cells away from the middle", kReach));
    }
    SetVoxels inverse{c.model, applySetVoxels(*model, c.runs)};
    touch(*assets_.models.info(assets_.models.find(c.model)));
    return done(std::move(inverse));
}

ApplyResult World::applyOne(const SetPaletteSlot& c) {
    VoxelModel* model = editableModel(c.model);
    if (!model) return fail("SetPaletteSlot: the voxel model does not exist");
    if (c.slot < 1 || c.slot >= gpu::kPaletteSize) return fail("SetPaletteSlot: no such slot");
    if (!c.material.isNull() && !assets_.materials.find(c.material).isValid())
        return fail("SetPaletteSlot: the material does not exist");
    SetPaletteSlot inverse{c.model, c.slot, std::exchange(model->palette[c.slot], c.material)};
    touch(*assets_.models.info(assets_.models.find(c.model)));
    return done(inverse);
}

std::vector<ChunkCoord> World::takeDirtyChunks(AssetHandle<VoxelModel> handle) {
    VoxelModel* model = assets_.models.get(handle);
    return model ? std::exchange(model->dirtyChunks, {}) : std::vector<ChunkCoord>{};
}

// ---- assets and project -------------------------------------------------------------------------

ApplyResult World::applyOne(const CreateModel& c) {
    if (c.id.isNull()) return fail("CreateModel: the id is null");
    const AssetHandle<VoxelModel> existing = assets_.models.find(c.id);
    if (existing.isValid() && c.id != kLooseModel) return fail("CreateModel: the id is already in use");
    AssetInfo info{.id = c.id, .name = c.name, .revision = 0, .missing = !c.model};
    VoxelModel model;
    if (c.model) {
        std::string error;
        std::optional<VoxelModel> decoded = decodeModel(*c.model, error);
        if (!decoded) return fail("CreateModel: " + error);
        model = std::move(*decoded);
    }
    for (const Uuid material : model.palette) {
        if (!material.isNull() && !assets_.materials.find(material).isValid())
            return fail("CreateModel: the palette names a material that does not exist");
    }
    touch(info);
    if (existing.isValid()) { // the loose voxels always exist, so this replaces their contents
        VoxelModel& loose = *assets_.models.get(existing);
        AssetInfo& looseInfo = *assets_.models.info(existing);
        CreateModel inverse{c.id, looseInfo.name, looseInfo.missing ? nullptr : encodeModel(loose)};
        model.dirtyChunks = std::move(loose.dirtyChunks);
        for (const VoxelModel* m : {&loose, &model})
            for (const auto& [coord, chunk] : m->chunks) model.dirtyChunks.push_back(coord);
        std::sort(model.dirtyChunks.begin(), model.dirtyChunks.end());
        model.dirtyChunks.erase(std::unique(model.dirtyChunks.begin(), model.dirtyChunks.end()), model.dirtyChunks.end());
        loose = std::move(model);
        looseInfo = std::move(info);
        return done(std::move(inverse));
    }
    assets_.models.create(std::move(model), std::move(info));
    return done(DestroyModel{c.id});
}

ApplyResult World::applyOne(const DestroyModel& c) {
    const AssetHandle<VoxelModel> handle = assets_.models.find(c.id);
    const AssetInfo* info = assets_.models.info(handle);
    if (!info) return fail("DestroyModel: the voxel model does not exist");
    if (!entitiesUsing(*this, c.id).empty()) return fail("DestroyModel: entities still use the model");
    CreateModel inverse{c.id, info->name, info->missing ? nullptr : encodeModel(*assets_.models.get(handle))};
    assets_.models.destroy(handle);
    return done(std::move(inverse));
}

namespace {
std::string checkMaterial(const MaterialAsset& value) {
    FieldValidator fields;
    MaterialAsset copy = value;
    visit(copy, fields);
    return fields.error;
}
} // namespace

ApplyResult World::applyOne(const CreateMaterial& c) {
    if (c.id.isNull()) return fail("CreateMaterial: the id is null");
    if (assets_.materials.find(c.id).isValid()) return fail("CreateMaterial: the id is already in use");
    if (assets_.materials.count() >= gpu::kMaxMaterials)
        return fail(std::format("a project can have at most {} materials", gpu::kMaxMaterials));
    if (const std::string error = checkMaterial(c.value); !error.empty()) return fail("CreateMaterial: " + error);
    AssetInfo info{.id = c.id, .name = c.name};
    touch(info);
    assets_.materialsRevision = info.revision;
    assets_.materials.create(c.value, std::move(info));
    return done(DestroyMaterial{c.id});
}

ApplyResult World::applyOne(const DestroyMaterial& c) {
    const AssetHandle<MaterialAsset> handle = assets_.materials.find(c.id);
    const AssetInfo* info = assets_.materials.info(handle);
    if (!info) return fail("DestroyMaterial: the material does not exist");
    if (c.id == kDefaultMaterial) return fail("DestroyMaterial: the Default material is always needed");
    if (!palettesUsing(*this, c.id).empty()) return fail("DestroyMaterial: palettes still use the material");
    CreateMaterial inverse{c.id, info->name, *assets_.materials.get(handle)};
    assets_.materials.destroy(handle);
    assets_.materialsRevision = ++revision_;
    return done(std::move(inverse));
}

ApplyResult World::applyOne(const SetMaterial& c) {
    const AssetHandle<MaterialAsset> handle = assets_.materials.find(c.id);
    MaterialAsset* material = assets_.materials.get(handle);
    if (!material) return fail("SetMaterial: the material does not exist");
    if (const std::string error = checkMaterial(c.value); !error.empty()) return fail("SetMaterial: " + error);
    touch(*assets_.materials.info(handle));
    assets_.materialsRevision = revision_;
    return done(SetMaterial{c.id, std::exchange(*material, c.value)});
}

ApplyResult World::applyOne(const RenameAsset& c) {
    AssetInfo* info = assets_.models.info(assets_.models.find(c.id));
    if (!info) info = assets_.materials.info(assets_.materials.find(c.id));
    if (!info) return fail("RenameAsset: the asset does not exist");
    if (c.name.empty()) return fail("RenameAsset: a name is required");
    return done(RenameAsset{c.id, std::exchange(info->name, c.name)}); // names are stored outside the model files
}

ApplyResult World::applyOne(const SetVoxelSize& c) {
    if (!std::isfinite(c.metres) || c.metres <= 0.0f) return fail("SetVoxelSize: must be greater than zero");
    return done(SetVoxelSize{std::exchange(voxelSize_, c.metres)});
}

// ---- read helpers -------------------------------------------------------------------------------

std::vector<Uuid> entitiesUsing(const World& world, Uuid model) {
    std::vector<Uuid> users;
    for (const auto [entity, id, ref] : world.registry().view<const PersistentId, const VoxelModelRef>().each())
        if (ref.model == model) users.push_back(id.value);
    std::sort(users.begin(), users.end()); // not in storage order, which differs between runs
    return users;
}

std::vector<PaletteUse> palettesUsing(const World& world, Uuid material) {
    std::vector<PaletteUse> uses;
    world.assets().models.forEach([&](AssetHandle<VoxelModel>, const AssetInfo& info, const VoxelModel& model) {
        for (uint32_t slot = 1; slot < gpu::kPaletteSize; ++slot)
            if (model.palette[slot] == material) uses.push_back({info.id, slot});
    });
    return uses;
}

Uuid idOf(const entt::registry& registry, Entity entity) {
    return registry.get<PersistentId>(entity).value;
}

const std::string& nameOf(const entt::registry& registry, Entity entity) {
    return registry.get<Name>(entity).value;
}

bool hasComponent(const entt::registry& registry, Entity entity, std::size_t type) {
    bool found = false;
    forEachComponentType([&]<class T>(std::type_identity<T>) {
        if (componentIndex<T>() == type) found = registry.all_of<T>(entity);
    });
    return found;
}

std::optional<AnyComponent> getComponent(const entt::registry& registry, Entity entity, std::size_t type) {
    std::optional<AnyComponent> result;
    forEachComponentType([&]<class T>(std::type_identity<T>) {
        if (componentIndex<T>() != type || !registry.all_of<T>(entity)) return;
        if constexpr (std::is_empty_v<T>) result = T{}; // EnTT stores no instance of empty types
        else result = registry.get<T>(entity);
    });
    return result;
}

AnyComponent defaultComponent(std::size_t type) {
    AnyComponent result;
    forEachComponentType([&]<class T>(std::type_identity<T>) {
        if (componentIndex<T>() == type) result = T{};
    });
    return result;
}

std::vector<AnyComponent> snapshot(const entt::registry& registry, Entity entity) {
    std::vector<AnyComponent> components;
    for (std::size_t type = 0; type < kComponentTypeCount; ++type) {
        if (auto component = getComponent(registry, entity, type)) components.push_back(std::move(*component));
    }
    return components;
}

ChildIndex buildChildIndex(const entt::registry& registry) {
    ChildIndex children;
    for (const auto [entity, id] : registry.view<const PersistentId>().each()) {
        const Hierarchy* h = registry.try_get<Hierarchy>(entity);
        children[h ? h->parent : Uuid{}].push_back(entity);
    }
    const auto key = [&](Entity entity) {
        const Hierarchy* h = registry.try_get<Hierarchy>(entity);
        return std::pair{h ? h->order : 0u, idOf(registry, entity)};
    };
    for (auto& [parent, siblings] : children) {
        std::sort(siblings.begin(), siblings.end(), [&](Entity a, Entity b) { return key(a) < key(b); });
    }
    return children;
}

} // namespace vx
