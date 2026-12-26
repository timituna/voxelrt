#include "core/world.h"

#include "core/reflect.h"
#include "core/voxel_ops.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <bitset>
#include <cmath>
#include <format>
#include <set>
#include <utility>

namespace vx {
namespace {

ApplyResult fail(std::string error) {
    return {.ok = false, .error = std::move(error), .inverse = {}};
}
ApplyResult done(Command inverse) {
    return {.ok = true, .error = {}, .inverse = std::move(inverse)};
}

uint64_t newIdentity() { // for all Worlds: the renderer tells volumes apart by it
    static std::atomic<uint64_t> last{0};
    return ++last;
}

constexpr const char* kInContents = "it belongs to the contents of the group, which all of its copies share";

// Checks every field against the attribute given in its visit() entry.
struct FieldValidator {
    std::string error;

    void reject(const char* field, const char* why) {
        if (error.empty()) error = std::format("{} {}", field, why);
    }
    void operator()(const char*, const std::string&) {}
    void operator()(const char*, uint32_t) {}
    void operator()(const char*, bool) {}
    void operator()(const char*, Uuid, AssetRef) {}
    void operator()(const char*, Uuid, ImageRef) {}
    void operator()(const char*, Uuid, ObjectRef) {} // the object may come and go
    void operator()(const char*, Uuid, MaterialRef) {} // likewise
    template <class E> void operator()(const char* field, const E& value, Choices choices) {
        if (std::size_t(value) >= choices.names.size()) reject(field, "is not one of the choices");
    }
    void operator()(const char* field, const std::vector<ScriptUse>& list) {
        const auto isFinite = [](const PropertyValue& value) {
            if (const double* number = std::get_if<double>(&value)) return std::isfinite(*number);
            if (const glm::vec2* v = std::get_if<glm::vec2>(&value)) return std::isfinite(v->x) && std::isfinite(v->y);
            if (const glm::vec3* v = std::get_if<glm::vec3>(&value)) return std::isfinite(v->x) && std::isfinite(v->y) && std::isfinite(v->z);
            return true;
        };
        for (const ScriptUse& use : list)
            for (const ScriptProperty& property : use.properties)
                if (property.name.empty() || !isFinite(property.value)) reject(field, "has an impossible property");
    }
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

void sortComponents(std::vector<AnyComponent>& components) {
    std::sort(components.begin(), components.end(), [](const AnyComponent& a, const AnyComponent& b) { return a.index() < b.index(); });
}

void replaceIn(std::vector<AnyComponent>& components, const AnyComponent& value) { // keeps them in AnyComponent order
    const auto at = std::lower_bound(components.begin(), components.end(), value.index(),
                                     [](const AnyComponent& c, std::size_t type) { return c.index() < type; });
    if (at != components.end() && at->index() == value.index()) *at = value;
    else components.insert(at, value);
}

template <class List, class Id> auto findById(List& list, const Id& id) {
    return std::find_if(list.begin(), list.end(), [&](const auto& item) { return item.id == id; });
}

} // namespace

World::World() : materialIds_(2), numbersUsed_(2, true) {
    registry_.on_construct<PersistentId>().connect<&World::onIdAdded>(*this);
    registry_.on_destroy<PersistentId>().connect<&World::onIdRemoved>(*this);

    // What every World contains.
    assets_.materials.create({}, {.id = kDefaultMaterial, .name = "Default", .number = kDefaultNumber});
    materialIds_[kDefaultNumber] = kDefaultMaterial;
    loose_.identity = newIdentity();
    loose_.revision = ++revision_;
    materialsRevision_ = structure_ = ++revision_;
    const Entity loose = registry_.create();
    registry_.emplace<PersistentId>(loose, kLooseVoxels);
    registry_.emplace<Name>(loose, "Loose voxels");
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

Entity World::findInScene(Uuid id) const {
    const Entity entity = find(id);
    return entity == entt::null || registry_.all_of<Derived>(entity) ? Entity{entt::null} : entity;
}

const VoxelVolume* World::volume(Uuid owner) const {
    if (owner.isNull()) return &loose_;
    const AssetHandle<GroupDefinition> handle = assets_.groups.find(owner);
    const AssetInfo* info = assets_.groups.info(handle);
    return info && !info->missing ? &assets_.groups.get(handle)->voxels : nullptr;
}

GroupDefinition* World::editableGroup(Uuid id) {
    const AssetHandle<GroupDefinition> handle = assets_.groups.find(id);
    const AssetInfo* info = assets_.groups.info(handle);
    return info && !info->missing ? assets_.groups.get(handle) : nullptr;
}

std::vector<AnyComponent>* World::componentsIn(Uuid owner, Uuid id) {
    GroupDefinition* group = editableGroup(owner);
    if (!group) return nullptr;
    if (id == owner) return &group->components;
    const auto record = findById(group->children, id);
    return record == group->children.end() ? nullptr : &record->components;
}

VoxelVolume* World::editableVolume(Uuid owner) {
    if (owner.isNull()) return &loose_;
    GroupDefinition* group = editableGroup(owner);
    return group ? &group->voxels : nullptr;
}

ApplyResult World::apply(const Command& command) {
    return std::visit([this](const auto& c) { return applyOne(c); }, command);
}

// ---- entities -----------------------------------------------------------------------------------

// How deep groups are in each other from here inwards, counting the first. They never form a circle.
std::size_t World::levelsIn(Uuid definition) const {
    std::set<Uuid> level{definition};
    for (std::size_t count = 0;; ++count) {
        if (level.empty()) return count;
        std::set<Uuid> next;
        for (const Uuid id : level)
            if (const GroupDefinition* group = assets_.groups.get(id))
                for (const EntityRecord& child : group->children)
                    if (const GroupRef* ref = componentOf<GroupRef>(child)) next.insert(ref->definition);
        level = std::move(next);
    }
}
std::size_t World::levelsAround(Uuid definition) const { // and from there outwards
    if (!assets_.groups.find(definition).isValid() || assets_.groups.count() < kMostLevels) return 1; // new, or it cannot matter
    std::set<Uuid> level{definition};
    for (std::size_t count = 0;; ++count) {
        if (level.empty()) return count;
        std::set<Uuid> next;
        assets_.groups.forEach([&](AssetHandle<GroupDefinition>, const AssetInfo& info, const GroupDefinition& group) {
            if (std::any_of(group.children.begin(), group.children.end(), [&](const EntityRecord& child) {
                    const GroupRef* ref = componentOf<GroupRef>(child);
                    return ref && level.contains(ref->definition);
                })) next.insert(info.id);
        });
        level = std::move(next);
    }
}

std::string World::check(Uuid owner, Uuid id, const AnyComponent& component) const {
    FieldValidator fields;
    AnyComponent copy = component; // visit() takes a mutable reference
    std::visit([&](auto& c) { visit(c, fields); }, copy);
    if (!fields.error.empty()) return fields.error;

    if (id == kLooseVoxels && !std::holds_alternative<Disabled>(component)) return "the loose voxels can only be hidden";
    if (!owner.isNull() && id == owner && !belongsToContents(component.index())) return "it belongs to each copy of a group, not to the contents";
    if (const auto* scripts = std::get_if<Scripts>(&component))
        for (std::size_t i = 0; i < scripts->list.size(); ++i) {
            if (!assets_.scripts.find(scripts->list[i].script).isValid()) return "the script does not exist";
            for (std::size_t j = 0; j < i; ++j)
                if (scripts->list[j].script == scripts->list[i].script) return "an object cannot have the same script twice";
        }
    if (const auto* ref = std::get_if<GroupRef>(&component)) {
        if (!assets_.groups.find(ref->definition).isValid()) return "the group definition does not exist";
        if (!owner.isNull() && containsDefinition(*this, ref->definition, owner)) return "a group cannot contain a copy of itself";
        if (!owner.isNull() && levelsAround(owner) + levelsIn(ref->definition) > kMostLevels) return std::format("groups can be at most {} deep in each other", kMostLevels);
    }
    if (!owner.isNull()) {
        if (std::holds_alternative<ActiveCamera>(component)) return "only a camera outside of groups can be the one that is used";
        if (std::holds_alternative<Environment>(component)) return "the Environment belongs to the scene, not to a group";
        if (std::holds_alternative<Water>(component)) return "water belongs to the scene, not to a group";
    } else if (std::holds_alternative<Environment>(component)) {
        const Entity holder = holderOf<Environment>(registry_);
        if (holder != entt::null && holder != find(id)) return "the scene already has an Environment";
    }
    return {};
}

std::string World::checkAll(Uuid owner, Uuid id, const std::vector<AnyComponent>& components) const {
    std::bitset<kComponentTypeCount> seen;
    for (const AnyComponent& component : components) {
        const std::string_view name = componentName(component.index());
        if (seen.test(component.index())) return std::format("{} given twice", name);
        seen.set(component.index());
        if (const std::string error = check(owner, id, component); !error.empty()) return std::format("{}: {}", name, error);
        if (belongsToContents(component.index()) && std::any_of(components.begin(), components.end(), [](const AnyComponent& c) { return std::holds_alternative<GroupRef>(c); }))
            return std::format("{}: {}", name, kInContents);
    }
    return {};
}

std::string World::check(Uuid owner, const EntityRecord& entity) const {
    if (entity.id.isNull() || entity.id == owner) return "the id is not possible";
    if (std::string error = checkAll(owner, entity.id, entity.components); !error.empty()) return error;
    const auto has = [&]<class T>(std::type_identity<T>) {
        return std::any_of(entity.components.begin(), entity.components.end(), [](const AnyComponent& c) { return std::holds_alternative<T>(c); });
    };
    if (!has(std::type_identity<Name>{})) return "a Name is required";
    if (has(std::type_identity<ActiveCamera>{}) && holderOf<ActiveCamera>(registry_) != entt::null) return "another entity is the active camera";
    return {};
}

ApplyResult World::applyOne(const CreateEntity& c) {
    GroupDefinition* group = c.owner.isNull() ? nullptr : editableGroup(c.owner);
    if (!c.owner.isNull() && !group) return fail("CreateEntity: the group definition does not exist");
    const bool isUsed = group ? findById(group->children, c.id) != group->children.end() : find(c.id) != entt::null;
    if (isUsed) return fail("CreateEntity: the id is already in use");
    EntityRecord record{c.id, c.components};
    if (const std::string error = check(c.owner, record); !error.empty()) return fail("CreateEntity: " + error);

    if (group) {
        sortComponents(record.components);
        const std::size_t index = std::min<std::size_t>(c.index, group->children.size());
        group->children.insert(group->children.begin() + std::ptrdiff_t(index), std::move(record));
        changed(*group);
    } else {
        const Entity entity = registry_.create();
        registry_.emplace<PersistentId>(entity, c.id);
        for (const AnyComponent& component : c.components) emplace(registry_, entity, component);
        order_.insert(order_.begin() + std::ptrdiff_t(std::min<std::size_t>(c.index, order_.size())), c.id);
        structure_ = ++revision_;
    }
    return done(DestroyEntity{c.id, c.owner});
}

ApplyResult World::applyOne(const DestroyEntity& c) {
    if (!c.owner.isNull()) {
        GroupDefinition* group = editableGroup(c.owner);
        if (!group) return fail("DestroyEntity: the group definition does not exist");
        const auto record = findById(group->children, c.id);
        if (record == group->children.end()) return fail("DestroyEntity: the entity does not exist");
        CreateEntity inverse{c.id, std::move(record->components), c.owner, uint32_t(record - group->children.begin())};
        group->children.erase(record);
        changed(*group);
        return done(std::move(inverse));
    }
    if (c.id == kLooseVoxels) return fail("the loose voxels are always there");
    const Entity entity = findInScene(c.id);
    if (entity == entt::null) return fail("DestroyEntity: the entity does not exist");
    const auto place = std::find(order_.begin(), order_.end(), c.id);
    CreateEntity inverse{c.id, snapshot(registry_, entity), {}, uint32_t(place - order_.begin())};
    order_.erase(place);
    registry_.destroy(entity);
    structure_ = ++revision_;
    events_.enqueue(EntityDestroyed{c.id});
    return done(std::move(inverse));
}

ApplyResult World::applyOne(const MoveEntity& c) {
    const auto move = [&](auto& list, auto from) {
        const auto old = uint32_t(from - list.begin());
        auto item = std::move(*from);
        list.erase(from);
        list.insert(list.begin() + std::ptrdiff_t(std::min<std::size_t>(c.index, list.size())), std::move(item));
        return done(MoveEntity{c.id, old, c.owner});
    };
    if (c.owner.isNull()) {
        const auto place = std::find(order_.begin(), order_.end(), c.id);
        if (place == order_.end()) return fail("MoveEntity: the entity does not exist");
        structure_ = ++revision_;
        return move(order_, place);
    }
    GroupDefinition* group = editableGroup(c.owner);
    if (!group) return fail("MoveEntity: the group definition does not exist");
    const auto record = findById(group->children, c.id);
    if (record == group->children.end()) return fail("MoveEntity: the entity does not exist");
    changed(*group);
    return move(group->children, record);
}

ApplyResult World::applyOne(const SetComponent& c) {
    const auto refuse = [&](std::string_view error) { return fail(std::format("SetComponent: {}: {}", componentName(c.value.index()), error)); };
    if (!c.owner.isNull()) {
        std::vector<AnyComponent>* components = componentsIn(c.owner, c.id);
        if (!components) return refuse("the entity does not exist");
        std::vector<AnyComponent> next = *components;
        replaceIn(next, c.value);
        if (const std::string error = checkAll(c.owner, c.id, next); !error.empty()) return refuse(error);
        Command inverse = RemoveComponent{c.id, c.value.index(), c.owner};
        for (const AnyComponent& old : *components)
            if (old.index() == c.value.index()) inverse = SetComponent{c.id, old, c.owner};
        *components = std::move(next);
        changed(*editableGroup(c.owner));
        return done(std::move(inverse));
    }
    const Entity entity = findInScene(c.id);
    if (entity == entt::null) return refuse("the entity does not exist");
    if (const std::string error = check({}, c.id, c.value); !error.empty()) return refuse(error);
    if (!isPlayCopy_) {
        const bool isGroup = registry_.all_of<GroupRef>(entity);
        if (isGroup && belongsToContents(c.value.index())) return refuse(kInContents);
        if (!isGroup && std::holds_alternative<GroupRef>(c.value))
            for (std::size_t type = 0; type < kComponentTypeCount; ++type)
                if (belongsToContents(type) && hasComponent(registry_, entity, type)) return refuse("this entry cannot become a group");
    }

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
    if (std::holds_alternative<GroupRef>(c.value)) structure_ = ++revision_;
    if (previous) return done(SetComponent{c.id, std::move(*previous)});
    return done(RemoveComponent{c.id, c.value.index()});
}

ApplyResult World::applyOne(const RemoveComponent& c) {
    if (c.type >= kComponentTypeCount) return fail("RemoveComponent: unknown component type");
    if (c.type == componentIndex<Name>()) return fail("RemoveComponent: every entity has a Name");
    if (!c.owner.isNull()) {
        std::vector<AnyComponent>* components = componentsIn(c.owner, c.id);
        if (!components) return fail("RemoveComponent: the entity does not exist");
        const auto old = std::find_if(components->begin(), components->end(), [&](const AnyComponent& a) { return a.index() == c.type; });
        if (old == components->end()) return fail(std::format("RemoveComponent: the entity has no {}", componentName(c.type)));
        SetComponent inverse{c.id, std::move(*old), c.owner};
        components->erase(old);
        changed(*editableGroup(c.owner));
        return done(std::move(inverse));
    }
    const Entity entity = findInScene(c.id);
    if (entity == entt::null) return fail("RemoveComponent: the entity does not exist");
    std::optional<AnyComponent> previous = getComponent(registry_, entity, c.type);
    if (!previous) return fail(std::format("RemoveComponent: the entity has no {}", componentName(c.type)));
    if (belongsToContents(c.type) && registry_.all_of<ContentsOf>(entity)) return fail(std::format("RemoveComponent: {}", kInContents));

    std::visit([&]<class T>(const T&) { registry_.remove<T>(entity); }, *previous);
    if (std::holds_alternative<GroupRef>(*previous)) structure_ = ++revision_;
    return done(SetComponent{c.id, std::move(*previous)});
}

// ---- voxels -------------------------------------------------------------------------------------

std::string World::checkMaterials(const Chunk& chunk) const {
    std::string error;
    MaterialNumber last = kAir;
    forEachStretch(chunk, [&](uint32_t, uint32_t, MaterialNumber number) {
        if (number == kAir || number == last || !error.empty()) return;
        last = number;
        if (materialId(number).isNull()) error = std::format("there is no material number {}", number);
    });
    return error;
}

ApplyResult World::applyOne(const EditVolume& c) {
    VoxelVolume* volume = editableVolume(c.volume);
    if (!volume) return fail("EditVolume: the group definition does not exist");
    std::vector<Chunk> decoded; // everything is checked before anything changes
    decoded.reserve(c.chunks.size());
    for (std::size_t i = 0; i < c.chunks.size(); ++i) {
        const ChunkChange& change = c.chunks[i];
        if (!isInReach(firstCell(change.coord))) return fail("there is no room for voxels that far away");
        if (i > 0 && !(c.chunks[i - 1].coord < change.coord)) return fail("EditVolume: the chunks are not in order");
        std::optional<Chunk> chunk = change.contents ? decodeChunk(*change.contents) : Chunk{};
        if (!chunk) return fail("EditVolume: damaged voxels");
        if (const std::string error = checkMaterials(*chunk); !error.empty()) return fail("EditVolume: " + error);
        decoded.push_back(std::move(*chunk));
    }
    EditVolume inverse{c.volume, {}};
    inverse.chunks.reserve(c.chunks.size());
    for (std::size_t i = 0; i < decoded.size(); ++i) {
        const ChunkCoord coord = c.chunks[i].coord;
        const auto old = volume->chunks.find(coord);
        inverse.chunks.push_back({coord, old == volume->chunks.end() ? nullptr : encodeChunk(*old->second)});
        if (old != volume->chunks.end() && !old->second->cells.empty()) --mixedChunks_;
        if (!decoded[i].cells.empty()) ++mixedChunks_;
        vx::setChunk(*volume, coord, std::move(decoded[i]));
    }
    volume->revision = ++revision_;
    return done(std::move(inverse));
}

std::vector<ChunkCoord> World::takeDirtyChunks(Uuid owner) {
    VoxelVolume* volume = editableVolume(owner);
    return volume ? std::exchange(volume->dirtyChunks, {}) : std::vector<ChunkCoord>{};
}

// ---- groups -------------------------------------------------------------------------------------

ApplyResult World::applyOne(const CreateDefinition& c) {
    if (c.id.isNull()) return fail("CreateDefinition: the id is null");
    if (assets_.groups.find(c.id).isValid()) return fail("CreateDefinition: the id is already in use");
    GroupDefinition group;
    if (c.voxels) {
        std::string error;
        std::optional<VoxelVolume> decoded = decodeVolume(*c.voxels, error);
        if (!decoded) return fail("CreateDefinition: " + error);
        group.voxels = std::move(*decoded);
        for (const auto& [number, cells] : group.voxels.usage)
            if (materialId(number).isNull()) return fail(std::format("CreateDefinition: there is no material number {}", number));
    }
    group.children = c.children;
    for (std::size_t i = 0; i < group.children.size(); ++i) {
        EntityRecord& child = group.children[i];
        if (const std::string error = check(c.id, child); !error.empty()) return fail("CreateDefinition: " + error);
        for (std::size_t other = 0; other < i; ++other)
            if (group.children[other].id == child.id) return fail("CreateDefinition: an entity is given twice");
        sortComponents(child.components);
    }
    if (const std::string error = checkAll(c.id, c.id, c.components); !error.empty()) return fail("CreateDefinition: " + error);
    group.components = c.components;
    sortComponents(group.components);
    group.savedAsBlueprint = c.savedAsBlueprint;
    group.imageOffset = c.imageOffset;
    group.voxels.identity = newIdentity();
    group.voxels.revision = ++revision_;
    mixedChunks_ += countMixed(group.voxels);
    changed(group);
    assets_.groups.create(std::move(group), {.id = c.id, .name = c.name, .missing = !c.voxels});
    return done(DestroyDefinition{c.id});
}

ApplyResult World::applyOne(const DestroyDefinition& c) {
    const AssetHandle<GroupDefinition> handle = assets_.groups.find(c.id);
    const AssetInfo* info = assets_.groups.info(handle);
    if (!info) return fail("DestroyDefinition: the group definition does not exist");
    bool isUsed = false;
    for (const auto [entity, ref] : registry_.view<const GroupRef>(entt::exclude<Derived>).each()) isUsed |= ref.definition == c.id;
    assets_.groups.forEach([&](AssetHandle<GroupDefinition>, const AssetInfo&, const GroupDefinition& group) {
        for (const EntityRecord& child : group.children)
            if (const GroupRef* ref = componentOf<GroupRef>(child)) isUsed |= ref->definition == c.id;
    });
    if (isUsed) return fail("DestroyDefinition: groups still use it");
    GroupDefinition& group = *assets_.groups.get(handle);
    CreateDefinition inverse{c.id, info->name, info->missing ? nullptr : encodeVolume(group.voxels), std::move(group.children), group.savedAsBlueprint,
                             std::move(group.components), group.imageOffset};
    mixedChunks_ -= countMixed(group.voxels);
    assets_.groups.destroy(handle);
    structure_ = ++revision_;
    return done(std::move(inverse));
}

ApplyResult World::applyOne(const SaveBlueprint& c) {
    GroupDefinition* group = assets_.groups.get(assets_.groups.find(c.id));
    if (!group) return fail("SaveBlueprint: the group definition does not exist");
    return done(SaveBlueprint{c.id, std::exchange(group->savedAsBlueprint, c.saved)});
}

// ---- materials and project ----------------------------------------------------------------------

std::string World::checkMaterial(const MaterialAsset& value) const {
    FieldValidator fields;
    MaterialAsset copy = value;
    visit(copy, fields);
    if (fields.error.empty()) {
        for (std::size_t kind = 0; kind < kImageKinds; ++kind)
            for (const Uuid id : imagesOf(value, ImageKind(kind)))
                if (!id.isNull() && !assets_.images.find(id).isValid()) return "one of its images does not exist";
    }
    return fields.error;
}

MaterialNumber World::materialNumber(Uuid id) const {
    const AssetInfo* info = assets_.materials.info(assets_.materials.find(id));
    return info ? MaterialNumber(info->number) : kDefaultNumber;
}

Uuid World::materialNamed(std::string_view name) const {
    const AssetInfo* found = nullptr; // the one with the lowest number
    assets_.materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo& info, const MaterialAsset&) {
        if (info.name == name && (!found || info.number < found->number)) found = &info;
    });
    return found ? found->id : Uuid{};
}

Uuid World::materialId(MaterialNumber number) const {
    return number < materialIds_.size() ? materialIds_[number] : Uuid{};
}

const MaterialAsset* World::material(MaterialNumber number) const {
    return assets_.materials.get(materialId(number));
}

MaterialNumber World::nextMaterialNumber(uint32_t from) const {
    while (from < numbersUsed_.size() && numbersUsed_[from]) ++from;
    return from > 0xFFFF ? kAir : static_cast<MaterialNumber>(from);
}

ApplyResult World::applyOne(const CreateMaterial& c) {
    if (c.id.isNull()) return fail("CreateMaterial: the id is null");
    if (assets_.materials.find(c.id).isValid()) return fail("CreateMaterial: the id is already in use");
    if (c.number == kAir) return fail("CreateMaterial: it has no number");
    if (!materialId(c.number).isNull()) return fail(std::format("CreateMaterial: number {} is already in use", c.number));
    if (assets_.materials.count() >= kMaxMaterials) return fail(std::format("a project can have at most {} materials", kMaxMaterials));
    if (const std::string error = checkMaterial(c.value); !error.empty()) return fail("CreateMaterial: " + error);
    if (materialIds_.size() <= c.number) {
        materialIds_.resize(std::size_t(c.number) + 1);
        numbersUsed_.resize(std::size_t(c.number) + 1);
    }
    materialIds_[c.number] = c.id;
    numbersUsed_[c.number] = true;
    materialsRevision_ = ++revision_;
    assets_.materials.create(c.value, {.id = c.id, .name = c.name, .number = c.number});
    return done(DestroyMaterial{c.id});
}

ApplyResult World::applyOne(const DestroyMaterial& c) {
    const AssetHandle<MaterialAsset> handle = assets_.materials.find(c.id);
    const AssetInfo* info = assets_.materials.info(handle);
    if (!info) return fail("DestroyMaterial: the material does not exist");
    if (c.id == kDefaultMaterial) return fail("DestroyMaterial: the Default material is always needed");
    bool isUsed = loose_.usage.contains(info->number);
    assets_.groups.forEach([&](AssetHandle<GroupDefinition>, const AssetInfo&, const GroupDefinition& group) { isUsed |= group.voxels.usage.contains(info->number); });
    if (isUsed) return fail("DestroyMaterial: voxels still have the material");
    CreateMaterial inverse{c.id, info->name, info->number, *assets_.materials.get(handle)};
    materialIds_[info->number] = {}; // the number stays used: undo may bring back voxels that have it
    assets_.materials.destroy(handle);
    materialsRevision_ = ++revision_;
    return done(std::move(inverse));
}

ApplyResult World::applyOne(const SetMaterial& c) {
    MaterialAsset* material = assets_.materials.get(assets_.materials.find(c.id));
    if (!material) return fail("SetMaterial: the material does not exist");
    if (const std::string error = checkMaterial(c.value); !error.empty()) return fail("SetMaterial: " + error);
    materialsRevision_ = ++revision_;
    return done(SetMaterial{c.id, std::exchange(*material, c.value)});
}

ApplyResult World::applyOne(const CreateImage& c) {
    if (c.id.isNull()) return fail("CreateImage: the id is null");
    if (assets_.images.find(c.id).isValid()) return fail("CreateImage: the id is already in use");
    if (assets_.images.count() >= kMaxImages) return fail(std::format("a project can have at most {} different images", kMaxImages));
    if (c.image.file && (c.image.size.x == 0 || c.image.size.y == 0 || c.image.size.x > kMaxImageSize || c.image.size.y > kMaxImageSize))
        return fail(std::format("an image can have at most {0} x {0} pixels, not {1} x {2}", kMaxImageSize, c.image.size.x, c.image.size.y));
    materialsRevision_ = ++revision_;
    assets_.images.create(c.image, {.id = c.id, .name = c.name, .missing = !c.image.file});
    return done(DestroyImage{c.id});
}

ApplyResult World::applyOne(const DestroyImage& c) {
    const AssetHandle<ImageAsset> handle = assets_.images.find(c.id);
    const AssetInfo* info = assets_.images.info(handle);
    if (!info) return fail("DestroyImage: the image does not exist");
    if (isImageUsed(*this, c.id)) return fail("DestroyImage: a material or the sky still has the image");
    CreateImage inverse{c.id, info->name, *assets_.images.get(handle)};
    assets_.images.destroy(handle);
    materialsRevision_ = ++revision_;
    return done(std::move(inverse));
}

ApplyResult World::applyOne(const RenameAsset& c) {
    AssetInfo* info = assets_.groups.info(assets_.groups.find(c.id));
    if (!info) info = assets_.materials.info(assets_.materials.find(c.id));
    if (!info) info = assets_.scripts.info(assets_.scripts.find(c.id));
    if (!info) return fail("RenameAsset: the asset does not exist");
    if (c.name.empty()) return fail("RenameAsset: a name is required");
    return done(RenameAsset{c.id, std::exchange(info->name, c.name)});
}

ApplyResult World::applyOne(const SetVoxelSize& c) {
    if (!std::isfinite(c.metres) || c.metres <= 0.0f) return fail("SetVoxelSize: must be greater than zero");
    return done(SetVoxelSize{std::exchange(voxelSize_, c.metres)});
}

ApplyResult World::applyOne(const SetGravity& c) {
    if (!(c.value >= 0.0f && c.value <= 1000.0f)) return fail("SetGravity: must be between 0 and 1000");
    return done(SetGravity{std::exchange(gravity_, c.value)});
}

ApplyResult World::applyOne(const SetInputMap& c) {
    if (const std::string error = checkInput(c.value); !error.empty()) return fail(std::format("SetInputMap: {}", error));
    return done(SetInputMap{std::exchange(input_, c.value)});
}

ApplyResult World::applyOne(const CreateScript& c) {
    if (c.id.isNull() || c.path.empty()) return fail("CreateScript: an id and a path are required");
    if (assets_.scripts.find(c.id).isValid()) return fail("CreateScript: the id is already in use");
    assets_.scripts.create({}, {.id = c.id, .name = c.path});
    return done(DestroyScript{c.id});
}

ApplyResult World::applyOne(const DestroyScript& c) {
    const AssetInfo* info = assets_.scripts.info(c.id);
    if (!info) return fail("DestroyScript: the script does not exist");
    if (isScriptUsed(*this, c.id)) return fail("DestroyScript: objects still have it");
    CreateScript inverse{c.id, info->name};
    assets_.scripts.destroy(assets_.scripts.find(c.id));
    return done(std::move(inverse));
}

// ---- play mode ----------------------------------------------------------------------------------

std::unique_ptr<World> World::playCopy() const {
    assert(tree_.structure == structure_ && "call updateDerived() first");
    auto copy = std::make_unique<World>();
    copy->isPlayCopy_ = true;
    copy->voxelSize_ = voxelSize_;
    copy->gravity_ = gravity_;
    copy->input_ = input_;
    copy->revision_ = revision_; // numbers from here on are new to everyone who saw the original
    const auto share = [&](const VoxelVolume& volume) {
        VoxelVolume shared = volume;
        shared.dirtyChunks.clear();
        shared.identity = newIdentity();
        return shared;
    };
    copy->loose_ = share(loose_);
    copy->mixedChunks_ = mixedChunks_;

    copy->assets_.materials.destroy(copy->assets_.materials.find(kDefaultMaterial));
    assets_.materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo& info, const MaterialAsset& m) { copy->assets_.materials.create(m, info); });
    assets_.images.forEach([&](AssetHandle<ImageAsset>, const AssetInfo& info, const ImageAsset& image) { copy->assets_.images.create(image, info); });
    copy->materialIds_ = materialIds_;
    copy->numbersUsed_ = numbersUsed_;
    assets_.scripts.forEach([&](AssetHandle<ScriptFile>, const AssetInfo& info, const ScriptFile& s) { copy->assets_.scripts.create(s, info); });
    assets_.groups.forEach([&](AssetHandle<GroupDefinition>, const AssetInfo& info, const GroupDefinition& group) {
        copy->assets_.groups.create({share(group.voxels), group.children, group.components, group.savedAsBlueprint, group.structure, group.imageOffset}, info);
    });

    const auto takeOver = [&](Entity from, Entity to) {
        forEachComponentType([&]<class T>(std::type_identity<T>) {
            if (!registry_.all_of<T>(from)) return;
            if constexpr (std::is_empty_v<T>) copy->registry_.emplace_or_replace<T>(to);
            else copy->registry_.emplace_or_replace<T>(to, registry_.get<T>(from));
        });
        if (Transform* pose = copy->registry_.try_get<Transform>(to); pose && registry_.all_of<GroupRef>(from))
            *pose = {glm::round(pose->position), {1.0f, 0.0f, 0.0f, 0.0f}}; // what the editor shows
    };
    takeOver(find(kLooseVoxels), copy->find(kLooseVoxels));
    copy->tree_ = tree_;
    for (std::size_t i = 0; i < tree_.nodes.size(); ++i) {
        const Entity from = tree_.nodes[i].entity, to = copy->registry_.create();
        copy->registry_.emplace<PersistentId>(to, idOf(registry_, from));
        takeOver(from, to);
        copy->registry_.emplace<TreeNode>(to, uint32_t(i));
        copy->tree_.nodes[i].entity = to;
    }
    copy->order_ = order_;
    copy->materialsRevision_ = copy->structure_ = copy->tree_.structure = ++copy->revision_;
    return copy;
}

