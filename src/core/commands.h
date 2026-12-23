// Commands: the only intent-driven way to change the World (design 5.4, ADR-0020). They refer to
// entities and assets by Uuid, so an inverse stays valid after its target was deleted and recreated.
#pragma once

#include "core/assets.h"
#include "core/components.h"
#include "core/volume_draft.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace vx {

// ---- entities (design v2.5 6.4) -----------------------------------------------------------------
// `owner` says whose entities are meant: null = the scene, otherwise a group definition. A change to a
// definition shows in all of its copies.
inline constexpr uint32_t kAtTheEnd = ~0u;

struct CreateEntity { // must contain a Name; at most one component per type
    Uuid id;
    std::vector<AnyComponent> components;
    Uuid owner{};
    uint32_t index = kAtTheEnd; // its place in the order of the Scene panel
};
struct DestroyEntity { // inverse = CreateEntity with a snapshot
    Uuid id;
    Uuid owner{};
};
struct MoveEntity { // to another place in the order; `index` counts without the entity itself
    Uuid id;
    uint32_t index;
    Uuid owner{};
};
struct SetComponent { // adds or replaces; inverse = old value or RemoveComponent
    Uuid id;
    AnyComponent value;
    Uuid owner{};
};
struct RemoveComponent {
    Uuid id;
    std::size_t type; // AnyComponent index
    Uuid owner{};
};

// ---- voxels -------------------------------------------------------------------------------------
struct EditVolume { // inverse = what the chunks contained before
    Uuid volume; // a group definition; null = the loose voxels
    std::vector<ChunkChange> chunks; // each at most once
};

// ---- groups (design v2.5 6.3) -------------------------------------------------------------------
struct EntityRecord {
    Uuid id;
    std::vector<AnyComponent> components; // in AnyComponent order
};
struct CreateDefinition { // the contents of a group: new, duplicated, imported, loaded or brought back by undo
    Uuid id;
    std::string name;
    EncodedBytes voxels; // as in a .vxm file; null = the file is missing: a placeholder that keeps references alive
    std::vector<EntityRecord> children;
    bool savedAsBlueprint = false;
};
struct DestroyDefinition { // rejected while groups use it
    Uuid id;
};
struct SaveBlueprint { // keep the definition in the project even without copies
    Uuid id;
    bool saved;
};

// ---- materials and project ----------------------------------------------------------------------
struct CreateMaterial {
    Uuid id;
    std::string name;
    MaterialNumber number; // World::nextMaterialNumber() for a new one
    MaterialAsset value;
};
struct DestroyMaterial { // rejected while voxels have it, and for the Default material
    Uuid id;
};
struct SetMaterial {
    Uuid id;
    MaterialAsset value;
};
struct RenameAsset { // a group definition or a material
    Uuid id;
    std::string name;
};
struct SetVoxelSize { // how large one voxel is; changes no other number (design v2 4.4)
    float metres;
};

using Command = std::variant<CreateEntity, DestroyEntity, MoveEntity, SetComponent, RemoveComponent, EditVolume,
                             CreateDefinition, DestroyDefinition, SaveBlueprint, CreateMaterial, DestroyMaterial,
                             SetMaterial, RenameAsset, SetVoxelSize>;

struct ApplyResult {
    bool ok = false;
    std::string error; // set when !ok; the World is then unchanged
    Command inverse;   // set when ok
};

} // namespace vx
