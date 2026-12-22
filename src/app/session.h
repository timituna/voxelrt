// Everything that belongs to the open project (design v2 8.1). Opening builds a complete new Session, so a
// failed attempt never damages what was open.
#pragma once

#include "app/options.h"
#include "core/undo.h"
#include "core/world.h"
#include "io/project_file.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace vx::app {

class Session {
public:
    // These throw std::runtime_error with a message for the user.
    static std::unique_ptr<Session> builtIn(SceneKind kind);                    // cannot be saved
    static std::unique_ptr<Session> create(const std::filesystem::path& location, const std::string& name, float voxelSize,
                                           io::Storage& storage);               // location/name must be new or empty
    static std::unique_ptr<Session> open(const std::filesystem::path& folder);

    World& world() { return *project_.world; }
    UndoStack& history() { return history_; }
    const std::string& name() const { return project_.name; }
    const std::filesystem::path& folder() const { return folder_; } // empty: built-in
    const std::vector<std::string>& warnings() const { return project_.warnings; }

    bool hasUnsavedChanges() const { return !folder_.empty() && history_.hasUnsavedChanges(); }
    void save(io::Storage& storage); // throws std::runtime_error; the previous save is then still there

private:
    Session() = default;

    io::LoadedProject project_;
    std::filesystem::path folder_;
    UndoStack history_;
};

// Storage that also waits until the data has reached the disk, so that a power cut cannot undo a save.
class DiskStorage : public io::Storage {
public:
    void write(const std::filesystem::path& file, std::span<const std::byte> bytes) override;
    void rename(const std::filesystem::path& from, const std::filesystem::path& to) override;
};

} // namespace vx::app
