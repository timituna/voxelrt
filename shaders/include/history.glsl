// Light of earlier frames for a surface (design v4 7.1): it counts only if it came from the same face in the same plane.
// Before this file: `planeBefore`, the face and plane that a pixel of the last frame had, or kNone. See planeDistance().
// step_.values: the jitter of the last frame, and its size in pixels.
#ifndef VX_HISTORY_GLSL
#define VX_HISTORY_GLSL

struct Earlier {
    ivec2 corner;     // the first of four pixels
    vec4  weights;    // sum 1, or all 0: nothing is known
};
const ivec2 kCorners[4] = ivec2[](ivec2(0, 0), ivec2(1, 0), ivec2(0, 1), ivec2(1, 1));

// Views through water that moves change too quickly for more than a few frames.
float mostFrames(vec4 motion) {
    return float(motion.w > 0.0 && (frame.options & kShowRipples) != 0u ? min(frame.historyFrames, 4u) : frame.historyFrames);
}

// `uv`: where it was in the picture of the last frame. `apart`: how far the planes may be from each other.
Earlier findEarlier(uvec2 plane, vec2 uv, int apart) {
    Earlier earlier = Earlier(ivec2(0), vec4(0.0));
    if (frame.historyFrames == 0u || (step_.flags & kForgetHistory) != 0u || any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return earlier;
    const vec2 size = step_.values.zw, place = uv * size - step_.values.xy - 0.5, corner = floor(place), f = place - corner;
    earlier.corner = ivec2(corner);
    const vec4 between = vec4((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);
    float sum = 0.0;
    for (int i = 0; i < 4; ++i) {
        const ivec2 pixel = earlier.corner + kCorners[i];
        if (any(lessThan(pixel, ivec2(0))) || any(greaterThanEqual(pixel, ivec2(size)))) continue;
        const uvec2 other = planeBefore(pixel);
        if (other.x == kNone || planeDistance(plane, other) > apart) continue;
        earlier.weights[i] = max(between[i], 1e-3);
        sum += earlier.weights[i];
    }
    if (sum > 0.0) earlier.weights /= sum;
    return earlier;
}

#endif
