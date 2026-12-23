// The commands behind actions that several panels offer. Nothing here draws or keeps state.
#pragma once

#include "core/world.h"

#include <optional>
#include <string>
#include <vector>

namespace vx::editor {

struct Creation {
    Uuid id; // of the new entity or asset
    std::vector<Command> commands;
};

std::string quoted(const std::string& name);

// ---- entities -----------------------------------------------------------------------------------
bool holdsActiveCamera(const World& world, Uuid entity); // it or one of its descendants
std::vector<Command> deleteEntity(const World& world, Uuid entity); // with its descendants
Creation duplicateEntity(const World& world, Uuid entity); // with its descendants, in the same place
uint32_t nextOrder(const World& world, Uuid parent);       // after the last child

// A pose in front of the active camera, so that new things appear in view.
Transform inFrontOfCamera(const World& world, float distance);
// For a new model: on the surface in the middle of the view, or in front of the camera if there is none.
Transform onSurfaceInView(const World& world);

// Models snap to whole voxels, and with them everything that has a model below it (design v2 6.5).
bool snapsToVoxels(const World& world, Uuid entity);
// The entity's own Transform after moving it to this place in the world.
Transform movedTo(const World& world, Uuid entity, glm::vec3 worldPosition);

// Where the corner of cell (0, 0, 0) of an entity's model is, if it has one that can be edited.
struct PlacedModel {
    Uuid id;
    const VoxelModel* model;
    glm::vec3 origin;
};
std::optional<PlacedModel> placedModel(const World& world, Uuid entity);

struct Box {
    glm::vec3 lo{0.0f}, hi{0.0f};
};
std::optional<Box> voxelBounds(const World& world); // of everything that is shown

// ---- the sun ------------------------------------------------------------------------------------
// It has a direction and no position. Where it stands in the sky, in degrees: `direction` clockwise from -z
// as seen from above, `height` above the horizon.
struct SunAngles {
    float direction = 0.0f, height = 0.0f;
};
SunAngles sunAngles(glm::vec3 towardsSun);
glm::vec3 towardsSun(SunAngles angles);
glm::quat sunRotation(SunAngles angles); // in the world; never tilted sideways
Transform sunTurnedTo(const World& world, Uuid sun, SunAngles angles);

// ---- models -------------------------------------------------------------------------------------
std::string unusedModelName(const World& world, const std::string& wanted);
std::string unusedMaterialName(const World& world, const std::string& wanted);
Creation duplicateModel(const World& world, Uuid model);
std::vector<Command> deleteModel(const World& world, Uuid model); // entities that use it lose it
Creation makeModelUnique(const World& world, Uuid entity); // gives the entity a copy of its model

// The model grows or shrinks at the sides given per axis: -1 = low, 0 = both, +1 = high.
ResizeModel resizeAt(Uuid model, glm::uvec3 from, glm::uvec3 to, glm::ivec3 sides);

// ---- materials ----------------------------------------------------------------------------------
Creation duplicateMaterial(const World& world, Uuid material);
std::vector<Command> deleteMaterial(const World& world, Uuid material); // palettes switch to Default

// The slot of the model with this material. Appends the command that assigns one if necessary; nullopt
// if the palette is full.
std::optional<uint8_t> slotFor(const World& world, Uuid model, Uuid material, std::vector<Command>& commands);
std::vector<Command> removeUnusedSlots(const World& world, Uuid model);

// Copies of a material for one model, or for one voxel (nullopt: the palette is full). Design v2 4.2.
Creation makeMaterialUnique(const World& world, Uuid model, Uuid material);
std::optional<Creation> makeMaterialUnique(const World& world, Uuid model, glm::ivec3 cell);

} // namespace vx::editor
