#include "core/log.h"

#include <cstdio>

namespace vx::log {

void write(Level level, std::string_view message) {
    const char* prefix = level == Level::Info ? "" : level == Level::Warning ? "warning: " : "error: ";
    std::fprintf(stderr, "[vx] %s%.*s\n", prefix, static_cast<int>(message.size()), message.data());
}

} // namespace vx::log
