# ADR 0025 — Occupancy grid + per-cube materials instead of palette cells

* Status: accepted (deviates from design v0.8 §5.2, §5.6, §5.7)
* Date: 2026-12-11

## Context

Design v0.8 stores a voxel model as one byte per cell holding a palette index
(0 = air, 1..15 = one of 16 materials). That ties a cube's appearance to the
number written in the grid and caps a model at 15 materials. We want the unit
cube to be the building block: a cube owns its position and its material, and
the grid answers only "is there a cube here?".

## Decision

`VoxelModel` (core/voxel_model.h) holds:

* `cubes`: the cubes, each `{position, MaterialId}`;
* `materials`: a material table of any length (`MaterialId` indexes it);
* derived from `cubes`, kept in sync by `applySetVoxels` / `resizeVoxelModel`:
  * `occupancy`: 1 bit per cell;
  * `brickCounts`: cubes per 8³ brick (the design's required coarse skip);
  * a position → cube hash table (open addressing, load ≤ 0.5).

On the GPU the same data goes into storage buffers: occupancy bits, brick
counters, table keys, and table values mapped to material ids. `trace.comp`
runs a two-level DDA (bricks, then cells) on occupancy and looks the material up
in the table only at a hit. `ModelInstance` carries buffer offsets instead of a
16-entry palette. `VoxelEdit::material` uses `kAir` (0xffffffff) to erase,
because material 0 is a real material. A new `SetMaterial` command edits the
table (replace, append, erase-last-if-unused) with an inverse like every other
command.

## Consequences

* No 15-material limit; any cube can have a material of its own, or many cubes
  can share one.
* Storage is smaller than the design's byte-per-cell (1 bit + ~8 bytes per
  existing cube); empty space costs 1 bit per cell.
* A hit costs one hash probe chain (short at load ≤ 0.5).
* Storage buffers instead of the design's `R8_UINT` 3D images. Revisit if DDA
  locality measures badly (design §12 lists 3D-image tiling as a mitigation).
* Positions pack into 10 bits per axis: a model is at most 1024³ cells.
* `.vxm` (v2) will store cubes + materials instead of palette cells.
