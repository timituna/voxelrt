# 0028: One 3D image pair per model (changes ADR-0016)

**Replaced by [0034](0034-chunk-pool.md).**

**Decision.** Every voxel model on the GPU has a cell image and an occupancy image of its own. They are bound
as two arrays of 32. Unused elements point to a tiny empty image. The earlier plan was one large atlas.

**Why.** Creating a model means creating images: no packing, no fragmentation, no moving when a model grows.

**Consequences**

- Needs `shaderSampledImageArrayNonUniformIndexing`, which device selection checks and `--self-test` reports.
- Creating, resizing or freeing a model waits for the GPU and rewrites the descriptor set. That is rare.
- A model that has not been drawn for a while keeps its images until another one needs the place, so hiding
  and showing is cheap. If memory runs out, that model is not drawn, a message says so, and the rest goes on.
- A ray tests all visible boxes, then walks through those it enters. The measurement that the design asks for
  is in [perf.md](../perf.md): 20 small models cost a third of the 512³ landscape, so the loop stays simple.
- The limit is 32 visible models. More of them, or many large overlapping ones, is the reason to look at an
  acceleration structure (ADR-0010).
