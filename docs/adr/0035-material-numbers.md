# 0035: Project-wide material numbers replace palettes (changes ADR-0026, design v2.5 6.2)

**Decision.** Each voxel stores a number of two bytes that means the same material everywhere in the project. 0 is air
and 1 is the Default material.

**Why.** With palettes, each move of voxels between groups had to translate them, and could fail because the target had
no slot left.

**Consequences**

- Grouping and ungrouping copy the numbers as they are.
- *Make unique* creates a material and changes voxels: one, the selected ones, or all that are directly in a group.
- Cells need twice the memory. On the software renderer, a landscape is traced as fast as before, and many small groups
  up to a fifth slower: see [perf.md](../perf.md).
- A project can have 4096 materials. The number of a deleted one is not used again until the project is reopened, so
  undo always finds the right one.
- A material can be deleted when no voxel has it. The editor first gives its voxels the Default material, in the same
  undo step.
