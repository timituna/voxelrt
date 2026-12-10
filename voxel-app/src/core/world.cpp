#include "core/world.h"

#include <algorithm>
#include <type_traits>
#include <utility>

namespace vx {
namespace {

ApplyResult fail(std::string error) {
    ApplyResult r;
    r.ok = false;
    r.error = std::move(error);
    return r;
}

ApplyResult ok(Command inverse) {
    ApplyResult r;
    r.ok = true;
    r.inverse = std::move(inverse);
    return r;
}

// Calls f(std::type_identity<T>{}) for the AnyComponent alternative at `index`.
template <class F, std::size_t... I>
void withTypeImpl(std::size_t index, F&& f, std::index_sequence<I...>) {
    ((index == I ? (f(std::type_identity<std::variant_alternative_t<I, AnyComponent>>{}), 0) : 0),
     ...);
}
template <class F>
void withType(std::size_t index, F&& f) {
    withTypeImpl(index, std::forward<F>(f),
                 std::make_index_sequence<std::variant_size_v<AnyComponent>>{});
}

}  // namespace

World::World() {
    registry_.on_construct<PersistentId>().connect<&World::onIdConstruct>(*this);
    registry_.on_destroy<PersistentId>().connect<&World::onIdDestroy>(*this);
}

void World::onIdConstruct(entt::registry& registry, Entity entity) {
    index_[registry.get<PersistentId>(entity).value] = entity;
}

void World::onIdDestroy(entt::registry& registry, Entity entity) {
    index_.erase(registry.get<PersistentId>(entity).value);
}

Entity World::find(Uuid id) const {
    const auto it = index_.find(id);
    return it == index_.end() ? entt::null : it->second;
}

std::optional<AnyComponent> World::component(Entity entity, std::size_t type) const {
    std::optional<AnyComponent> out;
    withType(type, [&](auto tag) {
        using T = typename decltype(tag)::type;
        if (!registry_.all_of<T>(entity)) return;
        if constexpr (std::is_empty_v<T>) {
            out = AnyComponent{T{}};
        } else {
            out = AnyComponent{registry_.get<T>(entity)};
        }
    });
    return out;
}

std::vector<AnyComponent> World::snapshot(Entity entity) const {
    std::vector<AnyComponent> out;
    for (std::size_t i = 0; i < std::variant_size_v<AnyComponent>; ++i) {
        if (auto c = component(entity, i)) out.push_back(std::move(*c));
    }
    return out;
}

void World::emplace(Entity entity, const AnyComponent& value) {
    std::visit(
        [&](const auto& v) {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_empty_v<T>) {
                registry_.emplace_or_replace<T>(entity);
            } else {
                registry_.emplace_or_replace<T>(entity, v);
            }
        },
        value);
}

std::string World::validateComponent(Entity entity, const AnyComponent& value) const {
    if (const auto* h = std::get_if<Hierarchy>(&value)) {
        if (!h->parent.valid()) return {};
        const Entity parent = find(h->parent);
        if (parent == entt::null) return "parent " + toString(h->parent) + " does not exist";
        // Reject cycles: walk up from the new parent; we must not meet ourselves.
        Uuid self = entity == entt::null ? Uuid{} : registry_.get<PersistentId>(entity).value;
        Uuid cursor = h->parent;
        for (int depth = 0; cursor.valid() && depth < 4096; ++depth) {
            if (cursor == self) return "reparenting would create a cycle";
            const Entity e = find(cursor);
            if (e == entt::null || !registry_.all_of<Hierarchy>(e)) break;
            cursor = registry_.get<Hierarchy>(e).parent;
        }
    }
    if (const auto* t = std::get_if<Transform>(&value)) {
        if (!(t->scale > 0.0f)) return "scale must be positive";
    }
    if (const auto* r = std::get_if<VoxelModelRef>(&value)) {
        if (!assets_.find(r->model).valid()) return "model " + toString(r->model) + " does not exist";
    }
    return {};
}

ApplyResult World::apply(const Command& command) {
    return std::visit([&](const auto& c) { return applyOne(c); }, command);
}

// ---- entities --------------------------------------------------------------------------

ApplyResult World::applyOne(const CreateEntity& c) {
    if (!c.id.valid()) return fail("entity id is zero");
    if (find(c.id) != entt::null) return fail("entity " + toString(c.id) + " already exists");
    for (const AnyComponent& value : c.components) {
        if (auto error = validateComponent(entt::null, value); !error.empty()) return fail(error);
    }
    const Entity e = registry_.create();
    registry_.emplace<PersistentId>(e, PersistentId{c.id});
    for (const AnyComponent& value : c.components) emplace(e, value);
    if (!registry_.all_of<Name>(e)) registry_.emplace<Name>(e);
    return ok(DestroyEntity{c.id});
}

