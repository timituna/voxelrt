#pragma once
#include <optional>
#include <string>

namespace util {

// Driver version from the kernel module, e.g. "620.70.06". Reads
// /proc/driver/nvidia/version; nullopt when no NVIDIA driver is present.
std::optional<std::string> nvidiaDriverVersion();

// True if `actual` >= `minimum` using dotted numeric comparison.
bool versionAtLeast(const std::string& actual, const std::string& minimum);

}  // namespace util
