# 0041: Scripts change the play world directly (design v3 4.5)

**Decision.** Scripts and the Inspector during play change components, voxels and materials of the play world without
commands and without undo. This replaces section 8.2 of [design.md](../design.md).

**Why.** Stop discards everything ([0038](0038-play-copy.md)), so there is nothing to undo. Commands would cost time in
every frame and store what nobody needs.

**Consequences**

- Every value is checked where a script sets it, with the same limits as in the Inspector.
- Changes of voxels are collected and applied before anything reads them: a ray, or the next step of the simulation. For
  the script they are visible at once.
- Removed objects disappear when all scripts of the frame have run. New ones start in the next frame.
- When scripts are used for tools of the editor later, their changes have to become commands. The functions of the API do
  not assume that a game is running, but this part is still to do.