ApplyResult World::applyOne(const DestroyEntity& c) {
    const Entity e = find(c.id);
    if (e == entt::null) return fail("entity " + toString(c.id) + " does not exist");
    CreateEntity inverse{c.id, snapshot(e)};
    events_.enqueue(EntityDestroyed{c.id});
    registry_.destroy(e);
    return ok(std::move(inverse));
}

ApplyResult World::applyOne(const SetComponent& c) {
    const Entity e = find(c.id);
    if (e == entt::null) return fail("entity " + toString(c.id) + " does not exist");
    if (auto error = validateComponent(e, c.value); !error.empty()) return fail(error);
    const std::size_t type = c.value.index();
    std::optional<AnyComponent> old = component(e, type);
    emplace(e, c.value);
    if (old) return ok(SetComponent{c.id, std::move(*old)});
    return ok(RemoveComponent{c.id, type});
}

ApplyResult World::applyOne(const RemoveComponent& c) {
    const Entity e = find(c.id);
    if (e == entt::null) return fail("entity " + toString(c.id) + " does not exist");
    if (c.type >= std::variant_size_v<AnyComponent>) return fail("unknown component type");
    if (c.type == componentIndex<Name>()) return fail("every entity keeps its Name");
    std::optional<AnyComponent> old = component(e, c.type);
    if (!old) return fail("entity does not have that component");
    withType(c.type, [&](auto tag) { registry_.remove<typename decltype(tag)::type>(e); });
    return ok(SetComponent{c.id, std::move(*old)});
}

// ---- voxel models ---------------------------------------------------------------------

ApplyResult World::applyOne(const SetVoxels& c) {
    VoxelModel* model = assets_.get(assets_.find(c.model));
    if (model == nullptr) return fail("model " + toString(c.model) + " does not exist");
    if (auto error = validateEdits(*model, c.edits); !error.empty()) return fail(error);
    std::vector<VoxelEdit> inverse = applySetVoxels(*model, c.edits);
    return ok(SetVoxels{c.model, std::move(inverse)});
}

ApplyResult World::applyOne(const ResizeModel& c) {
    const auto handle = assets_.find(c.model);
    VoxelModel* model = assets_.get(handle);
    if (model == nullptr) return fail("model " + toString(c.model) + " does not exist");
    if (c.dims.x == 0 || c.dims.y == 0 || c.dims.z == 0 || c.dims.x > gpu::kMaxModelAxis ||
        c.dims.y > gpu::kMaxModelAxis || c.dims.z > gpu::kMaxModelAxis) {
        return fail("model dims must be 1..1024 per axis");
    }
    // Validate on a copy so a bad `restore` list leaves the model untouched.
    VoxelModel resized = *model;
    const glm::uvec3 oldDims = model->dims;
    std::vector<VoxelEdit> removed = resizeVoxelModel(resized, c.dims);
    if (auto error = validateEdits(resized, c.restore); !error.empty()) return fail(error);
    for (const VoxelEdit& e : c.restore) {
        if (occupied(resized, glm::uvec3(e.x, e.y, e.z))) {
            return fail("restore edits may only fill empty cells");
        }
    }
    applySetVoxels(resized, c.restore);
    *model = std::move(resized);
    return ok(ResizeModel{c.model, oldDims, std::move(removed)});
}

ApplyResult World::applyOne(const SetMaterial& c) {
    VoxelModel* model = assets_.get(assets_.find(c.model));
    if (model == nullptr) return fail("model " + toString(c.model) + " does not exist");
    const uint32_t count = static_cast<uint32_t>(model->materials.size());
    if (c.erase) {
        if (count == 0 || c.index != count - 1) return fail("only the last material can be erased");
        const bool used = std::any_of(model->cubes.begin(), model->cubes.end(),
                                      [&](const Cube& cube) { return cube.material == c.index; });
        if (used) return fail("material is still used by cubes");
        const gpu::Material old = model->materials.back();
        model->materials.pop_back();
        ++model->revision;
        return ok(SetMaterial{c.model, c.index, old, false});
    }
    if (c.index > count) return fail("material index out of range");
    if (c.index == count) {
        model->materials.push_back(c.value);
        ++model->revision;
        return ok(SetMaterial{c.model, c.index, {}, true});
    }
    const gpu::Material old = model->materials[c.index];
    model->materials[c.index] = c.value;
    ++model->revision;
    return ok(SetMaterial{c.model, c.index, old, false});
}

}  // namespace vx
