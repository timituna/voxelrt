#include "core/uuid.h"

#include <cstdio>
#include <random>

namespace vx {

Uuid makeUuid() {
    static thread_local std::mt19937_64 rng{std::random_device{}() ^
                                            (static_cast<uint64_t>(std::random_device{}()) << 32)};
    Uuid id{rng(), rng()};
    id.hi = (id.hi & ~0xf000ull) | 0x4000ull;  // version 4
    id.lo = (id.lo & ~(0xc0ull << 56)) | (0x80ull << 56);
    return id;
}

Uuid uuidFromName(std::string_view name) {
    // Two independent FNV-1a 64 hashes; deterministic across machines.
    uint64_t a = 0xcbf29ce484222325ull;
    uint64_t b = 0x84222325cbf29ce4ull;
    for (const char ch : name) {
        a = (a ^ static_cast<unsigned char>(ch)) * 0x100000001b3ull;
        b = (b ^ static_cast<unsigned char>(ch)) * 0x100000001b3ull + 0x9e3779b97f4a7c15ull;
    }
    return Uuid{a | 1u, b};
}

std::string toString(Uuid id) {
    char buf[33];
    std::snprintf(buf, sizeof(buf), "%016llx%016llx", static_cast<unsigned long long>(id.hi),
                  static_cast<unsigned long long>(id.lo));
    return buf;
}

}  // namespace vx
