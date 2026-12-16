#pragma once
#include "core/components.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace vx {

struct VoxelEdit       { uint16_t x = 0, y = 0, z = 0; uint8_t material = 0; };
struct CreateEntity    { Uuid id; std::vector<AnyComponent> components; };
struct DestroyEntity   { Uuid id; };
struct SetComponent    { Uuid id; AnyComponent value; };
struct RemoveComponent { Uuid id; std::size_t type = 0; }; // AnyComponent variant index
struct SetVoxels       { Uuid model; std::vector<VoxelEdit> edits; };
struct ResizeModel     { Uuid model; glm::uvec3 dims{0}; };

using Command = std::variant<
    CreateEntity, DestroyEntity, SetComponent,
    RemoveComponent, SetVoxels, ResizeModel
>;

struct ApplyResult {
    bool        ok = false;
    std::string error;
    Command     inverse;
};

struct EntityDestroyedEvent { Uuid id; };

} // namespace vx