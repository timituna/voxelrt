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
| [0038](0038-play-copy.md) | Play mode runs on a copy with shared chunks |
| [0039](0039-script-api.md) | One language-neutral script API with generated bindings |
| [0040](0040-lua.md) | Plain Lua as the first script language, with safety limits |
| [0041](0041-direct-changes.md) | Scripts change the play world directly |
| [0042](0042-water.md) | Water as a height map calculated on the CPU |
| [0043](0043-images.md) | Images positioned by voxel coordinates, with six references per material |
| [0044](0044-voxel-collision.md) | Own voxel collision for characters, no physics library |
| [0045](0045-platforms.md) | Characters are positioned relative to the platform they stand on |
| [0046](0046-saving-after-damage.md) | Saving goes by what was loaded, and never loses what could not be read |
| [0047](0047-two-modes.md) | Two real-time modes, and Capture as the reference |
| [0048](0048-pass-list.md) | A list of passes with automatic barriers |
| [0049](0049-main-lights.md) | Main lights are calculated exactly, all others are chosen at random |
| [0050](0050-glowing-voxels.md) | Voxels that glow are lights, one for each brick |
| [0051](0051-denoiser.md) | A denoiser of our own that knows the faces of the voxels |
| [0052](0052-resolution-and-upscaler.md) | Automatic resolution, and an upscaler of our own |
| [0053](0053-haze-and-beams.md) | Beams are calculated for each pixel, and only their shadows come from a grid |
| [0054](0054-ray-tracing-hardware.md) | No ray tracing hardware for now: the search for objects is faster on every card instead |
| [0055](0055-caustics.md) | Caustics: a map that repeats for water, photons for glass and metal |
| [0056](0056-water.md) | Water is cheaper: coarser levels, and light on its surface |
| [0057](0057-empty-distances.md) | Empty blocks know how far the space around them is empty |
| [0058](0058-settings-for-every-pass.md) | Settings for every pass, described once |

Design v3 lists its records as 0037 to 0044. Number 0037 was taken already, so they are 0038 to 0045 here.
