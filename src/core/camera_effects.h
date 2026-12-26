// Apart from the other components, so that the renderer can use it without the headers of the ECS.
#pragma once

namespace vx {

struct CameraEffects { // on cameras: what an eye or a lens adds to the picture
    // The picture is this many times brighter. If it is automatic, after everything else.
    float exposure = 1.0f;
    bool automaticExposure = false;
    float exposureSpeed = 1.0f;
    float lowestExposure = 0.25f, highestExposure = 4.0f; // of the automatic one, so that a night stays dark
    float glow = 0.0f;      // how much light spreads around what is bright, 0 to 1
    float glowSize = 0.6f;  // how far, 0 to 1
    float blur = 0.0f;      // of what is nearer or farther than the focus, 0 to 1
    float focusDistance = 0.0f; // in voxels. 0: what is in the middle of the picture is sharp
    bool operator==(const CameraEffects&) const = default;
};
// What a new camera gets. Those of old projects have no such component, and look as they always did.
inline constexpr CameraEffects kNewCameraEffects{.automaticExposure = true, .glow = 0.25f};

} // namespace vx
