# Decision records

One page per decision that changes or adds to the design. 0001 to 0024 are listed in
[design.md](../design.md), section 15, and have no page of their own.

| ADR | Title |
|---|---|
| [0025](0025-graphics-settings.md) | Graphics settings are per-user data, separate from the scene |
| [0026](0026-materials-as-assets.md) | Materials are shared assets referenced through palettes |
| [0027](0027-voxel-size.md) | One changeable voxel size per project; spatial data stored in voxels; no scale |
| [0028](0028-image-pair-per-model.md) | One 3D image pair per model (changes ADR-0016). Replaced by 0034 |
| [0029](0029-picking.md) | Picking through a small result buffer |
| [0030](0030-project-files.md) | Project folder format and safe saving |
| [0031](0031-transparency.md) | Transparency: straight rays with distance-based tint |
| [0032](0032-voxels-without-a-size.md) | Voxels without a size, and loose voxels (changes design v2 4.1, 4.3, 5.1) |
| [0033](0033-selecting-and-grouping.md) | Selecting voxels, grouping, and open groups (changes design v2 6.4, 6.5) |
| [0034](0034-chunk-pool.md) | One pool of chunks on the GPU, and a tree over the groups (replaces ADR-0028) |
