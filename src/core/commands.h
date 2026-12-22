// Commands: the only intent-driven way to change the World (design 5.4, ADR-0020). They refer to
// entities and assets by Uuid, so an inverse stays valid after its target was deleted and recreated.
#pragma once

#include "core/components.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace vx {

struct VoxelEdit {
    uint16_t x, y, z;
    uint8_t material; // 0 = erase
    bool operator==(const VoxelEdit&) const = default;
};

struct VoxelRun { // `length` equal cells starting at (x, y, z), along +x
    uint16_t x, y, z;
    uint16_t length;
    uint8_t material;
    bool operator==(const VoxelRun&) const = default;
};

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
struct SetVoxels { // inverse = previous values
    Uuid model;
    std::vector<VoxelEdit> edits;
};
struct ResizeModel { // changes the logical size; grows the capacity if needed
    Uuid model;
    glm::uvec3 dims;
    std::vector<VoxelRun> restored; // filled in an inverse: the cells the original resize cut off
};

using Command = std::variant<CreateEntity, DestroyEntity, SetComponent, RemoveComponent, SetVoxels, ResizeModel>;

struct ApplyResult {
    bool ok = false;
    std::string error; // set when !ok; the World is then unchanged
    Command inverse;   // set when ok
};

} // namespace vx
