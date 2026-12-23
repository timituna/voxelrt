# 0032: Free drawing in the world, with groups made afterwards (design v2.5 1 to 4)

**Decision.** The world is one grid of voxels. They are drawn anywhere in it and are *loose* until they are
grouped. Everything is edited on one *level*: the scene itself, or the group that is open. What is in a closed group
is protected.

**Why.** Before this, a model had to exist, be selected and be large enough before anything could be drawn. In use
that was in the way at every step, because nobody knows the size of a thing before drawing it. Opening a group is
known from drawing programs, and one state answers two questions: what does a new voxel belong to, and which voxels
are safe?

**Consequences**

- New voxels belong to the open group, or to none. *Place* and *Box fill* only fill cells that look empty. *Erase*
  and *Paint* only change voxels of the level, and say which group something belongs to when they cannot.
- While a group is open, loose voxels are out of reach, just like other groups.
- Only what is directly on the level can be selected: voxels, groups, lights and cameras, also together. Double-click
  goes one level down, `Esc` one level up.
- The four box tools (fill, erase and select) share one gesture: drag a rectangle on a surface, move the mouse to set
  the depth, click. Nothing happens before the click.
- Selected voxels *float* while they are moved: they are taken out of the world and are drawn as a volume of their own
  (ADR-0036). When they are deselected, they replace what is in their cells. From lifting them to putting them down is
  one undo step. Anything that depends on where they are, such as saving, another tool or grouping, puts them down
  first; an automatic copy contains them without that.
- Undo while they float brings them back to where they were.
- Opening, closing and selecting are not undo steps.
