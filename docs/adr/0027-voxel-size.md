# 0027: One changeable voxel size per project; spatial data stored in voxels; no scale

**Decision.** Positions, ranges, camera distances and tint distances are stored in voxels. The project has one
number for the size of a voxel in metres. Models have neither a scale nor, for now, a rotation that is shown.

**Why.** All models share one grid, so they fit together. If positions were in metres, changing the voxel size
would mean rewriting and rounding every one of them.

**Consequences**

- Changing the size changes one number in one file. The image stays the same, byte for byte (tested), and undo
  is exact.
- The interface shows metres where they help. Code that needs metres, such as physics later, converts at its
  own border.
- Snapping to whole voxels is a rule of the editor, not of the format, so smooth motion stays possible.
- Finer voxels in the same shape would be resampling, which is a different feature.
