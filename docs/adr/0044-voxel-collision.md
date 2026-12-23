# 0044: Own voxel collision for characters, no physics library (design v3 7.2)

**Decision.** A character is an upright box. `src/play` moves it in steps of 1/60 second and compares it with voxels
directly. This replaces Jolt and the steps of 1/120 second from section 8.1 of [design.md](../design.md).

**Why.** Nothing in this version falls or tumbles. A physics library would need a shape for every group and a new one after
every change, and would handle steps of one voxel badly.

**Consequences**

- Loose voxels and groups that are not turned are compared cell by cell. For turned groups, the box is turned into the
  coordinates of the group, and everything that it covers there counts.
- A step moves at most half a voxel at a time, so nothing is jumped over, however fast it is.
- Steps are climbed when there is enough space above them. The picture shows a short rise and no jump.
- If something is pushed into a character and there is no way out, it passes through. A character is never crushed or
  thrown away.
- If physics comes later, this can stay: most games move characters separately, too.
