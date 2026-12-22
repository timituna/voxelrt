#include "present/folder_dialog.h"

#include <SDL3/SDL.h>

#include <mutex>
#include <utility>

namespace vx::present {

struct FolderDialog::Shared {
    std::mutex mutex; // SDL may answer from another thread
    std::optional<Result> result;
    bool open = false;
};

FolderDialog::FolderDialog() : shared_(std::make_shared<Shared>()) {}
FolderDialog::~FolderDialog() = default;

void FolderDialog::open(SDL_Window* parent, const std::string& startAt) {
    {
        const std::lock_guard lock(shared_->mutex);
        if (std::exchange(shared_->open, true)) return;
    }
    const auto answer = [](void* userdata, const char* const* files, int) {
        const std::unique_ptr<std::shared_ptr<Shared>> shared(static_cast<std::shared_ptr<Shared>*>(userdata));
        const std::lock_guard lock((*shared)->mutex);
        Result result;
        if (!files) result.error = SDL_GetError();
        else if (*files) result.path = *files;
        (*shared)->result = std::move(result);
        (*shared)->open = false;
    };
    SDL_ShowOpenFolderDialog(answer, new std::shared_ptr<Shared>(shared_), parent, startAt.empty() ? nullptr : startAt.c_str(), false);
}

std::optional<FolderDialog::Result> FolderDialog::poll() {
    const std::lock_guard lock(shared_->mutex);
    return std::exchange(shared_->result, std::nullopt);
}

} // namespace vx::present
