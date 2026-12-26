// Commands: the only intent-driven way to change the World (design 5.4, ADR-0020). They refer to
// entities and assets by Uuid, so an inverse stays valid after its target was deleted and recreated.
#pragma once

#include "core/assets.h"
#include "core/components.h"
#include "core/input.h"
#include "core/volume_draft.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace vx {

// ---- entities (design v2.5 6.4) -----------------------------------------------------------------
// `owner` says whose entities are meant: null = the scene, otherwise a group definition. A change to a
// definition shows in all of its copies. SetComponent and RemoveComponent also take the definition itself as the id:
// that is for the components that belong to the contents of a group (belongsToContents()).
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
    std::vector<AnyComponent> components{}; // of the group itself, shared by its copies
    glm::ivec3 imageOffset{0};              // see GroupDefinition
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
struct CreateImage { // for materials and the sky
    Uuid id;
    std::string name; // of the file it came from
    ImageAsset image; // without a file: a placeholder for one that is missing
};
struct DestroyImage { // rejected while something uses it
    Uuid id;
};
// Script files are found in the project's folder. The project remembers which id belongs to which file (design v3 10.2).
struct CreateScript {
    Uuid id;
    std::string path; // below scripts/, with '/'
};
struct DestroyScript { // rejected while objects have it
    Uuid id;
};
struct RenameAsset { // a group definition, a material or a script, whose name is its path
    Uuid id;
    std::string name;
};
struct SetVoxelSize { // how large one voxel is; changes no other number (design v2 4.4)
    float metres;
};
struct SetGravity { // how fast things fall, in metres per second squared (design v3 7.2)
    float value;
};
struct SetInputMap { // which keys do what during play (design v3 7.1)
    InputMap value;
};

using Command = std::variant<CreateEntity, DestroyEntity, MoveEntity, SetComponent, RemoveComponent, EditVolume,
                             CreateDefinition, DestroyDefinition, SaveBlueprint, CreateMaterial, DestroyMaterial,
                             SetMaterial, RenameAsset, SetVoxelSize, CreateScript, DestroyScript, CreateImage, DestroyImage,
                             SetGravity, SetInputMap>;

struct ApplyResult {
    bool ok = false;
    std::string error; // set when !ok; the World is then unchanged
    Command inverse;   // set when ok
};

} // namespace vx
