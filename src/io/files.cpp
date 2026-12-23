#include "io/files.h"

#include <format>
#include <fstream>
#include <stdexcept>

namespace vx::io {
namespace {

[[noreturn]] void fail(const char* what, const std::filesystem::path& file, const std::string& why = "") {
    throw std::runtime_error(std::format("cannot {} {}{}{}", what, file.string(), why.empty() ? "" : ": ", why));
}

} // namespace

void Storage::write(const std::filesystem::path& file, std::span<const std::byte> bytes) {
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    if (!stream) fail("create", file);
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    stream.close(); // reports a full disk
    if (!stream) fail("write", file, "is the disk full?");
}

void Storage::rename(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code error;
    std::filesystem::rename(from, to, error);
    if (error) fail("replace", to, error.message());
}

void Storage::remove(const std::filesystem::path& file) {
    std::error_code error;
    std::filesystem::remove(file, error);
    if (error) fail("remove", file, error.message());
}

std::vector<std::byte> readFile(const std::filesystem::path& file) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error)) fail("open", file, "no such file");
    std::ifstream stream(file, std::ios::binary | std::ios::ate);
    if (!stream) fail("open", file);
    std::vector<std::byte> bytes;
    try {
        bytes.resize(static_cast<std::size_t>(stream.tellg()));
    } catch (const std::exception&) {
        fail("read", file, "it is too large for the memory");
    }
    stream.seekg(0);
    stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!stream) fail("read", file);
    return bytes;
}

void replaceFile(const std::filesystem::path& file, std::string_view text) {
    std::filesystem::path temporary = file;
    temporary += ".tmp";
    Storage storage;
    storage.write(temporary, bytesOf(text));
    storage.rename(temporary, file);
}

} // namespace vx::io
