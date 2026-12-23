# 0033: Selecting voxels, grouping, and open groups (changes design v2 6.4, 6.5)

**Decision.** Tools act on what is under the mouse, without selecting anything first. Voxels are selected with a
box or by material, and `Ctrl+G` makes a group of them. New voxels are loose, unless a group is *open*: then they
belong to it, and only its voxels can be selected and changed.

**Why.** Drawing comes first and structure later. Opening a group is known from drawing programs, and it answers
two questions with one state: what does a new voxel belong to, and which voxels are safe.

**Consequences**

- A click selects the outermost group. A double-click opens it, one level at a time.
- *Box select* selects what stands on the area that was dragged. That is what people point at: they drag on the
  ground around a thing. If nothing stands there, it takes the surface itself. `Shift` sets the layers by hand.
- Selected voxels are a set of bits per chunk (`CellSet`). The renderer reads the same bits to draw them in
  orange, so the selection is shown where it really is, also behind glass and in the shade.
- Selected voxels move when the mouse button is released. Before that, only a box moves. Moving them step by step
  would replace everything on the way.
- *Duplicate* copies the voxels, *Duplicate linked* shares them. The choice is made when copying because that is
  when people know which one they want.
- Palette slots are not visible any more. A slot without voxels is used again when a new material needs one, so
  the limit of 255 materials per group is only met by groups that really have that many.
- A box can have at most 512 voxels per side and 16 million voxels, so that a slip of the mouse does not fill the
  memory.
