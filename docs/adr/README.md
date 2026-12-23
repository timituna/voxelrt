# Decision records

One page per decision that changes or adds to the design. 0001 to 0024 are listed in
[design.md](../design.md), section 15, and have no page of their own.

| ADR | Title |
|---|---|
| [0025](0025-graphics-settings.md) | Graphics settings are per-user data, separate from the scene |
| [0026](0026-materials-as-assets.md) | Materials are shared assets referenced through palettes. The palettes are replaced by 0035 |
| [0027](0027-voxel-size.md) | One changeable voxel size per project; spatial data stored in voxels; no scale |
| [0028](0028-image-pair-per-model.md) | One 3D image pair per model (changes ADR-0016). Replaced by 0036 |
| [0029](0029-picking.md) | Picking through a small result buffer |
| [0030](0030-project-files.md) | Project folder format and safe saving |
| [0031](0031-transparency.md) | Transparency: straight rays with distance-based tint |
| [0032](0032-draw-first-group-later.md) | Free drawing in the world, with groups made afterwards |
| [0033](0033-sparse-volumes.md) | Sparse chunked volumes replace fixed-size models |
| [0034](0034-group-definitions.md) | Group definitions; linked copies share a definition |
| [0035](0035-material-numbers.md) | Project-wide material numbers replace palettes (changes ADR-0026) |
| [0036](0036-chunk-pool.md) | Chunk pool and BVH (replaces ADR-0028) |
| [0037](0037-semantic-versioning.md) | Semantic versioning; the project owner decides about 1.0.0 |
