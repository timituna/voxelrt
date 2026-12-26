# 0050: Voxels that glow are lights, one for each brick

**Decision.** Each brick of 8³ voxels with visible ones that glow is an entry in the list of lights, next to the lamps. A ray
towards it goes to one of its voxels.

**Why.** Paths that go in random directions hardly ever meet a small lamp made of voxels. One light for each voxel would be far too
many, and one for each object would be too rough for a shape such as a neon sign.

**Consequences**

- Bricks belong to the chunk, so linked copies share them, and an edit makes only those of its own chunks again.
- Rays that bounce can meet the same voxels. Both ways are weighted by how likely each one was. The guess for that depends only on the
  distance, `d² / 128`: any guess gives the right result as long as both ways use it. A test compares both ways alone and together.
- Up to 60,000 bricks are in the list. What is left out is still found by rays that bounce, with more grain.
- Only materials with *Lights its surroundings* take part. It is off in older projects, where a lamp often stands beside them.
- Voxels under a glow image count with its mean colour.
