# 0042: Water as a height map calculated on the CPU (design v3 8.2)

**Decision.** Water is an object with a size, a material and up to four waves. In every frame, the CPU calculates one
height per column of voxels, in whole voxels, and sends it to the GPU. The shader follows rays through these columns with
the same steps as through voxels.

**Why.** The waves are blocky like everything else. There is one calculation, so what a character feels, what
`water.height` says and what the picture shows are always the same. Real voxels would have to be rewritten in every frame.

**Consequences**

- Voxels are always in front of water. It needs no shape of its own at a shore, and fills hollow things below its surface.
- An area of 1024 × 1024 voxels takes about 1.6 ms of one core, and a wave that passes costs nothing extra on the GPU. The
  largest area is 2048 × 2048.
- Waves of water next to each other fit together, because their phase follows from the position in the world.
- Where the surface reaches a column that has a solid neighbour, there is a contact. Scripts and particles get at most 256 of
  them per frame and water, evenly chosen.
- Ray and columns meet in exactly the same places as voxels do, so still water looks like a block of the same material.
  A test compares them pixel by pixel.
- Water comes first in the tree over the volumes (since 0.5.2): where a ray leaves it limits the search for everything else.
