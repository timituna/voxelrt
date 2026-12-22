#include "core/undo.h"

#include "core/log.h"

#include <optional>
#include <tuple>
#include <utility>

namespace vx {
namespace {

struct ExtraBytes { // beyond sizeof(Command)
    std::size_t operator()(const CreateEntity& c) const {
        std::size_t size = c.components.size() * sizeof(AnyComponent);
        for (const AnyComponent& component : c.components)
            if (const Name* name = std::get_if<Name>(&component)) size += name->value.size();
        return size;
    }
    std::size_t operator()(const SetVoxels& c) const { return c.runs.capacity() * sizeof(VoxelRun); }
    std::size_t operator()(const ResizeModel& c) const { return c.restored.capacity() * sizeof(VoxelRun); }
    std::size_t operator()(const CreateModel& c) const { return c.name.size() + (c.model ? c.model->size() : 0); }
    std::size_t operator()(const CreateMaterial& c) const { return c.name.size(); }
    std::size_t operator()(const RenameAsset& c) const { return c.name.size(); }
    std::size_t operator()(const auto&) const { return 0; }
};
std::size_t bytesOf(const Command& command) {
    return sizeof(Command) + std::visit(ExtraBytes{}, command);
}

// Commands that only overwrite one value and are valid whatever the others did: within one step, only the
// first old value of each matters.
using ValueKey = std::tuple<int, Uuid, std::size_t>;
std::optional<ValueKey> valueKey(const Command& command) {
    if (const auto* c = std::get_if<SetComponent>(&command)) {
        // These depend on other entities: one active camera, no cycles among parents.
        if (std::holds_alternative<ActiveCamera>(c->value) || std::holds_alternative<Hierarchy>(c->value)) return std::nullopt;
        return ValueKey{0, c->id, c->value.index()};
    }
    if (const auto* c = std::get_if<SetMaterial>(&command)) return ValueKey{1, c->id, 0};
    if (const auto* c = std::get_if<RenameAsset>(&command)) return ValueKey{2, c->id, 0};
    if (std::holds_alternative<SetVoxelSize>(command)) return ValueKey{3, {}, 0};
    return std::nullopt;
}

void addInverse(std::vector<Command>& inverses, Command inverse) {
    if (const auto key = valueKey(inverse)) {
        for (std::size_t i = inverses.size(); i-- > 0;) {
            const auto other = valueKey(inverses[i]);
            if (!other) break; // the order relative to other kinds of commands matters
            if (other == key) return; // an older value is already kept
        }
    }
    inverses.push_back(std::move(inverse));
}

} // namespace

std::string UndoStack::perform(World& world, const Edit& edit) {
    std::vector<Command> inverses;
    for (const Command& command : edit.commands) {
        ApplyResult result = world.apply(command);
        if (result.ok) {
            inverses.push_back(std::move(result.inverse));
            continue;
        }
        for (std::size_t i = inverses.size(); i-- > 0;) world.apply(inverses[i]);
        return result.error;
    }
    if (inverses.empty() || !edit.undoable) return {};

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