Uuid World::ownDefinition(Entity entity) {
    GroupRef& ref = registry_.get<GroupRef>(entity);
    if (ownDefinitions_.contains(ref.definition)) return ref.definition;
    const AssetHandle<GroupDefinition> handle = assets_.groups.find(ref.definition);
    const GroupDefinition* shared = assets_.groups.get(handle);
    if (!shared || assets_.groups.info(handle)->missing) return {};
    GroupDefinition own = *shared;
    own.voxels.identity = newIdentity();
    own.voxels.dirtyChunks.clear();
    const Uuid id = combine(idOf(registry_, entity), ref.definition);
    mixedChunks_ += countMixed(own.voxels);
    assets_.groups.create(std::move(own), {.id = id, .name = assets_.groups.info(handle)->name});
    ownDefinitions_.insert(id);
    ref.definition = id;
    return id;
}

void World::destroyInPlay(Entity entity) {
    if (const GroupRef* ref = registry_.try_get<GroupRef>(entity); ref && ownDefinitions_.erase(ref->definition) > 0) {
        const AssetHandle<GroupDefinition> own = assets_.groups.find(ref->definition);
        mixedChunks_ -= countMixed(assets_.groups.get(own)->voxels);
        assets_.groups.destroy(own);
    }
    registry_.destroy(entity);
}

