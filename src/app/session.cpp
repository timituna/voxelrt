#include "app/session.h"

#include "app/scenes.h"

#include <format>
#include <stdexcept>

#if defined(__unix__)
#include <fcntl.h>
#include <unistd.h>
#endif

namespace vx::app {
namespace {

namespace fs = std::filesystem;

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

std::unique_ptr<Session> Session::open(const fs::path& folder) {
    std::unique_ptr<Session> session(new Session);
    std::error_code error;
    session->folder_ = fs::absolute(folder, error).lexically_normal();
    if (!session->folder_.has_filename()) session->folder_ = session->folder_.parent_path(); // "project/"
    if (!io::isProjectFolder(session->folder_))
        throw std::runtime_error(std::format("{} is not a project: it contains no {}", session->folder_.string(), io::kProjectFileName));
    session->project_ = io::loadProject(session->folder_);
    return session;
}

void Session::save(io::Storage& storage) {
    if (folder_.empty()) throw std::runtime_error("a built-in scene cannot be saved");
    io::saveProject(folder_, world(), project_.name, project_.saved, storage);
    history_.markSaved();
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
