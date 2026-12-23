# 0032: Voxels without a size, and loose voxels (changes design v2 4.1, 4.3, 5.1)

**Decision.** The world is one grid. Voxels are drawn anywhere in it and are *loose* until they are grouped. A
group is an entity with voxels of its own, with other entities below it, or both. The voxels of a group have no
size: they are sparse chunks of 32³ cells, and only chunks that contain something exist.

**Why.** Models used to be boxes with a fixed size. One had to exist, be selected and be large enough before
anything could be drawn. In use that was in the way at every step: nobody knows the size of a thing before
drawing it.

**Consequences**

- The loose voxels are an entity and a model with fixed ids (`kLooseVoxels`, `kLooseModel`). Both always exist.
  They can only be hidden; commands that would move, delete or copy them are rejected.
- `ResizeModel` and the pivot are gone. Cell (0, 0, 0) of a group is at its position. Cells reach 2048 in every
  direction from there.
- Groups lie over each other and over loose voxels without changing them. Where several have a voxel in the same
  cell, one is seen: the open group, then the others in the order of their ids, then the loose voxels.
- Groups can still share their voxels (*linked* copies). There is no list of models any more, so every command
  sequence of the editor makes sure that some entity shows each model.
- Hiding an entity hides everything below it. `propagateTransforms` derives this as the tag `Hidden`.
- Projects have version 2. In projects of version 1, every model becomes a group where it was, and models that
  no entity used go into a hidden group called "Unused models". Version 0.2 cannot open version 2.
