// A directory of its own for a test, removed at the end.
#pragma once

#include "core/uuid.h"

#include <filesystem>

namespace vxtest {

class TempDir {
public:
    TempDir() : path_(std::filesystem::temp_directory_path() / ("vx_test_" + vx::toString(vx::generateUuid()))) {
        std::filesystem::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

} // namespace vxtest
