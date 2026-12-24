#include "core/volume_codec.h"

#include "core/bytes.h"
#include "core/voxel_ops.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <format>

namespace vx {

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

namespace {

constexpr std::array<uint8_t, 4> kMagic{'V', 'X', 'M', 0x1A};

void writeCells(const Chunk& chunk, ByteWriter& out) {
    forEachStretch(chunk, [&](uint32_t, uint32_t length, MaterialNumber material) {
        out.varint(length);
        out.u16(material);
    });
}

// Reads kChunkCells cells. readValue() reads one value, f(first, length, value) gets every stretch that is not
// air. False = damaged.
template <class Read, class F> bool readCells(ByteReader& in, Read&& readValue, F&& f) {
    for (uint32_t at = 0; at < kChunkCells;) {
        const uint32_t length = in.varint(), value = readValue();
        if (!in.ok || length == 0 || length > kChunkCells - at) return false;
        if (value != 0) f(at, length, static_cast<MaterialNumber>(value));
        at += length;
    }
    return true;
}
// The same into a chunk, which stays small if all of it is one material.
template <class Read> bool readChunk(ByteReader& in, Read&& readValue, Chunk& chunk) {
    const bool ok = readCells(in, readValue, [&](uint32_t at, uint32_t length, MaterialNumber value) {
        if (length == kChunkCells) chunk.uniform = value;
        else std::fill_n(writableCells(chunk) + at, length, value);
    });
    if (ok) settle(chunk);
    return ok;
}

// f(coord) reads the cells of each chunk and returns whether they are fine.
template <class F> std::string forEachChunkIn(ByteReader& in, F&& f) {
    const uint32_t count = in.u32();
    std::optional<ChunkCoord> last;
    for (uint32_t i = 0; i < count; ++i) {
        const int x = in.i16(), y = in.i16(), z = in.i16();
        const ChunkCoord coord{x, y, z};
        if (!in.ok || !isInReach(firstCell(coord)) || (last && !(*last < coord))) return "damaged chunk list";
        if (!f(coord)) return "damaged voxels";
        last = coord;
    }
    return {};
}
// `readValue(in)` reads one value.
template <class Read> std::string readChunks(ByteReader& in, Read&& readValue, ChunkMap& chunks, std::size_t mostMixed) {
    ByteReader ahead = in; // see how much it is before taking memory for it
    std::size_t mixed = 0, all = 0;
    std::string error = forEachChunkIn(ahead, [&](ChunkCoord) {
        uint32_t solid = 0;
        MaterialNumber first = kAir;
        bool isMixed = false;
        const bool ok = readCells(ahead, [&] { return readValue(ahead); }, [&](uint32_t, uint32_t length, MaterialNumber value) {
            if (solid == 0) first = value;
            isMixed |= value != first;
            solid += length;
        });
        mixed += isMixed || solid < kChunkCells ? 1 : 0;
        ++all;
        return ok && solid > 0; // empty chunks are never written
    });
    if (!error.empty()) return error;
    if (mixed > mostMixed || all > kMostChunks) return "it needs too much memory";

    return forEachChunkIn(in, [&](ChunkCoord coord) { return readChunk(in, [&] { return readValue(in); }, chunks[coord]); });
}

std::string checkFile(std::span<const std::byte> bytes, uint32_t firstVersion, uint32_t lastVersion) {
    const uint32_t version = volumeFormatOf(bytes);
    if (version == 0) return "not a file with voxels";
    if (version > lastVersion)
        return std::format("written by a newer version of this program (format {}, this one reads up to {})", version, kVolumeFormatVersion);
    if (version < firstVersion) return "damaged header";
    if (bytes.size() < 12 || ByteReader(bytes.last(4)).u32() != crc32(bytes.first(bytes.size() - 4)))
        return "damaged or incomplete: the checksum does not match";
    return {};
}

} // namespace

uint32_t volumeFormatOf(std::span<const std::byte> bytes) {
    ByteReader in(bytes);
    for (const uint8_t c : kMagic)
        if (in.u8() != c) return 0;
    return in.u32();
}

EncodedBytes encodeChunk(const Chunk& chunk) {
    if (chunk.filled == 0) return nullptr;
    ByteWriter out;
    writeCells(chunk, out);
    out.bytes.shrink_to_fit(); // undo steps keep these for a long time
    return std::make_shared<const std::vector<std::byte>>(std::move(out.bytes));
}

std::optional<Chunk> decodeChunk(std::span<const std::byte> bytes) {
    ByteReader in(bytes);
    Chunk chunk;
    if (!readChunk(in, [&] { return in.u16(); }, chunk) || in.position() != bytes.size()) return std::nullopt;
    return chunk;
}

EncodedBytes encodeVolume(const VoxelVolume& v) {
    ByteWriter out;
    for (const uint8_t c : kMagic) out.u8(c);
    out.u32(kVolumeFormatVersion);
    out.u32(static_cast<uint32_t>(v.chunks.size()));
    for (const auto& [coord, chunk] : v.chunks) {
        for (const int c : {coord.x, coord.y, coord.z}) out.u16(static_cast<uint32_t>(c) & 0xFFFFu);
        writeCells(*chunk, out);
    }
    out.u32(crc32(out.bytes));
    out.bytes.shrink_to_fit();
    return std::make_shared<const std::vector<std::byte>>(std::move(out.bytes));
}

std::optional<VoxelVolume> decodeVolume(std::span<const std::byte> bytes, std::string& error, std::size_t mostMixed) {
    error = checkFile(bytes, kVolumeFormatVersion, kVolumeFormatVersion);
    if (!error.empty()) return std::nullopt;
    ByteReader in(bytes.subspan(8));
    ChunkMap chunks;
    error = readChunks(in, [](ByteReader& from) { return from.u16(); }, chunks, mostMixed);
    if (error.empty() && (!in.ok || in.position() + 12 != bytes.size())) error = "damaged or incomplete";
    if (!error.empty()) return std::nullopt;
    return makeVolume(std::move(chunks));
}

VoxelVolume renumbered(const VoxelVolume& v, std::span<const MaterialNumber> numbers) {
    ChunkMap chunks;
    for (const auto& [coord, old] : v.chunks) {
        Chunk& chunk = chunks.emplace_hint(chunks.end(), coord, *old)->second;
        if (chunk.cells.empty()) chunk.uniform = numbers[chunk.uniform];
        for (MaterialNumber& cell : chunk.cells) cell = numbers[cell];
    }
    return makeVolume(std::move(chunks));
}

// ---- formats 1 and 2 ----------------------------------------------------------------------------

namespace {

std::string readPalette(ByteReader& in, OldModel& m) {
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

// Version 1: models had a size, their cells began at (0, 0, 0), and `pivot` was the cell at the entity's position.
std::string readVersion1(ByteReader& in, OldModel& m) {
    constexpr uint32_t kMostCells = 512; // per axis
    constexpr int kFarthestPivot = 2048 - int(kMostCells);
    glm::uvec3 dims;
    glm::ivec3 pivot;
    for (int axis = 0; axis < 3; ++axis) dims[axis] = in.u32();
    for (int axis = 0; axis < 3; ++axis) pivot[axis] = static_cast<int32_t>(in.u32());
    for (int axis = 0; axis < 3; ++axis) {
        if (dims[axis] < 1 || dims[axis] > kMostCells) return "impossible size";
        if (std::abs(int64_t(pivot[axis])) > kFarthestPivot) return "impossible pivot";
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
        const bool ok = readCells(in, [&] { return in.u8(); }, [&](uint32_t at, uint32_t length, MaterialNumber value) {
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
    applyRuns(m.volume, runs);
    m.volume.dirtyChunks.clear();
    return {};
}

} // namespace

std::optional<OldModel> decodeOldModel(std::span<const std::byte> bytes, std::string& error, std::size_t mostMixed) {
    error = checkFile(bytes, 1, 2);
    if (!error.empty()) return std::nullopt;
    ByteReader in(bytes.subspan(8));
    OldModel m;
    if (volumeFormatOf(bytes) == 1) error = readVersion1(in, m);
    else if (error = readPalette(in, m); error.empty()) {
        ChunkMap chunks;
        error = readChunks(in, [](ByteReader& from) { return from.u8(); }, chunks, mostMixed);
        m.volume = makeVolume(std::move(chunks));
    }
    if (error.empty() && (!in.ok || in.position() + 12 != bytes.size())) error = "damaged or incomplete";
    if (error.empty() && countMixed(m.volume) > mostMixed) error = "it needs too much memory"; // version 1: at most 4096 chunks
    if (!error.empty()) return std::nullopt;
    return m;
}

} // namespace vx
