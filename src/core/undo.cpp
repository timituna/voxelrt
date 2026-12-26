#include "core/undo.h"

#include "core/log.h"
#include "core/systems.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <optional>
#include <tuple>
#include <utility>

namespace vx {
namespace {

std::size_t bytesOf(const std::vector<AnyComponent>& components) {
    std::size_t size = components.size() * sizeof(AnyComponent);
    for (const AnyComponent& component : components) {
        if (const Name* name = std::get_if<Name>(&component)) size += name->value.size();
        if (const Scripts* scripts = std::get_if<Scripts>(&component))
            for (const ScriptUse& use : scripts->list) size += sizeof(use) + use.properties.size() * sizeof(ScriptProperty);
    }
    return size;
}
struct ExtraBytes { // beyond sizeof(Command)
    std::size_t operator()(const CreateEntity& c) const { return bytesOf(c.components); }
    std::size_t operator()(const EditVolume& c) const {
        std::size_t size = c.chunks.capacity() * sizeof(ChunkChange);
        for (const ChunkChange& change : c.chunks)
            if (change.contents) size += sizeof(*change.contents) + 16 + change.contents->capacity(); // 16: shared_ptr's own
        return size;
    }
    std::size_t operator()(const CreateDefinition& c) const {
        std::size_t size = c.name.size() + (c.voxels ? c.voxels->size() : 0);
        for (const EntityRecord& child : c.children) size += sizeof(child) + bytesOf(child.components);
        return size + bytesOf(c.components);
    }
    std::size_t operator()(const CreateMaterial& c) const { return c.name.size(); }
    std::size_t operator()(const CreateImage& c) const { return c.name.size() + (c.image.file ? c.image.file->size() : 0); }
    std::size_t operator()(const RenameAsset& c) const { return c.name.size(); }
    std::size_t operator()(const SetInputMap& c) const { return c.value.size() * (sizeof(InputAction) + kMaxKeys); }
    std::size_t operator()(const auto&) const { return 0; }
};
std::size_t bytesOf(const Command& command) {
    return sizeof(Command) + std::visit(ExtraBytes{}, command);
}

// Commands that only overwrite one value and are valid whatever the others did: within one step, only the
// first old value of each matters.
using ValueKey = std::tuple<int, Uuid, Uuid, std::size_t>;
std::optional<ValueKey> valueKey(const Command& command) {
    if (const auto* c = std::get_if<SetComponent>(&command)) {
        // These depend on others: there is one active camera, and no group may contain itself.
        if (std::holds_alternative<ActiveCamera>(c->value) || std::holds_alternative<GroupRef>(c->value)) return std::nullopt;
        return ValueKey{0, c->owner, c->id, c->value.index()};
    }
    if (const auto* c = std::get_if<SetMaterial>(&command)) return ValueKey{1, {}, c->id, 0};
    if (const auto* c = std::get_if<RenameAsset>(&command)) return ValueKey{2, {}, c->id, 0};
    if (std::holds_alternative<SetVoxelSize>(command)) return ValueKey{3, {}, {}, 0};
    if (std::holds_alternative<SetGravity>(command)) return ValueKey{5, {}, {}, 0};
    if (std::holds_alternative<SetInputMap>(command)) return ValueKey{6, {}, {}, 0};
    if (const auto* c = std::get_if<EditVolume>(&command)) return ValueKey{4, {}, c->volume, 0};
    return std::nullopt;
}

// Adds the chunks that `first` does not have yet: what it has is older. Both are in order.
void addMissing(EditVolume& first, EditVolume&& second) {
    std::vector<ChunkChange> merged;
    merged.reserve(first.chunks.size() + second.chunks.size());
    auto a = first.chunks.begin();
    for (ChunkChange& change : second.chunks) {
        while (a != first.chunks.end() && a->coord < change.coord) merged.push_back(std::move(*a++));
        if (a == first.chunks.end() || a->coord != change.coord) merged.push_back(std::move(change));
    }
    merged.insert(merged.end(), std::make_move_iterator(a), std::make_move_iterator(first.chunks.end()));
    first.chunks = std::move(merged);
}

void addInverse(std::vector<Command>& inverses, Command inverse) {
    if (const auto key = valueKey(inverse)) {
        for (std::size_t i = inverses.size(); i-- > 0;) {
            const auto other = valueKey(inverses[i]);
            if (!other) break; // the order relative to other kinds of commands matters
            if (other != key) continue;
            if (auto* edit = std::get_if<EditVolume>(&inverses[i])) addMissing(*edit, std::move(std::get<EditVolume>(inverse)));
            return; // the older value is kept
        }
    }
    inverses.push_back(std::move(inverse));
}

// The definitions that lose a user, a blueprint or their outer group with the change that `inverse` takes back, and the
// images that lose a material or are not the sky any more.
void addReleased(const Command& inverse, std::vector<Uuid>& released, std::vector<Uuid>& images) {
    const auto addImages = [&](const MaterialAsset& material) {
        for (std::size_t kind = 0; kind < kImageKinds; ++kind)
            for (const Uuid id : imagesOf(material, ImageKind(kind)))
                if (!id.isNull()) images.push_back(id);
    };
    if (const auto* c = std::get_if<SetMaterial>(&inverse)) addImages(c->value);
    if (const auto* c = std::get_if<CreateMaterial>(&inverse)) addImages(c->value);
    if (const auto* c = std::get_if<DestroyImage>(&inverse)) images.push_back(c->id); // new, but maybe for nothing
    const auto add = [&](const AnyComponent& component) {
        if (const GroupRef* ref = std::get_if<GroupRef>(&component)) released.push_back(ref->definition);
        if (const Environment* environment = std::get_if<Environment>(&component); environment && !environment->skyImage.isNull()) images.push_back(environment->skyImage);
    };
    if (const auto* c = std::get_if<CreateEntity>(&inverse)) std::for_each(c->components.begin(), c->components.end(), add);
    if (const auto* c = std::get_if<SetComponent>(&inverse)) add(c->value);
    if (const auto* c = std::get_if<SaveBlueprint>(&inverse); c && c->saved) released.push_back(c->id);
    if (const auto* c = std::get_if<CreateDefinition>(&inverse))
        for (const EntityRecord& child : c->children) std::for_each(child.components.begin(), child.components.end(), add);
}

// What nothing uses any more moves from the World into the undo step: compressed there, counted by
// the memory limit, and gone with the step. Undoing the step brings it back first.
void removeUnused(World& world, std::vector<Command>& inverses) {
    std::vector<Uuid> released, images;
    for (const Command& inverse : inverses) addReleased(inverse, released, images);
    for (const Uuid id : images) // refused if it is gone already, or in use
        if (ApplyResult result = world.apply(DestroyImage{id}); result.ok) inverses.push_back(std::move(result.inverse));
    if (released.empty()) return;
    const std::vector<Uuid> used = definitionsInUse(world);
    while (!released.empty()) {
        const Uuid id = released.back();
        released.pop_back();
        if (std::binary_search(used.begin(), used.end(), id)) continue;
        ApplyResult result = world.apply(DestroyDefinition{id}); // refused if it is gone already, or while another unused one needs it
        if (!result.ok) continue;
        addReleased(result.inverse, released, images);
        inverses.push_back(std::move(result.inverse));
    }
}

} // namespace

std::string UndoStack::perform(World& world, const Edit& edit) {
    std::vector<Command> inverses;
    const auto rollBack = [&] {
        for (std::size_t i = inverses.size(); i-- > 0;) world.apply(inverses[i]);
        inverses.clear();
    };
    const std::size_t mixedBefore = world.mixedChunks();
    for (const Command& command : edit.commands) {
        ApplyResult result = world.apply(command);
        if (!result.ok) {
            rollBack();
            return result.error;
        }
        inverses.push_back(std::move(result.inverse));
    }
    // The first test is a quick one: it also counts groups that this edit leaves without a use.
    if (world.mixedChunks() > std::max(chunkLimit_, mixedBefore) && mixedChunksInUse(world) > chunkLimit_) {
        rollBack();
        return std::format("That needs more memory for voxels than there is on the graphics card ({} MiB).",
                           (chunkLimit_ * kChunkCells * sizeof(MaterialNumber)) >> 20);
    }
    if (inverses.empty() || !edit.undoable) return {};
    removeUnused(world, inverses);

    const bool continues = edit.gesture != 0 && position_ == steps_.size() && canUndo() && steps_.back().gesture == edit.gesture;
    while (steps_.size() > position_) { // a new edit ends what could be redone
        memoryUsed_ -= steps_.back().bytes;
        steps_.pop_back();
    }
    if (!continues) {
        steps_.push_back({.name = edit.name, .commands = {}, .gesture = edit.gesture, .before = current_});
        position_ = steps_.size();
    }
    Step& step = steps_.back();
    for (Command& inverse : inverses) addInverse(step.commands, std::move(inverse));
    step.after = current_ = ++lastState_;
    measure(step);
    dropOldest();
    return {};
}

void UndoStack::flip(World& world, Step& step) {
    std::vector<Command> inverses;
    inverses.reserve(step.commands.size());
    for (std::size_t i = step.commands.size(); i-- > 0;) {
        ApplyResult result = world.apply(step.commands[i]);
        if (result.ok) inverses.push_back(std::move(result.inverse));
        else log::error("undo history: {}", result.error); // a bug: an inverse is always valid
    }
    step.commands = std::move(inverses);
    step.gesture = 0; // nothing may be added to it any more
    measure(step);
}

void UndoStack::undo(World& world) {
    if (!canUndo()) return;
    Step& step = steps_[--position_];
    flip(world, step);
    current_ = step.before;
}

void UndoStack::redo(World& world) {
    if (!canRedo()) return;
    Step& step = steps_[position_++];
    flip(world, step);
    current_ = step.after;
}

void UndoStack::measure(Step& step) {
    memoryUsed_ -= step.bytes;
    step.bytes = sizeof(Step) + step.name.size();
    for (const Command& command : step.commands) step.bytes += bytesOf(command);
    memoryUsed_ += step.bytes;
}

void UndoStack::dropOldest() {
    while (memoryUsed_ > memoryLimit_ && position_ > 1) { // the newest step always stays
        memoryUsed_ -= steps_.front().bytes;
        steps_.pop_front();
        --position_;
    }
}

} // namespace vx
