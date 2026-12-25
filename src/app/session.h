// Everything that belongs to the open project (design v2 8.1). Opening builds a complete new Session, so a
// failed attempt never damages what was open.
#pragma once

#include "app/options.h"
#include "core/undo.h"
#include "core/world.h"
#include "io/project_file.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vx::app {

class Session {
public:
    // These throw std::runtime_error with a message for the user.
    static std::unique_ptr<Session> builtIn(SceneKind kind);                    // cannot be saved
    static std::unique_ptr<Session> create(const std::filesystem::path& location, const std::string& name, float voxelSize,
                                           io::Storage& storage);               // location/name must be new or empty
    static std::unique_ptr<Session> open(const std::filesystem::path& folder, bool useRecovery = false);

    World& world() { return *project_.world; }
    UndoStack& history() { return history_; }
    const std::string& name() const { return project_.name; }
    const std::filesystem::path& folder() const { return folder_; } // empty: built-in
    const std::vector<std::string>& warnings() const { return project_.warnings; }
    int format() const { return project_.format; } // of the files that it was read from
    int scriptApi() const { return project_.scriptApi; } // for which its scripts were written

    bool hasUnsavedChanges() const { return !folder_.empty() && history_.hasUnsavedChanges(); }
    void save(io::Storage& storage); // throws std::runtime_error; the previous save is then still there

    // ---- autosave (design v2 8.5): a complete copy of the project in <folder>/.recovery -------------
    static constexpr std::chrono::minutes kAutosaveInterval{3};

    struct Recovery {
        std::filesystem::file_time_type savedAt, recoveredAt;
    };
    // The copy that a crash left behind, if it is newer than the last save.
    static std::optional<Recovery> newerRecovery(const std::filesystem::path& folder);

    // Writes the copy if there is something new in it and the last one is old enough. Returns whether it
    // did; throws std::runtime_error, and then tries again after the next interval. `unfinished`: what the user
    // is in the middle of doing; it is in the copy but not in the World.
    bool autosaveIfDue(std::chrono::steady_clock::time_point now, io::Storage& storage, const std::optional<Edit>& unfinished = {});
    void autosave(io::Storage& storage, const std::optional<Edit>& unfinished = {});
    void discardRecovery(); // when the project is left on purpose

private:
    Session() = default;

    io::LoadedProject project_;
    std::filesystem::path folder_;
    UndoStack history_;

    io::SavedFiles recovered_;                   // what the recovery copy contains
    std::optional<uint64_t> recoveredState_;     // of the history; empty = there is no copy of this session
    std::chrono::steady_clock::time_point lastAutosave_ = std::chrono::steady_clock::now();
};

// Storage that also waits until the data has reached the disk, so that a power cut cannot undo a save.
class DiskStorage : public io::Storage {
public:
    void write(const std::filesystem::path& file, std::span<const std::byte> bytes) override;
    void rename(const std::filesystem::path& from, const std::filesystem::path& to) override;
};

} // namespace vx::app
