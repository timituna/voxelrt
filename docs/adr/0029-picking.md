# 0029: Picking through a small result buffer

**Decision.** The renderer answers "what is under this pixel?". The app sends a pixel with the frame; the shader
writes the first hit of that pixel into a buffer of 24 bytes; the app reads it when the frame has finished.
The earlier plan was a full-screen image with ids.

**Why.** The user clicks what they see, including glass, without a second implementation that could disagree.

**Consequences**

- The answer comes about two frames later. A click asks until its answer arrives, so a dropped frame does not
  lose it. The entity is looked up in the list of the frame that was asked, not the current one.
- A stroke cannot wait for that. After the first click, brushes follow the mouse on the CPU with
  `core/raycast`; a test compares it with the picks of the renderer.
- Lights and cameras have no voxels. The editor draws icons for them and tests those itself.
