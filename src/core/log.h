// Minimal logging to stderr. No sinks, no levels to configure: this is a developer tool.
#pragma once

#include <format>
#include <string_view>
#include <utility>

namespace vx::log {

enum class Level { Info, Warning, Error };

void write(Level level, std::string_view message);

template <class... Args> void info(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Info, std::format(fmt, std::forward<Args>(args)...));
}
template <class... Args> void warn(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Warning, std::format(fmt, std::forward<Args>(args)...));
}
template <class... Args> void error(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Error, std::format(fmt, std::forward<Args>(args)...));
}

} // namespace vx::log
