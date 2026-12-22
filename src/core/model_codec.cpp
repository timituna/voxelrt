#include "core/model_codec.h"

#include "core/voxel_ops.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>

namespace vx {
namespace {

using gpu::kBrick;
using gpu::kEditChunk;

constexpr std::array<uint8_t, 4> kMagic{'V', 'X', 'M', 0x1A};
constexpr uint32_t kChunkCells = kEditChunk * kEditChunk * kEditChunk;

uint32_t crc32(std::span<const std::byte> bytes) {
    static const std::array<uint32_t, 256> kTable = [] {
        std::array<uint32_t, 256> table{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int bit = 0; bit < 8; ++bit) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        return table;
    }();
    uint32_t crc = ~0u;
    for (const std::byte b : bytes) crc = kTable[(crc ^ static_cast<uint32_t>(b)) & 0xFFu] ^ (crc >> 8);
    return ~crc;
}

class Writer {
public:
    std::vector<std::byte> bytes;

    void u8(uint32_t v) { bytes.push_back(static_cast<std::byte>(v)); }
    void u16(uint32_t v) { u8(v & 0xFFu), u8(v >> 8); }
    void u32(uint32_t v) { u16(v & 0xFFFFu), u16(v >> 16); }
    void u64(uint64_t v) { u32(static_cast<uint32_t>(v)), u32(static_cast<uint32_t>(v >> 32)); }
    void varint(uint32_t v) {
        for (; v >= 0x80u; v >>= 7) u8((v & 0x7Fu) | 0x80u);
        u8(v);
    }
    void patchU32(std::size_t at, uint32_t v) {
        for (int i = 0; i < 4; ++i) bytes[at + std::size_t(i)] = static_cast<std::byte>(v >> (8 * i));
    }
};

class Reader {
public:
    explicit Reader(std::span<const std::byte> bytes) : bytes_(bytes) {}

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

bool isChunkEmpty(const VoxelModel& m, glm::uvec3 chunk) {
    constexpr uint32_t kBricks = kEditChunk / kBrick;
    for (uint32_t z = 0; z < kBricks; ++z)
        for (uint32_t y = 0; y < kBricks; ++y)
            for (uint32_t x = 0; x < kBricks; ++x)
                if (m.occupancy[brickIndex(m, chunk.x * kBricks + x, chunk.y * kBricks + y, chunk.z * kBricks + z)]) return false;
    return true;
}

void encodeChunk(const VoxelModel& m, glm::uvec3 chunk, Writer& out) {
    std::array<uint8_t, kChunkCells> cells;
    const glm::uvec3 base = chunk * kEditChunk;
    for (uint32_t z = 0, at = 0; z < kEditChunk; ++z)
        for (uint32_t y = 0; y < kEditChunk; ++y, at += kEditChunk)
            std::memcpy(&cells[at], &m.cells[cellIndex(m, base.x, base.y + y, base.z + z)], kEditChunk);

    for (uint32_t i = 0; i < kChunkCells;) {
        const uint8_t value = cells[i];
        uint32_t end = i + 1;
        const uint64_t pattern = 0x0101010101010101ull * value;
        for (uint64_t word = 0; end + 8 <= kChunkCells; end += 8) { // long runs, eight cells at a time
            std::memcpy(&word, &cells[end], 8);
            if (word != pattern) break;
        }
        while (end < kChunkCells && cells[end] == value) ++end;
        out.varint(end - i);
        out.u8(value);
        i = end;
    }
}

} // namespace

EncodedModel encodeModel(const VoxelModel& m) {
    Writer out;
    for (const uint8_t c : kMagic) out.u8(c);
    out.u32(kModelFormatVersion);
    for (int axis = 0; axis < 3; ++axis) out.u32(m.dims[axis]);
    for (int axis = 0; axis < 3; ++axis) out.u32(static_cast<uint32_t>(m.pivot[axis]));

    const auto used = std::count_if(m.palette.begin() + 1, m.palette.end(), [](Uuid id) { return !id.isNull(); });
    out.u32(static_cast<uint32_t>(used));
    for (uint32_t slot = 1; slot < gpu::kPaletteSize; ++slot) {
        if (m.palette[slot].isNull()) continue;
        out.u8(slot);
        out.u64(m.palette[slot].hi);
        out.u64(m.palette[slot].lo);
    }

    const std::size_t countAt = out.bytes.size();
    out.u32(0);
    uint32_t count = 0;
    const glm::uvec3 chunks = m.capacity / kEditChunk;
    for (uint32_t z = 0; z < chunks.z; ++z)
        for (uint32_t y = 0; y < chunks.y; ++y)
            for (uint32_t x = 0; x < chunks.x; ++x) {
                if (isChunkEmpty(m, {x, y, z})) continue;
                out.u16(x), out.u16(y), out.u16(z);
                encodeChunk(m, {x, y, z}, out);
                ++count;
            }
    out.patchU32(countAt, count);
    out.u32(crc32(out.bytes));
    out.bytes.shrink_to_fit(); // undo steps keep these for a long time
    return std::make_shared<const std::vector<std::byte>>(std::move(out.bytes));
}

std::optional<VoxelModel> decodeModel(std::span<const std::byte> bytes, std::string& error) {
    const auto fail = [&](std::string why) {
        error = std::move(why);
        return std::nullopt;
    };
    Reader in(bytes);
    for (const uint8_t c : kMagic)
        if (in.u8() != c) return fail("not a voxel model file");
    const uint32_t version = in.u32();
    if (version > kModelFormatVersion)
        return fail(std::format("written by a newer version of this program (format {}, this one reads up to {})", version, kModelFormatVersion));
    if (version == 0) return fail("damaged header");
    // Older versions are upgraded here, once there are any.

    if (bytes.size() < 8 || Reader(bytes.last(4)).u32() != crc32(bytes.first(bytes.size() - 4)))
        return fail("damaged or incomplete: the checksum does not match");

    glm::uvec3 dims;
    glm::ivec3 pivot;
    for (int axis = 0; axis < 3; ++axis) dims[axis] = in.u32();
    for (int axis = 0; axis < 3; ++axis) pivot[axis] = static_cast<int32_t>(in.u32());
    for (int axis = 0; axis < 3; ++axis) {
        if (dims[axis] < 1 || dims[axis] > kMaxModelDim) return fail("impossible size");
        if (pivot[axis] < -(1 << 20) || pivot[axis] > (1 << 20)) return fail("impossible pivot");
    }
    VoxelModel m = makeVoxelModel(dims);
    m.pivot = pivot;

    const uint32_t used = in.u32();
    for (uint32_t i = 0, last = 0; i < used; ++i) {
        const uint32_t slot = in.u8();
        const uint64_t hi = in.u64();
        if (slot <= last || !in.ok) return fail("damaged palette");
        m.palette[slot] = {hi, in.u64()};
        last = slot;
    }

    const glm::uvec3 chunks = m.capacity / kEditChunk;
    const uint32_t count = in.u32();
    for (uint32_t i = 0, next = 0; i < count; ++i) {
        const uint32_t x = in.u16(), y = in.u16(), z = in.u16();
        const uint32_t order = x + chunks.x * (y + chunks.y * z);
        if (!in.ok || x >= chunks.x || y >= chunks.y || z >= chunks.z || order < next) return fail("damaged chunk list");
        next = order + 1;
        const glm::uvec3 base = glm::uvec3(x, y, z) * kEditChunk;
        const glm::uvec3 inside = glm::min(m.dims - base, glm::uvec3(kEditChunk)); // cells that belong to the model
        for (uint32_t at = 0; at < kChunkCells;) {
            const uint32_t length = in.varint(), value = in.u8();
            if (!in.ok || length == 0 || length > kChunkCells - at) return fail("damaged voxels");
            if (value != 0) {
                for (uint32_t end = at + length; at < end;) { // row by row
                    const uint32_t cx = at % kEditChunk, cy = at / kEditChunk % kEditChunk, cz = at / (kEditChunk * kEditChunk);
                    const uint32_t part = std::min(end - at, kEditChunk - cx);
                    if (cx + part > inside.x || cy >= inside.y || cz >= inside.z) return fail("voxels outside the model");
                    std::memset(&m.cells[cellIndex(m, base.x + cx, base.y + cy, base.z + cz)], int(value), part);
                    at += part;
                }
                m.usage[value] += length;
            } else {
                at += length;
            }
        }
    }
    if (!in.ok || in.position() + 4 != bytes.size()) return fail("damaged or incomplete");
    rebuildOccupancy(m);
    return m;
}

} // namespace vx
