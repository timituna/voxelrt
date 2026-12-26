# 0051: A denoiser of our own that knows the faces of the voxels

**Decision.** In Path traced mode, light is taken from up to 32 earlier frames and then smoothed in some passes over neighbouring pixels, 4 by default, each
reaching twice as far as the one before.
Both only use pixels on the same face, in the same plane, or at most two voxels in front of it or behind it.

**Why.** NVIDIA's library may not be combined with licenses like ours. Voxels also make this easier than for other scenes: every pixel
knows exactly which face of which voxel it shows, and that face is flat.

**Consequences**

- Colours are taken out before and put back afterwards, so images on materials stay sharp.
- Four kinds of light have earlier frames of their own: diffuse, mirrored, the shadow of each main light, and light of a transparent
  surface in front. They move in different ways on the screen.
- **Glass and water are split.** What is seen through them has the history of what lies behind, and what their surface mirrors is traced
  and smoothed on its own. With *Ways per pixel: One*, every second pixel looks for the mirrored light, in turns like a chessboard,
  and the filter fills the gaps. With *Both*, every pixel does.
- Places that have just come into view get up to three more paths, and are smoothed more.
- While nothing moves, the picture is the mean of all samples without the filter. So it becomes exact.
- Bump images do not count for what belongs together, only the faces do. Light on strong relief gets a little softer.
- One setting for the strength is enough for all kinds of light. The design wanted one for each.
- A capture is not smoothed. If the user wants it, what is left at the end is smoothed once: there, it is known how much the samples of
  each pixel differ, and only what is less certain than that gets blurred.
