# 0034: Group definitions; linked copies share a definition (design v2.5 3.3, 5, 6.3)

**Decision.** The contents of a group are an asset, the *definition*: a volume, and a list of lights, cameras and
inner groups. A group in the scene is an entity with a `Transform` and a `GroupRef` to a definition. Linked copies are
entities with the same `GroupRef`.

**Why.** Copies share everything without a separate prefab system. The scene has the same shape as a definition, so
the same commands work on both: they name an *owner*, which is the scene or a definition.

**Consequences**

- `expandGroups` makes entities for what is inside each copy, in the "derived" phase of the frame. They are never
  saved, and commands cannot name them. Their ids are computed from the copy and the entry in the definition, so a
  selection survives when a definition changes.
- `Hierarchy` is gone: things are nested only through groups. Groups stand on whole voxels and do not turn or scale
  what is in them.
- Entities have an order, that of the Scene panel. Where several groups have a voxel in the same cell, the later one is
  seen; loose voxels come last. The open group with everything in it comes first, but only in the editor. `MoveEntity`
  changes the order.
- A new group is put where the picture stays the same, if there is such a place. There is none if something else is
  between the parts that are grouped. Then as little as possible changes.
- Where grouping brings two voxels into one cell, the one that was seen is kept.
- A definition is in the World only while a group uses it or `SaveBlueprint` has marked it as a blueprint. When the last
  use goes, `UndoStack` moves it into the undo step: compressed, and counted by the memory limit of the history.
  Undoing the step brings it back.
- A definition cannot contain itself. `World` rejects this at any depth, and the editor explains it.
- The active camera and the scene settings have to be in the scene itself, because there is only one of each.
