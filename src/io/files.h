// Whole-file access. All functions throw std::runtime_error with the path and the reason.
#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

namespace vx::io {

// What saving a project needs from the disk. The app adds flushing to the hardware (that needs platform
// code, design 7.2), and tests make it fail on purpose.
class Storage {
public:
    virtual ~Storage() = default;
    virtual void write(const std::filesystem::path& file, std::span<const std::byte> bytes); // creates or truncates
    virtual void rename(const std::filesystem::path& from, const std::filesystem::path& to); // replaces `to`
    virtual void remove(const std::filesystem::path& file);                                  // may be absent
};

std::vector<std::byte> readFile(const std::filesystem::path& file);

// Writes next to `file` and renames, so that a crash never leaves half a file.
void replaceFile(const std::filesystem::path& file, std::string_view text);

inline std::span<const std::byte> bytesOf(std::string_view text) {
    return std::as_bytes(std::span(text.data(), text.size()));
}

} // namespace vx::io
