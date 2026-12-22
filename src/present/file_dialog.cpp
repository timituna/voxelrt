#include "present/file_dialog.h"

#include <SDL3/SDL.h>

#include <mutex>
#include <utility>

namespace vx::present {

struct FileDialog::Shared {
    std::mutex mutex; // SDL may answer from another thread
    std::optional<Result> result;
    SDL_DialogFileFilter filter{}; // has to stay alive as long as the dialog is open
    bool open = false;

    static void answer(void* userdata, const char* const* files, int) {
        const std::unique_ptr<std::shared_ptr<Shared>> shared(static_cast<std::shared_ptr<Shared>*>(userdata));
        const std::lock_guard lock((*shared)->mutex);
        Result result;
        if (!files) result.error = SDL_GetError();
        else if (*files) result.path = *files;
        (*shared)->result = std::move(result);
        (*shared)->open = false;
    }
};

FileDialog::FileDialog() : shared_(std::make_shared<Shared>()) {}
FileDialog::~FileDialog() = default;

bool FileDialog::begin() {
    const std::lock_guard lock(shared_->mutex);
    return !std::exchange(shared_->open, true);
}

bool FileDialog::chooseFolder(SDL_Window* parent) {
    if (!begin()) return false;
    SDL_ShowOpenFolderDialog(Shared::answer, new std::shared_ptr<Shared>(shared_), parent, nullptr, false);
    return true;
}

bool FileDialog::chooseFile(SDL_Window* parent, const char* description, const char* extension) {
    if (!begin()) return false;
    shared_->filter = {description, extension};
    SDL_ShowOpenFileDialog(Shared::answer, new std::shared_ptr<Shared>(shared_), parent, &shared_->filter, 1, nullptr, false);
    return true;
}

std::optional<FileDialog::Result> FileDialog::poll() {
    const std::lock_guard lock(shared_->mutex);
    return std::exchange(shared_->result, std::nullopt);
}

} // namespace vx::present
