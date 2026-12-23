#include "core/uuid.h"

#include <format>
#include <random>

namespace vx {

Uuid generateUuid() {
    thread_local std::mt19937_64 engine = [] {
        std::random_device device;
        std::seed_seq seed{device(), device(), device(), device(), device(), device(), device(), device()};
        return std::mt19937_64(seed);
    }();
    Uuid id{engine(), engine()};
    id.hi = (id.hi & ~0xF000ull) | 0x4000ull;              // version 4
    id.lo = (id.lo & ~(0xC0ull << 56)) | (0x80ull << 56);  // RFC 4122 variant
    return id;
}

Uuid combine(Uuid a, Uuid b) {
    const auto mix = [](uint64_t x) { // the finalizer of SplitMix64
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
        return x ^ (x >> 31);
    };
    const auto chain = [&](uint64_t seed) {
        for (const uint64_t part : {a.hi, a.lo, b.hi, b.lo}) seed = mix(seed + 0x9E3779B97F4A7C15ull + part);
        return seed;
    };
    Uuid id{chain(1), chain(2)};
    id.hi = (id.hi & ~0xF000ull) | 0x8000ull; // version 8: made in a way of our own
    id.lo = (id.lo & ~(0xC0ull << 56)) | (0x80ull << 56);
    return id;
}

std::string toString(Uuid id) {
    return std::format("{:08x}-{:04x}-{:04x}-{:04x}-{:012x}", id.hi >> 32, (id.hi >> 16) & 0xFFFF,
                       id.hi & 0xFFFF, id.lo >> 48, id.lo & 0xFFFF'FFFF'FFFFull);
}

std::optional<Uuid> parseUuid(std::string_view text) {
    if (text.size() != 36) return std::nullopt;
    uint64_t words[2] = {0, 0};
    int digits = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') return std::nullopt;
            continue;
        }
        uint64_t value = 0;
        if (c >= '0' && c <= '9') value = static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') value = static_cast<uint64_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') value = static_cast<uint64_t>(c - 'A' + 10);
        else return std::nullopt;
        uint64_t& word = words[digits / 16];
        word = (word << 4) | value;
        ++digits;
    }
    return Uuid{words[0], words[1]};
}

} // namespace vx
