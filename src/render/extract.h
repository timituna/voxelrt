// Phase 7: the only place where rendering reads the ECS (design 4.1).
#pragma once

#include "render/scene_view.h"

namespace vx {
class World;
}

namespace vx::render {

// Not const: it takes the dirty-chunk list of the rendered model. Call after propagateTransforms.
SceneView extract(World& world, const ViewOptions& options = {});

} // namespace vx::render
