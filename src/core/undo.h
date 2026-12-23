// The undo history (design v2 5.2). It performs edits, so that nothing can be done without being undoable. It also
// keeps the groups that were deleted: the World has only those that something uses.
#pragma once

#include "core/world.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace vx {

// What one user action does. A drag sends one Edit per frame with the same non-zero gesture; together
// they become one undo step.
struct Edit {
    std::string name; // for the menu: "Undo <name>"
    std::vector<Command> commands;
    uint64_t gesture = 0;
    bool undoable = true; // false only for moving the viewport camera
};

class UndoStack {
public:
    explicit UndoStack(std::size_t memoryLimit = std::size_t(512) << 20) : memoryLimit_(memoryLimit) {}

    // Edits that need more than this many chunks of voxels are refused (design v2.5 7.1); no limit by default.
    void setChunkLimit(std::size_t chunks) { chunkLimit_ = chunks; }

    // All commands or none. Returns the reason if one was rejected, otherwise an empty string.
    std::string perform(World& world, const Edit& edit);

    bool canUndo() const { return position_ > 0; }
    bool canRedo() const { return position_ < steps_.size(); }
    const std::string& undoName() const { return steps_[position_ - 1].name; }
    const std::string& redoName() const { return steps_[position_].name; }
    void undo(World& world);
    void redo(World& world);

    // Unsaved changes: the current state is not the one that was saved last.
    void markSaved() { saved_ = current_; }
    void markUnsaved() { saved_ = ~uint64_t{0}; } // e.g. after loading a recovery copy
    bool hasUnsavedChanges() const { return saved_ != current_; }
    uint64_t state() const { return current_; } // two equal numbers mean the same content

    std::size_t stepCount() const { return steps_.size(); }
    std::size_t memoryUsed() const { return memoryUsed_; }

private:
    struct Step {
        std::string name;
        std::vector<Command> commands; // applied last to first, they take the world to the other side
        uint64_t gesture = 0;
        uint64_t before = 0, after = 0; // states
        std::size_t bytes = 0;
    };
    void flip(World& world, Step& step);
    void measure(Step& step);
    void dropOldest();

    std::deque<Step> steps_; // [0, position_) can be undone, the rest redone
    std::size_t position_ = 0;
    uint64_t current_ = 0, saved_ = 0, lastState_ = 0; // every new state gets a number of its own
    std::size_t memoryLimit_, memoryUsed_ = 0;
    std::size_t chunkLimit_ = ~std::size_t{0};
};

} // namespace vx
