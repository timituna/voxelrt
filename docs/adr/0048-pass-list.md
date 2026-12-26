# 0048: A list of passes with automatic barriers

**Decision.** The renderer is no longer one shader but a list of passes: first surfaces, light, reflections, filter,
combine, upscaler, finish. Each one is a compute shader in a file of its own that names the images it reads and writes.
`Barriers` in the renderer puts a memory barrier before a pass only if it touches something that an earlier one has
written since the last barrier. All images stay in the layout `GENERAL`.

**Why.** Filters and reuse need whole images of what came before, not one pixel. Written by hand, the barriers for passes
that can each be switched off would be wrong sooner or later. One global barrier between compute passes costs the same as
one for each image on the devices we know, and needs no bookkeeping of layouts.

**Consequences**

- A pass that is off is left out completely: its image is released, and its pipeline is not compiled.
- Variants of a pass are made with specialization constants and compiled in parallel. In the window, a change of the
  settings keeps showing the old picture until the new variants are ready. Everything headless waits for them, so that
  the result does not depend on time.
- The first surface is found once, and its position, normal, material and movement are written to images. What is behind
  glass and water is found with it.
- The random numbers of a frame depend on its number, which never starts again. So a picture that changes all the time
  gets new ones in every frame, and a filter over time can work. `restartSequence()` starts them again for tests and
  `--headless`, which have to give the same picture every time.
- The picture is not the same bit by bit as in 0.5.2, because the random numbers are others. With many samples, the
  difference disappears.
