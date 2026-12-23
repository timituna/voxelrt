// The commands behind actions that several panels offer. Nothing here draws or keeps state.
#pragma once

#include "core/cell_set.h"
#include "core/raycast.h"
#include "core/world.h"

#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vx::editor {

struct Plan { // what an action would do
    std::vector<Command> commands;
    Uuid created;        // the new entity or material, if there is one
    std::string problem; // non-empty: it is not possible, and this is why
};

std::string quoted(const std::string& name);

// ---- entities -----------------------------------------------------------------------------------
// An entity with voxels, or with others that have some, is a group (ADR-0032).
bool holdsActiveCamera(const World& world, Uuid entity); // it or one of its descendants
bool isBelow(const World& world, Uuid entity, Uuid ancestor); // also true for the ancestor itself
Uuid parentOf(const World& world, Uuid entity);
std::vector<Command> deleteEntity(const World& world, Uuid entity); // with its descendants
// With its descendants, below the same parent. Linked: the copies share their voxels with the originals.
// Otherwise nothing that is done to one of them changes the other. Groups are placed next to the original.
Plan duplicateEntity(const World& world, Uuid entity, bool linked);
uint32_t nextOrder(const World& world, Uuid parent);       // after the last child
std::string unusedEntityName(const World& world, const std::string& wanted);

// A pose in front of the active camera, so that new things appear in view.
Transform inFrontOfCamera(const World& world, float distance);

// Groups snap to whole voxels, and with them everything that has one below it (design v2 6.5).
bool snapsToVoxels(const World& world, Uuid entity);
// The entity's own Transform after moving it to this place in the world.
Transform movedTo(const World& world, Uuid entity, glm::vec3 worldPosition);

// ---- voxels in the world --------------------------------------------------------------------------
// All of these use the cells of the world. An entity's own cells are `origin` lower.
struct PlacedVoxels {
    Uuid entity, model;
    const VoxelModel* voxels = nullptr;
    glm::ivec3 origin{0};
    CellBox box; // of everything solid; empty if there is nothing
};
std::optional<PlacedVoxels> placedVoxels(const World& world, Uuid entity); // also hidden ones
// Everything that is shown, in the order of the renderer: where several have a voxel in the same cell, the
// first one is seen. `front` comes first, the loose voxels last.
std::vector<PlacedVoxels> visibleVoxels(const World& world, Uuid front);
std::optional<CellBox> boundsOf(const World& world, Uuid entity); // with everything below it
std::optional<CellBox> boundsOfScene(const World& world);

struct SceneHit {
    Uuid entity;
    glm::ivec3 cell{0}, normal{0};
    float distance = 0.0f;
};
std::optional<SceneHit> raycast(std::span<const PlacedVoxels> voxels, const Ray& ray);
const PlacedVoxels* seenAt(std::span<const PlacedVoxels> voxels, glm::ivec3 cell); // nullptr: nothing is there

// Collects changes to the voxels of any number of entities. Creates what is missing on the way: palette
// slots, and the voxel model of a group that had no voxels so far.
class VoxelChanges {
public:
    explicit VoxelChanges(const World& world) : world_(world) {}

    // `length` cells along +x. False if that is not possible; problem() then says why.
    bool set(Uuid entity, glm::ivec3 cell, Uuid material, int length = 1);
    bool erase(Uuid entity, glm::ivec3 cell, int length = 1);

    bool empty() const { return edits_.empty(); }
    const std::string& problem() const { return problem_; }
    std::vector<Command> take();

private:
    struct Target {
        glm::ivec3 origin{0};
        Uuid model;
    };
    struct Palette {
        std::map<Uuid, uint8_t> slots; // by material
        std::array<bool, gpu::kPaletteSize> taken{};
    };
    Target* targetFor(Uuid entity);
    bool add(const Target& target, glm::ivec3 cell, uint8_t slot, int length);

    const World& world_;
    std::map<Uuid, Target> targets_;       // by entity; linked copies share the rest
    std::map<Uuid, Palette> palettes_;     // by model
    std::vector<Command> before_;          // what has to exist first
    std::map<Uuid, SetVoxels> edits_;      // by model
    std::string problem_;
};

// ---- groups -------------------------------------------------------------------------------------
struct VoxelSelection { // some voxels of one entity
    Uuid entity;
    CellSet cells;         // of the entity
    uint64_t revision = 0; // changes with the cells
};

// What a click on a voxel of `hit` selects while `open` is open: the outermost group that contains it.
// Null: that is not in the open group at all.
Uuid groupToSelect(const World& world, Uuid hit, Uuid open);

Plan groupVoxels(const World& world, const VoxelSelection& selection, bool keepOriginals = false); // into a new group
Plan moveVoxels(const World& world, const VoxelSelection& selection, Uuid to);           // into another group or kLooseVoxels
Plan shiftVoxels(const World& world, const VoxelSelection& selection, glm::ivec3 offset); // they replace what is there
Plan paintVoxels(const World& world, const VoxelSelection& selection, Uuid material);
Plan eraseVoxels(const World& world, const VoxelSelection& selection);
// Gives the voxels to the group above, or to the loose voxels, and moves the groups inside it one level up.
Plan ungroup(const World& world, Uuid entity);

std::size_t linkedCopies(const World& world, Uuid entity); // others that share its voxels
Plan makeIndependent(const World& world, Uuid entity);     // gives it voxels of its own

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

// ---- materials ----------------------------------------------------------------------------------
std::string unusedMaterialName(const World& world, const std::string& wanted);
Plan duplicateMaterial(const World& world, Uuid material);
std::vector<Command> deleteMaterial(const World& world, Uuid material); // palettes switch to Default
// A copy of the material, for all voxels of an entity or for the selected ones that have it (design v2 4.2).
Plan makeMaterialUnique(const World& world, Uuid entity, Uuid material);
Plan makeMaterialUnique(const World& world, const VoxelSelection& selection, Uuid material);

} // namespace vx::editor
