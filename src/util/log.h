#pragma once
#include <cstdarg>
#include <cstdio>

namespace util {

enum class Level { Info, Warn, Error };

inline void logf(Level level, const char* fmt, ...) {
    const char* tag = level == Level::Info ? "info" : (level == Level::Warn ? "warn" : "error");
    std::fprintf(stderr, "[%s] ", tag);
    va_list args;
    va_start(args, fmt);
    std::vfprintf(stderr, fmt, args);
    va_end(args);
    std::fputc('\n', stderr);
}

}  // namespace util
