# 0034: One pool of chunks on the GPU, and a tree over the groups (replaces ADR-0028)

**Decision.** All voxels are in one storage buffer, divided into chunks of 32³ bytes. Each model has a table that
says where its chunks are. A bounding volume hierarchy over the visible groups is built on the CPU whenever a
group moves. Rays walk through it, then through the chunks, bricks of 8³ and cells of the groups they meet.

**Why.** Voxels without a size (ADR-0032) do not fit into images, which have one. The old arrays of 32 images also
limited a scene to 32 visible models, and a scene made of groups easily has more.

**Consequences**

- Up to 4096 groups are drawn, the nearest ones. Memory depends on what is drawn and not on how large its box is.
- The pool doubles when it is full, and old contents are copied on the GPU. Free chunks are used again. If the GPU
  has no more memory, or the buffer would be larger than the device allows, the rest is not drawn and a message
  says so.
- Needs 10 storage buffers per shader stage and no longer needs non-uniform indexing of images. Every desktop GPU
  with Vulkan 1.3 has them.
- Tracing happens in cells of the world. Surfaces of different groups in one place therefore have exactly the
  same distance, and the order of the groups decides (ADR-0032).
- Edits are written with the frame that shows them. More than 8 MiB at once waits for the GPU instead: a short
  pause, but never a picture that is half old and half new.
- On the CPU renderer it is faster than the images it replaces: see [perf.md](../perf.md).
- The tree is rebuilt completely. With 4096 groups that takes about a millisecond, so there is no refitting.
