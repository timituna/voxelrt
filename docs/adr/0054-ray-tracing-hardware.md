# 0054: No ray tracing hardware for now: the search for objects is faster on every card instead

**Decision.** Version 0.7.0 does not use `VK_KHR_ray_query`. The design had it as an option that is off by default. In its place, the
tree over the objects is built better, and rays walk it from near to far.

**Why.** The hardware can only help to find objects. Inside of an object, our own way through the voxels stays. So we measured what
the search costs, with the scene `village`: 500 groups on 1024 × 1024 voxels of ground, on the CPU renderer.

| | First surfaces | Path tracing |
|---|---|---|
| Before | 130 to 149 ms | 962 to 995 ms |
| Better tree, from near to far | 70 to 82 ms | 611 to 768 ms |
| Of that, walking the tree | about 15 ms | about 60 ms |
| All groups as one object, as a comparison | 38 to 41 ms | 398 to 424 ms |

The rest of the difference is the way through the voxels of groups that a ray enters and does not hit. The hardware would not change that. So
it could save 10 to 20 % in a scene with hundreds of groups, and nothing in the lighthouse. For that, there would be a second way
to trace, twice as many variants of the larger shaders, and tests that need a card we do not have here.

**Consequences**

- The tree divides the objects where rays meet the fewest boxes (the surface area heuristic). It is built anew when something
  moves, as before.
- The tree is there eight times, once for each combination of up and down along the three axes. In each of them, what is near for such
  rays comes first. The shader still needs no stack. For 500 groups that is 256 KB.
- The picture is the same bit by bit.
- These are numbers of a CPU. If measurements on a graphics card show that the search takes much more there, this can be looked at again.