void World::setChunk(Uuid owner, ChunkCoord coord, Chunk chunk) {
    VoxelVolume& volume = *editableVolume(owner);
    if (const Chunk* old = chunkAt(volume, coord); old && !old->cells.empty()) --mixedChunks_;
    if (!chunk.cells.empty()) ++mixedChunks_;
    vx::setChunk(volume, coord, std::move(chunk));
    volume.revision = ++revision_;
}

// ---- read helpers -------------------------------------------------------------------------------

EntityKey keyOf(const entt::registry& registry, Entity entity) {
    if (const Derived* derived = registry.try_get<Derived>(entity)) return {derived->definition, derived->record};
    return {{}, idOf(registry, entity)};
}

EntityKey keyOf(const World& world, Entity entity, std::size_t componentType) {
    const GroupRef* ref = world.registry().try_get<GroupRef>(entity);
    if (ref && !world.isPlayCopy() && belongsToContents(componentType)) return {ref->definition, ref->definition};
    return keyOf(world.registry(), entity);
}

bool isImageUsed(const World& world, Uuid image) {
    bool isUsed = false;
    world.assets().materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo&, const MaterialAsset& material) {
        isUsed |= usesImage(material, image);
    });
    for (const auto [entity, environment] : world.registry().view<const Environment>().each()) isUsed |= environment.skyImage == image;
    return isUsed;
}

