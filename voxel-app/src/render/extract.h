#pragma once
#include "render/scene_view.h"

namespace vx {
class World;
}

namespace vx::render {

// Phase 7: reads the World (const) and returns plain data for the renderer.
// Requires WorldTransform to be up to date (phase 6). Disabled entities are skipped.
SceneView extract(const World& world);

}  // namespace vx::render
