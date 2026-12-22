// Built-in scenes. v1 has no scene files (persistence is v2), so these are generated.
#pragma once

#include "app/options.h"
#include "core/world.h"

namespace vx::app {

// Fills an empty World. Entities are created through commands like everything else.
void buildScene(World& world, SceneKind kind);

} // namespace vx::app