bool isScriptUsed(const World& world, Uuid script) {
    const auto isIn = [&](const Scripts* scripts) {
        return scripts && std::any_of(scripts->list.begin(), scripts->list.end(), [&](const ScriptUse& use) { return use.script == script; });
    };
    // What groups have from their contents, and what is inside of them, is only brought up to date later: the
    // definitions say what they have now.
    for (const auto [entity, scripts] : world.registry().view<const Scripts>(entt::exclude<Derived, ContentsOf>).each())
        if (isIn(&scripts)) return true;
    bool isUsed = false;
    world.assets().groups.forEach([&](AssetHandle<GroupDefinition>, const AssetInfo&, const GroupDefinition& group) {
        for (const EntityRecord& child : group.children) isUsed |= isIn(componentOf<Scripts>(child));
        isUsed |= isIn(componentOf<Scripts>(group.components));
    });
    return isUsed;
}

std::vector<EntityRecord> recordsOf(const World& world, Uuid owner) {
    if (!owner.isNull()) {
        const GroupDefinition* group = world.assets().groups.get(owner);
        return group ? group->children : std::vector<EntityRecord>{};
    }
    std::vector<EntityRecord> records;
    for (const Uuid id : world.sceneEntities()) records.push_back({id, snapshot(world.registry(), world.find(id))});
    return records;
}

