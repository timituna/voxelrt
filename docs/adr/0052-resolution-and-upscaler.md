# 0052: Automatic resolution, and an upscaler of our own

**Decision.** The picture can be rendered with fewer pixels than it has. The scale follows the time that the GPU needs, or
is fixed by the user. Two upscalers bring it back: *Simple* uses only this frame, and *Temporal* also the frames before.
Both are ours. Arm ASR and AMD FSR are not used.

**Why.** Both libraries were tried before anything was written, with a limit of one day:

| Library | What happened |
|---|---|
| Arm ASR, generic library of release 25.06 (MIT) | Its code compiles with GCC after adding some includes. Creating the context then fails on lavapipe with `FFXM_ERROR_BACKEND_API_ERROR`. The cause was not found within the limit, and it was not tried on a real GPU. Its shaders are compiled by a program that exists only for Windows |
| AMD FSR 3.1, SDK 1.1.4 (MIT) | The program that compiles its shaders includes `Windows.h`, and only finished libraries for Windows are part of it. Not tried further |

Everything here is tested on lavapipe, so a library that does not run there could not be tested at all. Ours needs about
200 lines, knows exactly which pixels were traced where, and uses the same images as the other passes.

**Consequences**

- The scale gets lower after two slow frames in a row, at once by as much as needed, and higher in steps of 5 % after 45
  fast ones. Images have the size of the output, so that a change allocates nothing.
- While nothing moves, every pixel becomes the mean of all samples in it, without any filter. This takes over between the
  8th and the 48th frame.
- With *Simple*, rays go through other places in the pixel only while nothing moves. Otherwise the picture would shake.
- Compared with a library, there is nobody else who improves it. If one of them runs on Linux and on lavapipe later, it can
  become another choice in the same place: it needs the same colour, distance and movement.
