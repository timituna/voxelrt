// The commands behind actions that several panels offer. Nothing here draws or keeps state.
#pragma once

#include "core/cell_set.h"
#include "core/raycast.h"
#include "core/systems.h"
#include "core/world.h"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vx::editor {

std::string quoted(const std::string& name);

// ---- levels (design v2.5 3) -----------------------------------------------------------------------
// Everything is edited on one level: the scene itself, or the open group. What is in a closed group belongs to
// another level and is out of reach.
struct Level {
    Uuid group;           // the open group; null = the scene
    Uuid owner;           // for commands: its definition; null = the scene
    glm::ivec3 origin{0}; // where its cell (0, 0, 0) is in the world
    const VoxelVolume* voxels = nullptr; // its own ones; valid until the World changes
    glm::ivec3 imageOffset{0};           // see GroupDefinition

    Uuid voxelEntity() const { return group.isNull() ? kLooseVoxels : group; }
};
std::optional<Level> levelOf(const World& world, Uuid group); // nullopt: there is no such group, or see whyClosed()
std::string whyClosed(const World& world, Uuid group);        // why nothing in it can be changed; empty: it can
std::vector<Uuid> membersOf(const World& world, const Level& level); // the entities directly on it, in order
Uuid memberId(const Level& level, Uuid record); // the entity that shows a record of the level's owner
// The same material with another layout: sides that get a field of their own begin with the image they show now.
MaterialAsset withLayout(MaterialAsset material, TextureLayout layout);
Uuid groupAround(const World& world, Uuid entity); // null: it is in the scene itself
// The member of the level that is or contains this entity. Null: it is on no lower level.
Uuid memberWith(const World& world, const Level& level, Uuid entity);

// What is selected; all of it is on one level.
struct Selection {
    CellSet cells;              // of the level's own voxels, in its own coordinates
    std::vector<Uuid> entities; // members of the level, in no particular order

    bool empty() const { return cells.empty() && entities.empty(); }
    bool contains(Uuid entity) const;
    bool operator==(const Selection&) const = default;
};

struct Plan { // what an action would do
    std::vector<Command> commands;
    std::string problem;     // non-empty: it is not possible, and this is why
    Selection result;        // what should be selected afterwards
    MaterialNumber material = kAir; // the new one, if there is one
};

// ---- voxels in the world --------------------------------------------------------------------------
struct VisibleVolume : PlacedVolume {
    CellBox box; // in the world, of everything solid
};
std::vector<VisibleVolume> visibleVolumes(const World& world, Uuid openGroup); // lowest priority first; without empty ones

struct SceneHit {
    Uuid entity;
    glm::ivec3 cell{0}, normal{0}; // of the world
    float distance = 0.0f;
};
std::optional<SceneHit> raycast(std::span<const VisibleVolume> volumes, const Ray& ray);
const VisibleVolume* seenAt(std::span<const VisibleVolume> volumes, glm::ivec3 cell); // nullptr: nothing is there

std::optional<CellBox> boundsOf(const World& world, Uuid entity); // with everything in it, also what is hidden
std::optional<CellBox> boundsOf(const World& world, const Level& level, const Selection& selection); // in the world
std::optional<CellBox> boundsOfContents(const World& world, Uuid definition); // in its own coordinates, with inner groups
std::optional<CellBox> boundsOfScene(const World& world);
// What a box select finds: voxels of the level, and what is completely inside the box. Nothing that is hidden.
Selection selectionIn(const World& world, const Level& level, const CellBox& box);
// The part of this movement that keeps the box inside the world.
glm::ivec3 movementWithinWorld(const CellBox& box, glm::ivec3 movement);

EditVolume setCells(const World& world, Uuid owner, const CellSet& cells, MaterialNumber material);
// The contents of `cells`, as a volume that stands `offset` cells farther.
VoxelVolume copyOf(const VoxelVolume& volume, const CellSet& cells, glm::ivec3 offset = {});

