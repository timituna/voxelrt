// Persistent identity (design 5.1). Entities and assets are referred to by Uuid in everything that
// can outlive a frame: components, commands and, in v2, files.
#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace vx {

struct Uuid {
    uint64_t hi = 0, lo = 0;

    auto operator<=>(const Uuid&) const = default;
    bool isNull() const { return hi == 0 && lo == 0; }
};

Uuid generateUuid();                          // random (version 4), never null
Uuid combine(Uuid a, Uuid b);                 // the same two always give the same one
std::string toString(Uuid id);                // "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx"
std::optional<Uuid> parseUuid(std::string_view text);

} // namespace vx

template <> struct std::hash<vx::Uuid> {
    std::size_t operator()(const vx::Uuid& id) const noexcept {
        return static_cast<std::size_t>(id.hi ^ (id.lo * 0x9E3779B97F4A7C15ull));
    }
};
