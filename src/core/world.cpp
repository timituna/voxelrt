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

    if (const auto* h = std::get_if<Hierarchy>(&component); h && !h->parent.isNull()) {
        if (find(h->parent) == entt::null) return "parent does not exist";
        for (Uuid ancestor = h->parent; !ancestor.isNull();) {
            if (ancestor == id) return "an entity cannot be its own ancestor";
            const Entity entity = find(ancestor);
            const Hierarchy* up = entity == entt::null ? nullptr : registry_.try_get<Hierarchy>(entity);
            ancestor = up ? up->parent : Uuid{};
        }
    }
    if (const auto* ref = std::get_if<VoxelModelRef>(&component)) {
        if (!ref->model.isNull() && !assets_.find(ref->model).isValid()) return "voxel model does not exist";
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
    std::optional<AnyComponent> previous = getComponent(registry_, entity, c.type);
    if (!previous) return fail(std::format("RemoveComponent: the entity has no {}", componentName(c.type)));

    std::visit([&]<class T>(const T&) { registry_.remove<T>(entity); }, *previous);
    return done(SetComponent{c.id, std::move(*previous)});
}

ApplyResult World::applyOne(const SetVoxels& c) {
    const AssetHandle<VoxelModel> handle = assets_.find(c.model);
    VoxelModel* model = assets_.get(handle);
    if (!model) return fail("SetVoxels: the voxel model does not exist");
    for (const VoxelEdit& e : c.edits) {
        if (e.x >= model->dims.x || e.y >= model->dims.y || e.z >= model->dims.z)
            return fail(std::format("SetVoxels: ({}, {}, {}) is outside the {} x {} x {} model", e.x, e.y, e.z,
                                    model->dims.x, model->dims.y, model->dims.z));
        if (e.material >= gpu::kMaterialCount)
            return fail(std::format("SetVoxels: material {} does not exist", e.material));
    }
    SetVoxels inverse{c.model, applySetVoxels(*model, c.edits)};
    assets_.markModified(handle);
    return done(std::move(inverse));
}

ApplyResult World::applyOne(const ResizeModel& c) {
    const AssetHandle<VoxelModel> handle = assets_.find(c.model);
    VoxelModel* model = assets_.get(handle);
    if (!model) return fail("ResizeModel: the voxel model does not exist");
    for (int axis = 0; axis < 3; ++axis) {
        if (c.dims[axis] < 1 || c.dims[axis] > kMaxModelDim)
            return fail(std::format("ResizeModel: each side must be between 1 and {}", kMaxModelDim));
    }
    for (const VoxelRun& run : c.restored) {
        const bool inside = run.length > 0 && uint32_t(run.x) + run.length <= c.dims.x && run.y < c.dims.y &&
                            run.z < c.dims.z;
        if (!inside || run.material == 0 || run.material >= gpu::kMaterialCount)
            return fail("ResizeModel: invalid restored cells");
    }
    const glm::uvec3 previousDims = model->dims;
    ResizeModel inverse{c.model, previousDims, applyResize(*model, c.dims, c.restored)};
    assets_.markModified(handle);
    return done(std::move(inverse));
}

// ---- read helpers -------------------------------------------------------------------------------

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
