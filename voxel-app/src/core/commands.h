#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

#include <glm/glm.hpp>

#include "core/components.h"
#include "core/gpu_shared.h"
#include "core/uuid.h"
#include "core/voxel_model.h"

// Commands (design §5.4): the only intent-driven write path into the World.
// Every command computes its inverse when applied, keyed by Uuid, so the
// inverse stays valid after an entity is deleted and recreated.
namespace vx {

struct CreateEntity {
    Uuid id;
    std::vector<AnyComponent> components;  // a Name is added if missing
};
struct DestroyEntity {  // inverse = CreateEntity with a full snapshot
    Uuid id;
};
struct SetComponent {  // adds or replaces; inverse = old value or RemoveComponent
    Uuid id;
    AnyComponent value;
};
struct RemoveComponent {  // inverse = SetComponent with the old value
    Uuid id;
    std::size_t type;  // AnyComponent alternative index
};
struct SetVoxels {  // inverse = previous values; material kAir erases
    Uuid model;
    std::vector<VoxelEdit> edits;
};
struct ResizeModel {  // inverse restores the old dims and the removed cubes
    Uuid model;
    glm::uvec3 dims{0};
    std::vector<VoxelEdit> restore;  // applied after the resize (used by inverses)
};
// Not in the design's set: needed because materials are a per-model table
// rather than a fixed 16-entry palette (ADR-0025). index == count appends;
// `erase` removes the last material (only when no cube uses it).
struct SetMaterial {
    Uuid model;
    uint32_t index = 0;
    gpu::Material value{};
    bool erase = false;
};

using Command = std::variant<CreateEntity, DestroyEntity, SetComponent, RemoveComponent,
                             SetVoxels, ResizeModel, SetMaterial>;

struct ApplyResult {
    bool ok = false;
    std::string error;
    Command inverse;
};

// Index of component type T in AnyComponent (for RemoveComponent::type).
template <class T, std::size_t I = 0>
consteval std::size_t componentIndex() {
    if constexpr (std::is_same_v<T, std::variant_alternative_t<I, AnyComponent>>) {
        return I;
    } else {
        return componentIndex<T, I + 1>();
    }
}

}  // namespace vx
