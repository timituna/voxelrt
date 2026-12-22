// Commands: the only intent-driven way to change the World (design 5.4, ADR-0020). They refer to
// entities and assets by Uuid, so an inverse stays valid after its target was deleted and recreated.
#pragma once

#include "core/components.h"
#include "core/model_codec.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace vx {

struct VoxelRun { // `length` cells starting at (x, y, z), along +x; one voxel by default
    uint16_t x, y, z;
    uint8_t material; // palette slot; 0 = erase
    uint16_t length = 1;
    bool operator==(const VoxelRun&) const = default;
};

// ---- entities -----------------------------------------------------------------------------------
struct CreateEntity { // must contain a Name; at most one component per type
    Uuid id;
    std::vector<AnyComponent> components;
};
struct DestroyEntity { // rejected while the entity has children; inverse = CreateEntity with a snapshot
    Uuid id;
};
struct SetComponent { // adds or replaces; inverse = old value or RemoveComponent
    Uuid id;
    AnyComponent value;
};
struct RemoveComponent {
    Uuid id;
    std::size_t type; // AnyComponent index
};

// ---- voxels -------------------------------------------------------------------------------------
struct SetVoxels { // inverse = previous values
    Uuid model;
    std::vector<VoxelRun> runs;
};
struct ResizeModel { // old cell c becomes c + offset; the contents keep their place in the world
    Uuid model;
    glm::uvec3 dims;
    glm::ivec3 offset{0};
    std::vector<VoxelRun> restored; // filled in an inverse: the cells the original resize cut off
};
struct SetPaletteSlot { // inverse = previous material
    Uuid model;
    uint32_t slot;  // 1..255
    Uuid material;  // null = unassigned
};

// ---- assets and project (design v2 5.1) -----------------------------------------------------------
struct CreateModel { // new, duplicated, imported, loaded or brought back by undo
    Uuid id;
    std::string name;
    EncodedModel model; // null = the file is missing: a placeholder that keeps references alive
};
struct DestroyModel { // rejected while entities use it; inverse = CreateModel with the contents
    Uuid id;
};
struct CreateMaterial {
    Uuid id;
    std::string name;
    MaterialAsset value;
};
struct DestroyMaterial { // rejected while palettes use it, and for the Default material
    Uuid id;
};
struct SetMaterial {
    Uuid id;
    MaterialAsset value;
};
struct RenameAsset { // a model or a material
    Uuid id;
    std::string name;
};
struct SetVoxelSize { // how large one voxel is; changes no other number (design v2 4.4)
    float metres;
};

using Command = std::variant<CreateEntity, DestroyEntity, SetComponent, RemoveComponent, SetVoxels, ResizeModel,
                             SetPaletteSlot, CreateModel, DestroyModel, CreateMaterial, DestroyMaterial, SetMaterial,
                             RenameAsset, SetVoxelSize>;

struct ApplyResult {
    bool ok = false;
    std::string error; // set when !ok; the World is then unchanged
    Command inverse;   // set when ok
};

} // namespace vx
