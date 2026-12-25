# 0043: Images positioned by voxel coordinates, with six references per material (design v3 6.2)

**Decision.** A material can have an image for each of the six sides of a voxel. Where the image is on a voxel follows
from the coordinates of the voxel and one number per material: how many voxels one repetition covers. Images are assets
with files in the folder `textures` of the project.

**Why.** Voxels have no coordinates for images, and nobody wants to set them. This way a wall fits together over any number
of voxels, and an image turns along with its group.

**Consequences**

- Loose voxels use the coordinates of the world. A group remembers where it was made (`GroupDefinition::imageOffset`), so
  grouping a wall does not move the image on it.
- The layout, *Same on all sides*, *Top, sides and bottom* or *Six sides*, only decides which of the six references count.
- Images are read by index from an array of all images (`descriptorIndexing`, part of Vulkan 1.2).
- The size of a pixel on the screen follows from the distance and the angle of the ray, which chooses the level of detail.
  This avoids flicker at a distance.
- An image multiplies the colour of the material, and also its emission. Its transparency is ignored.
