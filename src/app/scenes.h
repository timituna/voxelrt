// Generated scenes: the built-in ones for development and tests, and what a new project starts with.
#pragma once

#include "app/options.h"
#include "core/world.h"

namespace vx::app {

// Fills an empty World. Entities are created through commands like everything else.
void buildScene(World& world, SceneKind kind);
void buildNewProject(World& world, float voxelSize);

} // namespace vx::app
