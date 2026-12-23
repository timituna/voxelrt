// Little-endian numbers in a row of bytes, for the binary files and the undo history.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace vx {

uint32_t crc32(std::span<const std::byte> bytes);

class ByteWriter {
public:
    std::vector<std::byte> bytes;

    void u8(uint32_t v) { bytes.push_back(static_cast<std::byte>(v)); }
    void u16(uint32_t v) { u8(v & 0xFFu), u8(v >> 8); }
    void u32(uint32_t v) { u16(v & 0xFFFFu), u16(v >> 16); }
    void varint(uint32_t v) {
        for (; v >= 0x80u; v >>= 7) u8((v & 0x7Fu) | 0x80u);
        u8(v);
    }
};

class ByteReader {
public:
    explicit ByteReader(std::span<const std::byte> bytes) : bytes_(bytes) {}

    bool ok = true; // false once anything was read past the end; the values are then 0

    uint32_t u8() {
        if (at_ >= bytes_.size()) {
            ok = false;
            return 0;
        }
        return static_cast<uint32_t>(bytes_[at_++]);
    }
    uint32_t u16() {
        const uint32_t low = u8();
        return low | u8() << 8;
    }
    int i16() { return static_cast<int16_t>(static_cast<uint16_t>(u16())); }
    uint32_t u32() {
        const uint32_t low = u16();
        return low | u16() << 16;
    }
    uint64_t u64() {
        const uint64_t low = u32();
        return low | uint64_t(u32()) << 32;
    }
    uint32_t varint() {
        uint32_t v = 0;
        for (int shift = 0; shift < 28; shift += 7) {
            const uint32_t b = u8();
            v |= (b & 0x7Fu) << shift;
            if ((b & 0x80u) == 0) return v;
        }
        ok = false;
        return 0;
    }
    std::size_t position() const { return at_; }

private:
    std::span<const std::byte> bytes_;
    std::size_t at_ = 0;
};

} // namespace vx
