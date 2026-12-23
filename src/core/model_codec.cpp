#include "core/model_codec.h"

#include "core/voxel_ops.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <format>

namespace vx {
namespace {

constexpr std::array<uint8_t, 4> kMagic{'V', 'X', 'M', 0x1A};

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

void encodeCells(const std::array<uint8_t, kChunkCells>& cells, Writer& out) {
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

    const auto used = std::count_if(m.palette.begin() + 1, m.palette.end(), [](Uuid id) { return !id.isNull(); });
    out.u32(static_cast<uint32_t>(used));
    for (uint32_t slot = 1; slot < gpu::kPaletteSize; ++slot) {
        if (m.palette[slot].isNull()) continue;
        out.u8(slot);
        out.u64(m.palette[slot].hi);
        out.u64(m.palette[slot].lo);
    }
    out.u32(static_cast<uint32_t>(m.chunks.size()));
    for (const auto& [coord, chunk] : m.chunks) {
        for (const int c : {coord.x, coord.y, coord.z}) out.u16(static_cast<uint32_t>(c) & 0xFFFFu);
        encodeCells(chunk.cells, out);
    }
    out.u32(crc32(out.bytes));
    out.bytes.shrink_to_fit(); // undo steps keep these for a long time
    return std::make_shared<const std::vector<std::byte>>(std::move(out.bytes));
}

namespace {

// Reads kChunkCells cells. f(first, length, value) gets every run that is not air; false = damaged.
template <class F> bool readCells(Reader& in, F&& f) {
    for (uint32_t at = 0; at < kChunkCells;) {
        const uint32_t length = in.varint(), value = in.u8();
        if (!in.ok || length == 0 || length > kChunkCells - at) return false;
        if (value != 0) f(at, length, static_cast<uint8_t>(value));
        at += length;
    }
    return true;
}

std::string readPalette(Reader& in, VoxelModel& m) {
    const uint32_t used = in.u32();
    for (uint32_t i = 0, last = 0; i < used; ++i) {
        const uint32_t slot = in.u8();
        const uint64_t hi = in.u64();
        if (slot <= last || !in.ok) return "damaged palette";
        m.palette[slot] = {hi, in.u64()};
        last = slot;
    }
    return {};
}

std::string readChunks(Reader& in, VoxelModel& m) {
    const uint32_t count = in.u32();
    const auto coordinate = [&] { return int(static_cast<int16_t>(static_cast<uint16_t>(in.u16()))); };
    for (uint32_t i = 0; i < count; ++i) {
        const int x = coordinate(), y = coordinate(), z = coordinate();
        const ChunkCoord coord{x, y, z};
        if (!in.ok || !isInReach(firstCell(coord)) || (!m.chunks.empty() && !(m.chunks.rbegin()->first < coord))) return "damaged chunk list";
        Chunk& chunk = m.chunks[coord];
        const bool ok = readCells(in, [&](uint32_t at, uint32_t length, uint8_t value) { std::memset(&chunk.cells[at], value, length); });
        if (!ok) return "damaged voxels";
        refreshDerived(chunk);
        if (chunk.solid == 0) return "damaged voxels"; // empty chunks are never written
        for (const uint8_t cell : chunk.cells) ++m.usage[cell];
    }
    m.usage[0] = 0;
    return {};
}

// Version 1: models had a size, their cells began at (0, 0, 0), and `pivot` was the cell at the entity's position.
std::string readVersion1(Reader& in, VoxelModel& m) {
    constexpr uint32_t kMostCells = 512; // per axis
    glm::uvec3 dims;
    glm::ivec3 pivot;
    for (int axis = 0; axis < 3; ++axis) dims[axis] = in.u32();
    for (int axis = 0; axis < 3; ++axis) pivot[axis] = static_cast<int32_t>(in.u32());
    for (int axis = 0; axis < 3; ++axis) {
        if (dims[axis] < 1 || dims[axis] > kMostCells) return "impossible size";
        if (std::abs(int64_t(pivot[axis])) > kReach - int(kMostCells)) return "impossible pivot";
    }
    if (std::string error = readPalette(in, m); !error.empty()) return error;

    std::vector<VoxelRun> runs;
    const glm::uvec3 chunks = (dims + gpu::kChunk - 1u) / gpu::kChunk;
    const uint32_t count = in.u32();
    for (uint32_t i = 0, next = 0; i < count; ++i) {
        const uint32_t x = in.u16(), y = in.u16(), z = in.u16();
        const uint32_t order = x + chunks.x * (y + chunks.y * z);
        if (!in.ok || x >= chunks.x || y >= chunks.y || z >= chunks.z || order < next) return "damaged chunk list";
        next = order + 1;
        const glm::uvec3 base = glm::uvec3(x, y, z) * gpu::kChunk;
        bool inside = true;
        const bool ok = readCells(in, [&](uint32_t at, uint32_t length, uint8_t value) {
            for (const uint32_t end = at + length; at < end;) { // row by row
                const glm::uvec3 cell = base + glm::uvec3(at % gpu::kChunk, at / gpu::kChunk % gpu::kChunk, at / (gpu::kChunk * gpu::kChunk));
                const uint32_t part = std::min(end - at, gpu::kChunk - at % gpu::kChunk);
                inside &= cell.x + part <= dims.x && cell.y < dims.y && cell.z < dims.z;
                runs.push_back(runAt(glm::ivec3(cell) - pivot, value, int(part)));
                at += part;
            }
        });
        if (!ok) return "damaged voxels";
        if (!inside) return "voxels outside the model";
    }
    applySetVoxels(m, runs);
    m.dirtyChunks.clear();
    return {};
}

} // namespace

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
    if (bytes.size() < 8 || Reader(bytes.last(4)).u32() != crc32(bytes.first(bytes.size() - 4)))
        return fail("damaged or incomplete: the checksum does not match");

    VoxelModel m;
    std::string problem;
    if (version == 1) problem = readVersion1(in, m);
    else {
        problem = readPalette(in, m);
        if (problem.empty()) problem = readChunks(in, m);
    }
    if (!problem.empty()) return fail(std::move(problem));
    if (!in.ok || in.position() + 4 != bytes.size()) return fail("damaged or incomplete");
    return m;
}

} // namespace vx