const EntityRecord* findRecord(const GroupDefinition& group, Uuid id) {
    const auto record = findById(group.children, id);
    return record == group.children.end() ? nullptr : &*record;
}

namespace {
// f(id, definition) for every group directly in the scene (null) or in a definition.
template <class F> void forEachGroupIn(const World& world, Uuid owner, F&& f) {
    if (owner.isNull()) {
        for (const Uuid id : world.sceneEntities())
            if (const GroupRef* ref = world.registry().try_get<GroupRef>(world.find(id))) f(id, ref->definition);
    } else if (const GroupDefinition* group = world.assets().groups.get(owner)) {
        for (const EntityRecord& child : group->children)
            if (const GroupRef* ref = componentOf<GroupRef>(child)) f(child.id, ref->definition);
    }
}
} // namespace

std::vector<Uuid> definitionsInUse(const World& world) {
    std::set<Uuid> found;
    std::vector<Uuid> waiting;
    const auto add = [&](Uuid, Uuid definition) {
        if (found.insert(definition).second) waiting.push_back(definition);
    };
    forEachGroupIn(world, {}, add);
    world.assets().groups.forEach([&](AssetHandle<GroupDefinition>, const AssetInfo& info, const GroupDefinition& group) {
        if (group.savedAsBlueprint) add({}, info.id);
    });
    while (!waiting.empty()) {
        const Uuid next = waiting.back();
        waiting.pop_back();
        forEachGroupIn(world, next, add);
    }
    return {found.begin(), found.end()};
}

