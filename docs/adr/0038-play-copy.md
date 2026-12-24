# 0038: Play mode runs on a copy with shared chunks (design v3 3.1)

**Decision.** Pressing Play makes a second `World`, the play world. Scripts, characters, water and the Inspector change
only that one, and Stop throws it away. Both worlds share the chunks of their voxels until one of them changes a chunk;
then it gets a chunk of its own.

**Why.** Nothing has to be restored, so nothing can be forgotten. Undo history, selection and the mark for unsaved
changes cannot be touched by a script, because no script ever sees the edited world.

**Consequences**

- Play starts in a few milliseconds, however many voxels there are ([measurements](../perf.md)).
- `VoxelVolume` holds its chunks as shared pointers to constant data. Whoever writes makes a copy first.
- The renderer recognizes shared chunks by their address, so at Play and Stop it uploads nothing that it has already.
- A group that a script changes gets contents of its own, `World::ownDefinition`. Linked copies are not affected.
- Saving, recovery copies, imports and project settings always mean the edited world. Those that change it are switched
  off during play, because the user would not see the result.
