#include "app/session.h"

#include "app/scenes.h"
#include "app/script_library.h"

#include <format>
#include <stdexcept>

#if defined(__unix__)
#include <fcntl.h>
#include <unistd.h>
#endif

namespace vx::app {
namespace {

namespace fs = std::filesystem;

constexpr const char* kRecoveryFolder = ".recovery";

fs::path newProjectFolder(const fs::path& location, const std::string& name) {
    if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\:*?\"<>|") != std::string::npos)
        throw std::runtime_error(std::format("\"{}\" cannot be the name of a folder", name));
    std::error_code error;
    const fs::path folder = fs::absolute(location / name, error);
    if (fs::exists(folder, error) && !(fs::is_directory(folder, error) && fs::is_empty(folder, error)))
        throw std::runtime_error(std::format("{} already exists and is not empty. Choose another name or location.", folder.string()));
    return folder;
}

void flushToDisk([[maybe_unused]] const fs::path& path) {
#if defined(__unix__) // platform code is allowed in src/app only (design 7.2)
    const int file = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (file < 0) return; // best effort: the data was written, only its durability is unknown
    ::fsync(file);
    ::close(file);
#endif
}

} // namespace

std::unique_ptr<Session> Session::builtIn(SceneKind kind) {
    std::unique_ptr<Session> session(new Session);
    session->project_.world = std::make_unique<World>();
    session->project_.name = "Built-in scene";
    buildScene(session->world(), kind);
    return session;
}

std::unique_ptr<Session> Session::create(const fs::path& location, const std::string& name, float voxelSize, io::Storage& storage) {
    std::unique_ptr<Session> session(new Session);
    session->folder_ = newProjectFolder(location, name);
    session->project_.world = std::make_unique<World>();
    session->project_.name = name;
    buildNewProject(session->world(), voxelSize);
    session->save(storage);
    return session;
}

std::unique_ptr<Session> Session::open(const fs::path& folder, bool useRecovery) {
    std::unique_ptr<Session> session(new Session);
    std::error_code error;
    session->folder_ = fs::absolute(folder, error).lexically_normal();
    if (!session->folder_.has_filename()) session->folder_ = session->folder_.parent_path(); // "project/"
    if (!io::isProjectFolder(session->folder_))
        throw std::runtime_error(std::format("{} is not a project: it contains no {}", session->folder_.string(), io::kProjectFileName));
    if (!useRecovery) {
        session->project_ = io::loadProject(session->folder_);
        return session;
    }
    session->project_ = io::loadProject(session->folder_ / kRecoveryFolder);
    session->project_.saved = io::savedFilesIn(session->folder_); // what we have is about the copy, but the next save goes there
    session->history_.markUnsaved();
    return session;
}

void Session::save(io::Storage& storage) {
    if (folder_.empty()) throw std::runtime_error("a built-in scene cannot be saved");
    io::saveProject(folder_, world(), project_.name, project_.saved, storage);
    history_.markSaved();
    writeScriptHelp(folder_);
    discardRecovery();
}

std::optional<Session::Recovery> Session::newerRecovery(const fs::path& folder) {
    std::error_code error;
    if (!io::isProjectFolder(folder / kRecoveryFolder)) return {};
    const fs::file_time_type recovered = fs::last_write_time(folder / kRecoveryFolder / io::kProjectFileName, error);
    if (error) return {};
    const fs::file_time_type saved = fs::last_write_time(folder / io::kProjectFileName, error);
    if (error || recovered <= saved) return {};
    return Recovery{saved, recovered};
}

bool Session::autosaveIfDue(std::chrono::steady_clock::time_point now, io::Storage& storage, const std::optional<Edit>& unfinished) {
    if (!hasUnsavedChanges() || recoveredState_ == history_.state() || now - lastAutosave_ < kAutosaveInterval) return false;
    lastAutosave_ = now;
    autosave(storage, unfinished);
    return true;
}

void Session::autosave(io::Storage& storage, const std::optional<Edit>& unfinished) {
    struct Performed { // until the end of this function, also after an error
        World& world;
        std::vector<Command> inverses;
        ~Performed() {
            while (!inverses.empty()) {
                world.apply(inverses.back());
                inverses.pop_back();
            }
        }
    } performed{world(), {}};
    if (unfinished)
        for (const Command& command : unfinished->commands)
            if (ApplyResult result = world().apply(command); result.ok) performed.inverses.push_back(std::move(result.inverse));
    const fs::path copy = folder_ / kRecoveryFolder;
    if (recovered_.states.empty()) { // the first one of this session. What is there is from another one
        std::error_code error;
        if (io::isProjectFolder(copy)) recovered_ = io::savedFilesIn(copy);
        else fs::remove_all(copy, error); // it was never finished
    }
    io::saveProject(copy, world(), project_.name, recovered_, storage);
    recoveredState_ = history_.state();
}

void Session::discardRecovery() {
    recovered_ = {};
    recoveredState_.reset();
    std::error_code error; // best effort: a copy that is older than the save is ignored anyway
    if (!folder_.empty()) fs::remove_all(folder_ / kRecoveryFolder, error);
}

void DiskStorage::write(const fs::path& file, std::span<const std::byte> bytes) {
    io::Storage::write(file, bytes);
    flushToDisk(file);
}

void DiskStorage::rename(const fs::path& from, const fs::path& to) {
    io::Storage::rename(from, to);
    flushToDisk(to.parent_path()); // the directory entry
}

} // namespace vx::app
