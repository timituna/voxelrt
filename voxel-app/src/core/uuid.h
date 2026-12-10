#pragma once
#include <compare>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace vx {

// Persistent identity of entities and assets (design §5.1). Saved in files and
// used by commands; entt::entity values are runtime only.
struct Uuid {
    uint64_t hi = 0;
    uint64_t lo = 0;

    bool valid() const { return hi != 0 || lo != 0; }
    friend bool operator==(const Uuid&, const Uuid&) = default;
    friend auto operator<=>(const Uuid&, const Uuid&) = default;
};

struct UuidHash {
    std::size_t operator()(const Uuid& u) const noexcept {
        return static_cast<std::size_t>(u.hi * 0x9e3779b97f4a7c15ull ^ u.lo);
    }
};

// Random (version 4 style) id.
Uuid makeUuid();
// Deterministic id derived from a name; used for built-in scenes so every run
// and every machine produces the same ids.
Uuid uuidFromName(std::string_view name);
// 32 lowercase hex digits.
std::string toString(Uuid id);

}  // namespace vx
