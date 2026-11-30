#pragma once
#include <cstdint>

#include "vrt/math.h"
#include "vxe/cube.h"
#include "vxe/material.h"

// Read-only, trivially copyable snapshot of a World, passed by value to CUDA
// kernels and used directly by the CPU renderer. Pointers are host or device
// pointers depending on who built the view; nothing here owns memory.
namespace vxe {

// Occupancy only: one bit per cell, 1 = a cube is there. No ids, no materials.
struct GridView {
    const uint32_t* bits = nullptr;
    IVec3 origin{};  // world position of cell (0,0,0)
    int dimX = 0;
    int dimY = 0;
    int dimZ = 0;
};

// Position -> cube index, open addressing with linear probing. Used only after
// the grid traversal has found an occupied cell.
struct CubeTableView {
    const uint64_t* keys = nullptr;
    const uint32_t* values = nullptr;
    uint32_t mask = 0;  // capacity - 1, capacity is a power of two
};

inline constexpr uint64_t kEmptyKey = ~0ull;

struct Environment {
    vrt::Vec3 sunDirection{0.45f, -0.75f, -0.5f};  // direction light travels (normalized by World)
    vrt::Vec3 sunColor{3.0f, 2.85f, 2.6f};
    vrt::Vec3 skyZenith{0.10f, 0.22f, 0.55f};
    vrt::Vec3 skyHorizon{0.62f, 0.72f, 0.86f};
    vrt::Vec3 ground{0.07f, 0.07f, 0.075f};  // what is "below the horizon" in empty space
    // Sky blend horizon -> zenith uses pow(elevation, skyExponent): 1 = linear.
    float skyExponent = 0.5f;
    // Faint lat/long lines and warm/cool tint below the horizon, so metals in
    // empty space have something to reflect. Turn off when the scene has a ground.
    bool groundGrid = true;
    float exposure = 1.0f;
};

struct WorldView {
    GridView grid{};
    CubeTableView table{};
    const Cube* cubes = nullptr;
    uint32_t cubeCount = 0;
    const Material* materials = nullptr;
    uint32_t materialCount = 0;
    Environment environment{};
};

// Packs a world position into a hash key. Each axis is kept to 21 bits, which
// covers +-1M cells, far beyond any grid this engine allocates.
VRT_HD inline uint64_t packPosition(IVec3 p) {
    const uint64_t bias = 1u << 20;
    return ((static_cast<uint64_t>(p.x) + bias) & 0x1fffffull) |
           (((static_cast<uint64_t>(p.y) + bias) & 0x1fffffull) << 21) |
           (((static_cast<uint64_t>(p.z) + bias) & 0x1fffffull) << 42);
}

VRT_HD inline uint32_t hashKey(uint64_t key) {
    key ^= key >> 33;
    key *= 0xff51afd7ed558ccdull;
    key ^= key >> 33;
    key *= 0xc4ceb9fe1a85ec53ull;
    key ^= key >> 33;
    return static_cast<uint32_t>(key);
}

VRT_HD inline uint32_t findCube(const CubeTableView& table, IVec3 position) {
    if (table.keys == nullptr) return kInvalidCube;
    const uint64_t key = packPosition(position);
    uint32_t slot = hashKey(key) & table.mask;
    for (uint32_t probe = 0; probe <= table.mask; ++probe) {
        const uint64_t stored = table.keys[slot];
        if (stored == key) return table.values[slot];
        if (stored == kEmptyKey) return kInvalidCube;
        slot = (slot + 1) & table.mask;
    }
    return kInvalidCube;
}

VRT_HD inline bool gridOccupied(const GridView& g, int cx, int cy, int cz) {
    const uint32_t index = static_cast<uint32_t>(cx) +
                           static_cast<uint32_t>(g.dimX) *
                               (static_cast<uint32_t>(cy) + static_cast<uint32_t>(g.dimY) *
                                                                static_cast<uint32_t>(cz));
    return (g.bits[index >> 5] >> (index & 31u)) & 1u;
}

}  // namespace vxe
