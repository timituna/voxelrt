# 0036: Chunk pool and BVH (replaces ADR-0028, design v2.5 7)

**Decision.** All chunks are in one storage buffer with slots of 64 KiB. Each volume has a table that says for every
chunk: empty, a single material, or stored in slot *n*. The table has two levels: a directory of the regions of 8³
chunks in the volume's bounds, and a page for each region that has something in it. A bounding volume hierarchy over the visible
groups is built on the CPU whenever something moves. Rays walk through it, then through regions, chunks, bricks of 8³ and cells.

**Why.** Volumes without a size do not fit into images, which have one. The earlier arrays of 32 images also limited a
scene to 32 visible models.

Until version 0.4.0, the table had one level, with an entry for every chunk in the bounds. Two voxels in opposite corners
of the world made it 16 MB large, and every edit built and uploaded all of it.

**Difference from design v2.5 7.1.** The pool is a *buffer* and not a set of 3D images. It grows in steps of any size
instead of 256 MiB pages, needs no indexing of an array of images, and on the software renderer it was faster than
images. A GPU may cache images better, but on the RTX 4080 the village takes 3.82 ms, a ninth of what is allowed. Only
`renderer.cpp` and `dda.glsl` know the difference.

**Consequences**

- Rays walk through cells of the world, whatever the volume. That is what gives surfaces of different groups in one
  place exactly the same distance, so that the order of the groups decides. The matrices of an instance are there for
  later versions that turn groups.
- Up to 4096 groups are drawn, the nearest ones. Linked copies share slots and tables.
- The pool doubles when it is full. When the device allows no more, the editor refuses the edit and says so.
- A volume can be drawn dimmed, highlighted, or in front of all others in the same place. The selected voxels are such
  a volume, and floating ones simply have another position. Nothing of this appears in headless images.
- Edits are written with the frame that shows them. More than 8 MiB at once waits for the GPU instead: a short pause,
  but never a picture that is half old and half new.
- Since 0.5.1, the GPU also knows which box of a brick is filled (256 bytes per chunk), and rays cross the rest of the
  brick at once. Before, a ray close above flat ground went cell by cell, and ran out of steps before it came to a wall
  far away.
- Faces are crossed in the order of their distances, and those at the same distance as z, y, x. Where a ray goes never
  depends on a rounded place. So the image does not depend on how the voxels are divided into chunks and bricks, and no
  ray gets between two voxels that touch at an edge.
- A chunk that is not all one material takes 64 KiB, however little is in it. See the
  [notes](../v3-notes.md#known-limits).
- Needs 8 storage buffers in one shader stage. Every desktop GPU with Vulkan 1.3 has them.
- **Since 0.7.0**, empty blocks also know how far the space around them is empty ([ADR-0057](0057-empty-distances.md)), and the tree over
  the groups is built better and walked from near to far ([ADR-0054](0054-ray-tracing-hardware.md)).
