// The desktop's own dialogs for choosing a folder or a file (design v2 8.1). They may be missing: then the
// user types a path.
#pragma once

#include <memory>
#include <optional>
#include <string>

struct SDL_Window;

namespace vx::present {

class FileDialog {
public:
    FileDialog();
    ~FileDialog();

    // Both return at once; false = a dialog is open already.
    bool chooseFolder(SDL_Window* parent);
    bool chooseFile(SDL_Window* parent, const char* description, const char* extension); // string literals: SDL keeps them

    struct Result {
        std::string path;  // empty: cancelled
        std::string error; // non-empty: this desktop has no dialog
    };
    std::optional<Result> poll(); // once per frame

private:
    struct Shared; // outlives this object if the dialog does
    bool begin();
    std::shared_ptr<Shared> shared_;
};

} // namespace vx::present
