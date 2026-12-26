# 0053: Beams are calculated for each pixel, and only their shadows come from a grid

**Decision.** For every pixel, it is calculated where the view ray enters and leaves the light of each main light. What stands in the way
of the light comes from a grid of cells in front of the camera, 160 × 90 × 64 with the default. A part of the cells is updated in each frame.

**Why.** A grid alone gives beams with soft, blocky edges that trail behind a lamp that turns. Rays for every pixel and light cost more
than the whole path tracer.

**Consequences**

- The beam of a lamp that turns has a clean edge in every frame. A test measures that nothing trails.
- Shadows inside of a beam are as rough as the grid. Its size is a setting, and Fast mode uses the coarse one.
- A cell stores how much of each light gets through, in 32 steps, not only yes or no. With that, neighbouring cells blend.
- How much haze is on the way to somewhere has an exact formula, also for ground fog, because its density only depends on the height.
- Capture needs no grid. It traces rays for each sample.
- In mirrors and behind glass, haze takes light away, but beams are not shown.