// ---- entities ---------------------------------------------------------------------------------------
bool isGroup(const World& world, Uuid entity);
std::string unusedEntityName(const World& world, const std::string& wanted);
Transform inFrontOfCamera(const World& world, const Level& level, float distance); // so that new things appear in view
Plan addEntity(const World& world, const Level& level, const std::string& name, std::vector<AnyComponent> components);
Plan renameEntity(const World& world, Uuid entity, const std::string& name);
// To another place in the order or into another group (null = the scene), where they stay where they are in the
// world. `index` counts all entities that are there now.
Plan moveInTree(const World& world, std::span<const Uuid> entities, Uuid group, uint32_t index);

// ---- groups (design v2.5 5) -------------------------------------------------------------------------
Plan groupSelection(const World& world, const Level& level, const Selection& selection);
Plan addToGroup(const World& world, const Level& level, const Selection& selection, Uuid group);
Plan takeOut(const World& world, const Level& level, const Selection& selection); // of the open group, one level up
Plan ungroup(const World& world, const Level& level, std::span<const Uuid> groups);
Plan deleteSelection(const World& world, const Level& level, const Selection& selection);
// The selected entities only: copied voxels float first, see Editor. Linked: the copies share their contents with
// the originals. Otherwise nothing that is done to one of them changes the other.
Plan duplicateEntities(const World& world, const Level& level, const Selection& selection, bool linked);
glm::ivec3 besideIt(const World& world, const Level& level, const Selection& selection); // where its copy goes, relative to it

std::size_t linkedCopies(const World& world, Uuid definition); // everything in the scene that shows it
bool isShared(const World& world, Uuid group); // it, or a group in it, has the same contents as something outside of it
bool isAnyShared(const World& world, std::span<const Uuid> groups);
Plan makeIndependent(const World& world, std::span<const Uuid> groups);

// ---- blueprints (design v2.5 5.2) -------------------------------------------------------------------
struct Blueprint { // a definition with linked copies, or one that was saved
    Uuid id;
    std::string name;
    std::size_t uses = 0; // by the scene and by other definitions
    bool isSaved = false, isMissing = false;
};
std::vector<Blueprint> blueprints(const World& world); // by name
Plan placeBlueprint(const World& world, const Level& level, Uuid definition, glm::ivec3 position); // in the world
Plan deleteBlueprint(const World& world, Uuid definition, bool deleteCopies); // or make them independent

// ---- water (design v3 8.1) ------------------------------------------------------------------------------
Plan newWater(const World& world); // around the middle of the scene, a little above its lowest voxels; with a material that looks like water

// ---- components ---------------------------------------------------------------------------------------
// What a new one begins with. Often that can be seen from the scene: a character is as large as its group.
AnyComponent firstValue(const World& world, Entity entity, std::size_t type);

// ---- the sun ------------------------------------------------------------------------------------------
// It has a direction and no position. Where it stands in the sky, in degrees: `direction` clockwise from -z
// as seen from above, `height` above the horizon.
struct SunAngles {
    float direction = 0.0f, height = 0.0f;
};
SunAngles sunAngles(glm::vec3 towardsSun);
glm::vec3 towardsSun(SunAngles angles);
glm::quat sunRotation(SunAngles angles); // never tilted sideways

// ---- materials ----------------------------------------------------------------------------------------
std::string unusedMaterialName(const World& world, const std::string& wanted);
Plan newMaterial(const World& world);
Plan duplicateMaterial(const World& world, MaterialNumber material);
Plan deleteMaterial(const World& world, MaterialNumber material); // its voxels get the Default material
// A copy of the material for the voxels of a volume that have it, or only for these cells (design v2.5 6.2).
Plan makeMaterialUnique(const World& world, Uuid owner, MaterialNumber material, const CellSet* cells = nullptr);

} // namespace vx::editor
