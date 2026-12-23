# 0033: Sparse chunked volumes replace fixed-size models (design v2.5 6.1)

**Decision.** Voxels are stored in volumes: chunks of 32³ cells with signed coordinates. Only chunks that contain
something exist. A chunk whose cells are all the same is stored as one number. The loose voxels are one volume, and
the contents of every group are another.

**Why.** Nothing has a size that must be known before drawing, and a volume can grow in every direction. Large solid
bodies, such as the ground, cost almost nothing.

**Consequences**

- The world has 8192 × 8192 × 2048 voxels around the origin. The editor shows its end when the camera is near.
  Groups can stand anywhere in there, so the cells of a volume can be twice as far from its position.
- One command changes voxels: `EditVolume` replaces whole chunks, compressed. Undo stores what they contained before,
  so undoing a fill of millions of voxels takes no longer than doing it.
- A command contains the result, not the intention. Therefore two edits of the same chunk cannot be made from the
  same state of the world: the editor makes the second one in the next frame.
- The chunks are kept in a sorted map. Files and tests get the same order every time.
