// The desktop's own "choose a folder" dialog (design v2 8.1). It may be missing: then the user types a path.
#pragma once

#include <memory>
#include <optional>
#include <string>

struct SDL_Window;

namespace vx::present {

class FolderDialog {
public:
    FolderDialog();
    ~FolderDialog();

    void open(SDL_Window* parent, const std::string& startAt); // returns at once; ignored while one is open

    struct Result {
        std::string path;  // empty: cancelled
        std::string error; // non-empty: this desktop has no dialog
    };
    std::optional<Result> poll(); // once per frame

private:
    struct Shared; // outlives this object if the dialog does
    std::shared_ptr<Shared> shared_;
};

} // namespace vx::present