std::vector<EntityKey> groupsUsing(const World& world, Uuid definition) {
    std::vector<EntityKey> users;
    std::vector<Uuid> owners = definitionsInUse(world);
    owners.insert(owners.begin(), Uuid{});
    for (const Uuid owner : owners)
        forEachGroupIn(world, owner, [&](Uuid id, Uuid used) {
            if (used == definition) users.push_back({owner, id});
        });
    return users;
}

std::unordered_map<Uuid, std::vector<EntityKey>> usersOfGroups(const World& world) {
    std::unordered_map<Uuid, std::vector<EntityKey>> users;
    std::vector<Uuid> owners = definitionsInUse(world);
    owners.insert(owners.begin(), Uuid{});
    for (const Uuid owner : owners) forEachGroupIn(world, owner, [&](Uuid id, Uuid used) { users[used].push_back({owner, id}); });
    return users;
}

bool containsDefinition(const World& world, Uuid definition, Uuid other) {
    std::set<Uuid> seen{definition};
    std::vector<Uuid> waiting{definition};
    while (!waiting.empty()) {
        const Uuid next = waiting.back();
        waiting.pop_back();
        if (next == other) return true;
        forEachGroupIn(world, next, [&](Uuid, Uuid inner) {
            if (seen.insert(inner).second) waiting.push_back(inner);
        });
    }
    return false;
}

EditVolume voxelEdit(const World& world, Uuid owner, std::span<const VoxelRun> runs) {
    VolumeDraft draft(world.volume(owner));
    for (const VoxelRun& run : runs) draft.set(run);
    return {owner, draft.changes()};
}

uint64_t voxelsWith(const World& world, MaterialNumber material) {
    uint64_t count = 0;
    const auto add = [&](const VoxelVolume* volume) {
        if (!volume) return;
        const auto used = volume->usage.find(material);
        if (used != volume->usage.end()) count += used->second;
    };
    add(&world.looseVoxels());
    for (const Uuid id : definitionsInUse(world)) add(world.volume(id));
    return count;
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
    const bool isGroup = registry.all_of<ContentsOf>(entity);
    for (std::size_t type = 0; type < kComponentTypeCount; ++type) {
        if (isGroup && belongsToContents(type)) continue;
        if (auto component = getComponent(registry, entity, type)) components.push_back(std::move(*component));
    }
    return components;
}

} // namespace vx
