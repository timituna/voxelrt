#pragma once
#include <string>

#include "core/world.h"

// Built-in scenes. They create the model asset directly (like loading a file
// would) and every entity through Commands. Ids are derived from names, so
// every run produces the same world.
namespace vx::app {

// Ground of mixed greens over dirt, a house with one wall and one roof color,
// a brushed-metal sphere, a pool of semi-transparent water between them;
// sky from blue at the horizon to black overhead.
void buildHouseScene(World& world);

// One unit cube in empty space.
void buildCubeScene(World& world);

// Returns false for an unknown name.
bool buildScene(const std::string& name, World& world);

}  // namespace vx::app
