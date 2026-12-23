# 0026: Materials are shared assets referenced through palettes

**The palettes are replaced by [0035](0035-material-numbers.md).** Materials are still shared assets.

**Decision.** A voxel is one byte: a slot in the palette of its model. A slot holds the `Uuid` of a
`MaterialAsset`, which belongs to the project. Slot 0 is air. *Default* always exists; empty or broken
references show it.

**Why.** Parameters in every voxel would take gigabytes for one 512³ model. Parameters in every palette
would have to be edited once per model. With shared assets, "Steel" is changed in one place.

**Consequences**

- Two steps on the GPU: slot, then material index, then material. Editing a material uploads 32 bytes.
- "Make unique" is a new material plus one changed slot, for the whole model or for one voxel.
- 255 materials per model and 1024 per project. A full palette is refused with an offer to remove unused
  slots; nothing is replaced silently.
- Deleting a material that is in use asks first, then moves its slots to Default in the same undo step.
