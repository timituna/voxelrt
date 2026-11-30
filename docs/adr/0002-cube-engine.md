# ADR 0002 — Cube engine: unit cubes, occupancy grid, one material model

* Status: proposed
* Date: 2026-11-30

## Context

The demo renderer (`src/render/`) stores the world as a dense byte grid where each
cell's value is its color index (1..7). That couples a cube's identity and
appearance to the number written in the grid, caps the world at 8 colors, and is
uploaded to the GPU once with no way to change it at runtime. The engine (game
objects, physics, a C++ API for users) needs cubes that are first-class objects.

## Decision

A new module, `src/engine/` with public headers in `include/vxe/`, built next to
the existing renderer without changing it:

1. **The unit cube is the only building block.** `vxe::Cube` holds its own integer
   position and a `MaterialId`. Everything larger is built from these.
2. **The grid only answers "is there a cube here?"** — one bit per cell. It is an
   acceleration structure for rays, not the source of truth.
3. **Position → cube lookup is a hash table** (open addressing), used only after a
   ray hits an occupied cell. Built on the host, copied to the GPU as flat arrays.
4. **One material model with parameters** (`vxe::Material`): base color,
   metallic, roughness, specular, emission. Matte, plastic, metal, mirror and
   glowing looks are parameter values, not types. `opacity` makes a material
   see-through; neighbouring cubes with the same transparent material form one
   volume (the ray skips the cubes inside it, so no inner faces show), and light
   passing through is tinted by the base color — water and glass are just values.
   Materials live in a table on the `World`; a cube references one instance,
   which it may share or own alone.
5. **CUDA ray tracing**, with the traversal and shading in one header
   (`engine/cube_trace.h`) compiled for both the CUDA and the CPU renderer. The CPU
   renderer is the reference used by tests and CI.
6. Renderers re-upload the world when `World::version()` changes, so the world can
   be edited while the engine runs.

## Consequences

* Selected with `--world cube` or `--world house`; the original demo stays the
  default until the team agrees to switch.
* Empty space is still traversed cell by cell. Fine for a 128³ world; larger
  worlds need a coarser level (bricks/chunks) on top of the bit grid.
* Rough opaque surfaces average 8 reflection rays spread over a cone that widens
  with roughness. The pattern is fixed per pixel, so there is no flicker, at the
  cost of a fine grain on brushed metal. Progressive accumulation can replace it
  later behind the same material parameters.
* Transparent surfaces reflect only the environment (not other cubes) and do not
  bend light (no refraction yet); light is tinted once per volume, not by depth.
* `removeCube` swaps the last cube into the freed slot, so cube ids are not stable
  across removals yet; physics will need stable handles.
