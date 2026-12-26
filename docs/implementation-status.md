# Implementation status

**For agents that plan, design or change this project.** It says what exists, how it came about, and where the program
differs from the design documents and why. Read it before you rely on a design document: several parts of them are not how
the program works.

| | |
|---|---|
| Describes | Version **0.7.0**, branch `dev-tuna-claude`, 2026-12-26 |
| If `HEAD` is newer | `git log --oneline -- docs/implementation-status.md` shows the last change of this file. Later commits are not in it. Update it with every new version |
| Written from | The five design documents, compared with the code, the notes, the decision records, the history, and the owner's decisions |

## 1. How to read this

**Which source counts**

- *What the program does:* the code and its tests. If this file disagrees with them, this file is wrong.
- *What the program should do:* the newest design document that covers the topic, as changed by section 6 here, by the
  [decision records](adr/README.md) and by the notes to each version.
- Design documents override each other in this order: [v4](design-v4.md), [v3](design-v3.md), [v2.5](design-v2.5.md), [v2](design-v2.md),
  [v1](design.md). They are kept as they were written and are not corrected afterwards.

**Where a reason comes from.** Section 6 marks each one:

| Mark | Meaning | What you may do |
|---|---|---|
| **owner** | The project owner decided or approved it | Do not change it without asking |
| **recorded** | Written down in the notes or an ADR when it was made | Change it only with a new ADR |
| **inferred** | No reason was recorded. The text is a conclusion from the code | Do not quote it as a decision |

**Words**

| Word | Meaning |
|---|---|
| Loose voxel | Belongs to no group. All of them are one volume with the fixed id `kLooseVoxels` |
| Group | An entity with a `GroupRef` to a *definition*. It stands on whole voxels |
| Definition | The contents of a group: voxels, child entities, components. An asset, `GroupDefinition` |
| Linked copies | Groups with the same definition |
| Blueprint | A definition in the Blueprints panel: linked, or saved with `SaveBlueprint` |
| Level | What is being edited: the scene, or the open group |
| Play world | The copy of the `World` that scripts change between Play and Stop |

## 2. The project at a glance

A voxel scene editor for Linux with a ray-traced view: draw voxels, group them, give them materials, attach Lua scripts and
press Play. C++20, Vulkan 1.3 compute (no hardware ray tracing, no graphics pipeline of its own), EnTT, SDL3, Dear ImGui.

**Planning names are not versions.** They must not appear in the program or in releases.

| Name | Design | Release | Notes | Decision records |
|---|---|---|---|---|
| v1 | [design.md](design.md) v0.8 | 0.1.0 | [v1-notes](v1-notes.md) | 0001 to 0024, only listed in design.md §15, without pages |
| v2 | [design-v2.md](design-v2.md) draft 0.2 | 0.2.0 | [v2-notes](v2-notes.md) | 0025 to 0031 |
| — | None. Three answers of the owner | 0.3.0 | Replaced by 0.4.0 | — |
| v2.5 | [design-v2.5.md](design-v2.5.md) draft 0.2 | 0.4.0, corrected in 0.4.1 | [v2.5-notes](v2.5-notes.md) | 0032 to 0037 |
| v3 | [design-v3.md](design-v3.md) draft 0.2 | 0.5.0, corrected in 0.5.1 and 0.5.2 | [v3-notes](v3-notes.md) | 0038 to 0046 |
| v4 | [design-v4.md](design-v4.md), approved 2026-12-26 | 0.6.0 (step 0) and 0.7.0 (steps A to F) | [v4-notes](v4-notes.md) | 0047 to 0058 |

**Branches**

| Branch | Holds | State |
|---|---|---|
| `main` | 0.4.1 | Pull requests [1](https://github.com/timituna/voxelrt/pull/1) (0.1.0) and [2](https://github.com/timituna/voxelrt/pull/2) (0.4.1), both squashed |
| `dev-tuna-main` | 0.5.1 | Made on 2026-12-24. Pull request [5](https://github.com/timituna/voxelrt/pull/5) merged `dev-tuna-claude` into it |
| `dev-tuna-claude` | **0.7.0** | Where work happens |
| `dev-tuna-claude-testing` | 0.5.1 | The version that was tested for 0.5.2 |
| `claude/upbeat-keller-kfggs3` | An experiment with the validation layer | Not needed for anything |
| `dev/erkut`, `newErkut`, `voxel-app-berkan` | Not part of this implementation | Leave them alone |

## 3. Standing decisions of the project owner

1. **Versions:** Semantic Versioning. 1.0.0 is released only when the owner says so ([ADR-0037](adr/0037-semantic-versioning.md)).
2. **Pull requests:** only when the owner asks for one. The owner tests each version first.
3. **Origin:** version 0.1.0 was written from scratch after design.md. The old CUDA prototype on `main` was not to be copied.
4. **README:** updated with every version. It has to explain installing and building on Fedora 45 and Ubuntu 24.04.
5. **Editing:** voxels are drawn freely and grouped later. Fixed-size models were tried in 0.2.0 and found impractical.
6. **Overlaps:** moving a group onto voxels changes neither.
7. **Ownership:** new voxels are loose unless a group is open.
8. **Copies:** both kinds, linked and independent, chosen when copying.
9. **Sun:** set by turning it, because it has no position.
10. **In the background:** the program saves resources while it is minimized.

One rule of design.md §11.3 still applies to pull requests: `core` headers, component definitions, the command set and
`src/core/gpu_shared.h` need **two approvals**. Nothing in the repository enforces it. 0.5.1 and 0.5.2 change `gpu_shared.h`
and `core` headers.

## 4. What was done, in order

| Version | Commits | Contents | Why it came |
|---|---|---|---|
| 0.1.0 | `8d82096` | Vulkan compute ray tracer, EnTT world, invertible commands, editor with number fields, headless mode, golden images, CI on Ubuntu and Fedora | design.md |
| 0.2.0 | `e6755bf` to `819da52` | Graphics settings, launcher, projects, undo, several models, picking, brushes, materials as assets, glass, automatic copies, `.vox` import | design-v2.md |
| 0.3.0 | `a1e52cb` to `6bea491` | Sun turned with rings, rest while minimized, voxels without a fixed size, first form of groups | The owner's test of 0.2.0. Built **before** design-v2.5.md existed |
| 0.4.0 | `edf6763` to `57661bb` | Data model, renderer and editor brought in line with design-v2.5.md: definitions, linked copies, material numbers, chunk pool, BVH, floating voxels, Blueprints panel, `village` scene | A comparison found many differences between 0.3.0 and the document. The owner approved six suggestions for its open points |
| 0.4.1 | `2ce2703` to `fd7591a` | Saving a damaged project deletes no groups; deleted groups leave the memory; files that need too much memory are refused; tables with two levels | Bugs found by the owner |
| 0.5.0 | `d0e900f` to `03bb78c` | Play mode, Lua, images on materials, samples per pixel, spotlights, characters, platforms, follow camera, water, particles, lighthouse example | design-v3.md |
| 0.5.1 | `29baac6` to `acb1aec` | Ten corrections, [listed with their tests](v3-notes.md#corrections-in-051) | Eight bugs found by the owner in 0.4.1. All of them were still in 0.5.0 |
| 0.5.2 | after `a121764` | Seven corrections and faster views across water, [listed with their tests](v3-notes.md#corrections-in-052) | A test of 0.5.1 by the owner's agents |
| 0.6.0 | after `6c1f9ac` | The renderer as a list of passes, filter, automatic scale, upscalers, presets, a setting for every pass | design-v4.md, step 0 |
| 0.7.0 | after `70b90d3` | Path tracing, Capture, refraction, frosted glass, ripples, caustics, haze and beams, skies, camera effects, bump, roughness and glow images, a faster search for rays | design-v4.md, steps A to F. The owner asked for all of it at once |

## 5. How it works now

### 5.1 Modules

Each folder in `src/` is one CMake target. `rules.module_dependencies` in `tests/include_rules_test.cpp` checks the includes.

| Module | May include | Task |
|---|---|---|
| `core` | glm, EnTT | World, commands, undo, assets, volumes, settings, water heights, input map |
| `play` | `core` | Play world, characters, platforms, follow camera, particles, shore, ray queries |
| `script` | `play`, `core` | The list of everything scripts can do, events, limits. Knows no language |
| `script_lua` | `script`, `play`, `core`, Lua | The only place with Lua |
| `gpu` | `core`, Vulkan, VMA, vk-bootstrap | Device, memory, frames in flight, swapchain |
| `render` | `gpu`, `core` | Tracer. ECS headers only in `extract.cpp` |
| `present` | `gpu`, `core`, SDL3, ImGui backends | Window, input, file dialogs |
| `editor` | `core`, ImGui, ImGuizmo | Panels and tools. Gets a `const World&` and returns `Edit`s |
| `io` | `core`, stb, nlohmann/json, ogt_vox (all private) | Files |
| `app` | All of the above | Frame loop, session, running game, command line |

### 5.2 One frame

`src/app/windowed.cpp`, and `src/app/game.cpp` for steps 4 to 6: window events → editor panels → changes (commands while
editing, `Game::change` during play) → scripts → simulation in steps of 1/60 s → derived data (`updateDerived`: copies of
groups, transforms, water) → `extract` → render.

### 5.3 Data

- **World:** entities of the scene in the order of the Scene panel, one volume of loose voxels, and four asset tables:
  groups, materials, scripts, images. No `Hierarchy`: things are nested only through groups.
- **Volume:** sorted map from chunk coordinate to `shared_ptr<const Chunk>`. A chunk has 32³ cells of two bytes, or one
  material number for all of them. Chunks never change; an edit replaces them. Copies share them.
- **Cell:** a material number that means the same everywhere in the project. 0 is air, 1 is *Default*.
- **Units:** all positions and distances are stored in voxels. The size of a voxel in metres is one number per project.
- **Components:** 17 types in `AnyComponent` (`src/core/components.h`). Their `visit()` lists in `src/core/reflect.h` drive
  the Inspector, the files and the fields for scripts.
- **Copies of groups:** `expandGroups` makes derived entities for what is inside of each copy. They are never saved, and
  commands cannot name them.

### 5.4 Changing things

- **While editing,** `World::apply(Command)` is the only way. Each of the 20 commands is checked first, changes everything or
  nothing, and returns its inverse. `UndoStack::perform` runs one `Edit` as one undo step.
- **During play,** scripts and the Inspector change the play world directly, without undo. Stop throws it away.

### 5.5 Renderer

- A list of compute passes ([ADR-0048](adr/0048-pass-list.md)), each a file in `shaders/`: `primary` (first surfaces, and
  what is behind glass), `light` (sun, lamps, ambient occlusion), `reflect`, `filter`, `combine`, `upscale`, `finish`
  (exposure, tone mapping, sharpening), and `pick` when something was clicked. In *Path traced* mode, other passes stand between
  `primary` and `upscale`: `light_grid`, `caustics`, `photons`, `shadows`, `reuse`, `paths`, the histories and filters, and `resolve`.
  Both modes can have `sky`, `haze_grid`, `haze`, `blur`, `meter` and `glow`. `capture_*` belong to Capture. `Renderer` owns the list and the images,
  `GpuScene` the scene on the GPU, `MainLamps` decides which lamps are main lights, `Barriers` decides where a barrier is needed.
- Variants are made with specialization constants: the same ones for all passes (`shaders/include/common.glsl`), and some for
  each. In the window they are compiled in the background.
- Images have the size of the output. With a lower scale, only a part of them is used.
- The random numbers depend on the number of the frame, which never starts again, except with `restartSequence()`.
- All chunks are in one storage buffer. A ray walks a BVH over the visible volumes, then regions of 8³ chunks, chunks, bricks
  of 8³ cells, the empty part of a brick beside its voxels, and cells. The BVH is there 8 times, once for each octant that a ray can
  point to, and empty regions, chunks and bricks know how far the space around them is empty.
- Where several volumes have a voxel in one cell, the one with the highest priority is seen: the open group, then later
  entries of the Scene panel, then loose voxels, then water.
- Volumes on the grid are traced in cells of the world, so equal faces have exactly equal distances. Faces at the same
  distance are crossed in the order z, y, x. Turned groups (only during play) are traced in their own space.

### 5.6 Files

A project is a folder, format **5** (0.7.0). Formats 1 to 4 are converted when saved, after a copy of the old files
was put into `backup of version N`. `.vxm` files have their own format, **3**.

```
project.vxproj   materials.json   input.json
scenes/main.vxscene   scenes/main.vxm      entities, loose voxels
groups/<uuid>.json    groups/<uuid>.vxm    definitions
textures/<uuid>.png or .jpg                images
scripts/*.lua                              edited by the user
.api/  .luarc.json  .recovery/             made by the program; not for git
```

### 5.7 Limits

| What | Limit | Where |
|---|---|---|
| World | 8192 × 2048 × 8192 voxels (x, y, z) around the origin | `kWorldLo`, `kWorldHi` |
| Chunks that take memory, all volumes together | 65,536 when loading; the GPU holds at most 65,535 (4 GiB), or less if it has less memory | `kMostMixedChunks`, `Renderer::maxChunks` |
| Visible groups | 4096, the nearest | `gpu::kMaxInstances` |
| Groups in groups | 256 levels | `kMostLevels` |
| Entries in the Scene panel, with contents of all copies | 200,000 | `SceneTree::kMaxNodes` |
| Materials, images per project | 4096, 1024, or less if the graphics card cannot have so many | `kMaxMaterials`, `kMaxImages` |
| One box tool | 16,384 chunks | `kMaxBoxChunks` |
| Undo | 512 MiB, oldest first | `UndoStack` |
| Scripts | 100 ms per call, 256 MiB together; 64 MiB for the values of one call and for all waiting messages | `ScriptLimits` |
| Objects during play | 200,000 to begin with; `scene.create` up to 100,000 | `PlayWorld`, `api_scene.cpp` |
| Chunks that scripts can fill | 49,152 (3 GiB), with those being changed | `change()` in `api_voxels.cpp` |
| Particles, shore contacts | 16,384; 256 per water and frame | `kMostParticles`, `kMostContacts` |
| Water | 2048 × 2048 columns each | `visit(Water)` |
| Main lights | The sun and 16 lamps | `gpu::kMaxMainLights` |
| Bricks with voxels that glow and light other things | 60,000; rays that bounce still find the others | `kMostGlow` |
| Capture | 7680 × 7680 pixels, if the graphics memory is enough | `visit(CaptureSettings)` |

## 6. Differences from the design documents

Each row is a place where the program does not do what the newest document on the topic says, or where the document left a gap
that needed a rule. "§" refers to the document of the subsection.

### 6.1 design.md (v1)

| ID | Design | Program | Reason | Mark |
|---|---|---|---|---|
| V1-1 | §header: directory `voxel-app/` | The root of the repository is the project | The old tree is gone, so there is nothing to keep apart | recorded |
| V1-2 | §6.1: vk-bootstrap builds the swapchain in `present` | `gpu::Swapchain` wraps it, `present::Display` uses that | §4.2 forbids vk-bootstrap outside `gpu` | recorded |
| V1-3 | §11.1: `glslc` writes the `.spv`, `spirv-val` in CI | Compiled to a temporary file, checked with `spirv-val` in every build, then renamed | A running program can never load a broken shader | recorded |
| V1-4 | §11.1: GPU-assisted validation in CI | Only in one job, the dev build on Ubuntu | On lavapipe it never ends or crashes in the other builds. The cause is most likely the layer or the driver, which is not proven | recorded |
| V1-5 | §9: more than 8 MiB of changed chunks per frame is carried over to the next frames | While editing, a large edit waits for the GPU once and appears complete. Only during play is it spread over frames | A short pause is better than a picture that is half old and half new. v3 §5.3 asks for spreading during play | recorded, [ADR-0036](adr/0036-chunk-pool.md) |
| V1-6 | §6.3, §6.7: small buffers with `vkCmdUpdateBuffer` | Everything goes through the staging ring, and only the parts that changed | One way to upload; the buffers grew far beyond what that call is for | inferred |
| V1-7 | §5.2: class `AssetRegistry` | `Assets` with one `AssetTable<T>` per type. Handles and generations as designed. Read-only outside of commands | v2 §4.1 made assets read-only, and there are four types now | inferred |
| V1-8 | §1.2: no descriptor indexing | Images of materials are read by index from an array | v3 §6.2 needs it. It is part of Vulkan 1.2 | recorded, [ADR-0043](adr/0043-images.md) |
| V1-9 | §2, §10: three people, 26 weeks, milestones | Not followed. The order of the milestones was, mostly | The work was done by the owner with an agent | inferred |

### 6.2 design-v2.md

| ID | Design | Program | Reason | Mark |
|---|---|---|---|---|
| V2-1 | §6.5: arrows for everything, lights move freely | The sun has rings in the middle of the scene, and direction and height in the Inspector | It is infinitely far away. Arrows that only moved an icon were misleading | owner |
| V2-2 | Nothing about it | Nothing is drawn while the window is minimized, about 10 pictures per second without the focus | It used the GPU although nobody was looking | owner (minimized), recorded (without the focus) |
| V2-3 | §8.6: `.vox` through `ogt_vox` | `io/vox_import.cpp` checks each file before `ogt_vox` gets it | `ogt_vox` trusts sizes and references. A damaged file could end the program and take unsaved work with it | recorded |
| V2-4 | §8.4: an unknown material reference becomes *Default* | The voxels keep their number and get a placeholder, *Missing material N* (since 0.5.1) | Saving made *Default* permanent, even if the file was restored | recorded, [ADR-0046](adr/0046-saving-after-damage.md) |
| V2-5 | §8.3: saving removes files that no longer belong to the project | It removes only files that this session loaded or wrote, and none if anything was damaged or missing. Files that could not be read completely are kept as `.damaged` (since 0.5.1) | What looks unused can belong to a damaged file. Cases of data loss were corrected one by one in 0.4.1, and more were found afterwards | recorded, [ADR-0046](adr/0046-saving-after-damage.md) |
| V2-6 | §8.4: an unreadable project or scene file stops loading | An unreadable `materials.json` does, too | Every voxel would lose its material | recorded |
| V2-7 | §8.5: an automatic copy every three minutes | Also when the GPU driver fails, before the program ends | It is the last chance to save the work | recorded |
| V2-8 | §8.1: `--headless` renders "the built-in scene" | `--scene` opens one of five built-in scenes, also in a window. They cannot be saved | For tests, measurements and trying things | recorded |
| V2-9 | §7.3: the tint may be wrong where glass overlaps glass | Voxels: no longer, one voxel per cell counts, also for rays inside of glass (since 0.5.1) | Follows from v2.5 §3.3. Before, ungrouping changed the picture | recorded, [ADR-0031](adr/0031-transparency.md) |
| V2-10 | §3.3: options that the GPU cannot do are greyed out | Not built | No such option exists. Every device that is accepted can do all of them | inferred |
| V2-11 | `Esc` quits (v1) | It goes back one step: cancel a box, close the group, deselect, *Select*. `Ctrl+Q` quits | It is the key to get out of a tool | recorded |

### 6.3 design-v2.5.md

| ID | Design | Program | Reason | Mark |
|---|---|---|---|---|
| V25-1 | §1: "no old projects to convert" | Projects of 0.2 and 0.3 open and are converted | The document assumed that v2 was not built yet. 0.2.0 and 0.3.0 existed, and so did projects | owner |
| V25-2 | §3.4: grouping **never** changes the picture | Two exceptions: ungrouping a group that lies over another group, and grouping things that have something else between them | It contradicts §3.3 there: loose voxels come last, and a group has one place in the order. No order avoids it | owner |
| V25-3 | §7.1: chunks in pages of 3D images, 512³ cells each, at most 8 | One storage buffer that grows as needed | Simpler, and no array of images. On the software renderer it was 1.1 to 1.8 times as fast as the pairs of images of 0.2.0. The pages of the design were never built, so there is no direct comparison. On the RTX 4080 the village needs a ninth of the time allowed | owner, [ADR-0036](adr/0036-chunk-pool.md) |
| V25-4 | §7.1: one table entry for every chunk in the bounds of a volume | Two levels: a directory of regions of 8³ chunks, and a page for each region with something in it (since 0.4.1) | Two voxels in opposite corners of the world made the table 16 MB large, and every edit uploaded it | recorded, [ADR-0036](adr/0036-chunk-pool.md) |
| V25-5 | §7.1: three step sizes, 32, 8 and 1 | Five: also 256, and the empty part of a brick beside its voxels (since 0.5.1) | The first follows from V25-4. Without the second, rays close above flat ground ran out of steps and saw the sky | recorded, [ADR-0036](adr/0036-chunk-pool.md) |
| V25-6 | §7.2: `VolumeInstance` with 176 bytes | 200 bytes: regions instead of chunks, the box of its voxels, the offset of images | Follows from V25-4 and v3 §6.2 | inferred |
| V25-7 | §6.1: `unordered_map` of chunks | `std::map` with shared pointers | Files stay the same if nothing changed, which matters with git. The pointers are v3 §3.1 | recorded |
| V25-8 | §6.4: list of commands | Two more: `MoveEntity`, `SaveBlueprint` | §3.3 (order) and §5.2 (blueprints without copies) need them | recorded |
| V25-9 | v1's `Hierarchy` is not mentioned | Removed. Things are nested only through groups | Two ways to nest would need rules for mixing them | recorded |
| V25-10 | §5: groups can be nested to any depth | At most 256 levels. Deeper ones are left out when loading, with a warning (since 0.5.1) | Much of the code follows groups recursively. A file with thousands of levels ended the program | recorded |
| V25-11 | §3.2: a double-click outside or `Esc` closes a group | The same. A **single** click outside only deselects, and `Esc` goes back one step at a time | One wrong click should not close the group | recorded |
| V25-12 | §4: `Alt` removes from the selection | `Ctrl` does, too | Many Linux desktops use `Alt`+click to move windows | recorded |
| V25-13 | §3.1: the ground plane is shown as a grid | Only some lines around the mouse, while a tool points at it | None recorded | inferred |
| V25-14 | §3.1 leaves open what happens to loose voxels while a group is open | They are protected, like other groups | One rule for everything outside of the level | owner |
| V25-15 | §4 leaves open what happens to floating voxels on saving or another tool | They are put down first. From lifting to putting down is one undo step | Nothing may depend on voxels that are nowhere | owner |
| V25-16 | §6.3 allows cameras in groups | Only a camera of the scene itself can be the active one | Each linked copy would have its own active camera | owner |

### 6.4 design-v3.md

| ID | Design | Program | Reason | Mark |
|---|---|---|---|---|
| V3-1 | §15.2: ADRs 0037 to 0044 | 0038 to 0045 | 0037 was taken by the rules for versions | recorded |
| V3-2 | §8.2: water heights in an image | In a storage buffer | The voxels are in one, too, and it needs no copy to an image | recorded |
| V3-3 | §11: `play` contains water | The heights are calculated in `core`, the shore in `play` | The editor and `--headless` show water without a game | recorded |
| V3-4 | §8.2: heights from the waves and the elapsed time | From how far each wave has gone | Otherwise the sea would jump when a script changes the speed of a wave | recorded |
| V3-5 | §4.4: components under their names | `object.particles`, although the component is `ParticleEmitter` | Shorter to write | recorded |
| V3-6 | §4.1: `ScriptValue` without tables, `ApiFunction` | Also `ScriptRecord` (values with names). `ApiEntry` is a function, value, method or property | `on_shore` and ray queries return several named values; `object.position` is no function call | inferred |
| V3-7 | §4.1 leaves open where the scripts of a group are stored | Components from `SpotLight` on belong to the **definition**, so all linked copies have them. Older types belong to the entity | A script on one copy has to run on all (§4.2). Lights and cameras of older projects had to stay as they were | recorded, in `components.h` |
| V3-8 | §8.1 does not limit where water can be | It belongs to the scene itself. `World::check` rejects it in a group | The rule is in the [notes](v3-notes.md), without a reason. Probably because its columns are those of the world | rule recorded, reason inferred |
| V3-9 | §3.2: tools, gizmo and undo are off during play | Also saving, importing and project settings | They always mean the edited world, whose result nobody would see | recorded, [ADR-0038](adr/0038-play-copy.md) |

V3-7 is easy to miss: which types belong to the definition is decided by their **position** in `AnyComponent`.

### 6.5 design-v4.md

| ID | Design | Program | Reason | Mark |
|---|---|---|---|---|
| V4-1 | §7.5: Arm ASR, or FSR 3.1 if it does not work | An upscaler of our own | Neither works on Linux without changes, and what cannot run on lavapipe cannot be tested: tried before anything was built | recorded, [ADR-0052](adr/0052-resolution-and-upscaler.md) |
| V4-2 | §11.2: ray tracing hardware as a switch | Not built | Measured: it could save 10 to 20 % with 500 groups. A better tree helps every card | recorded, [ADR-0054](adr/0054-ray-tracing-hardware.md) |
| V4-3 | §6.4: photons for water in Capture | The map of the real-time mode | It has no grain already | recorded, [ADR-0055](adr/0055-caustics.md) |
| V4-4 | §15: a version for each step | 0.6.0 is step 0, 0.7.0 all others | They share one new project format | recorded |
| V4-5 | Many smaller ones | The table in the [notes](v4-notes.md) | | recorded |

### 6.6 Not differences: what a later document replaced

If you find one of these in an older document, it is out of date on purpose.

| Older | Replaced by |
|---|---|
| Models with a fixed size, `VoxelModel`, `ResizeModel`, `SetVoxels` (v1, v2) | Volumes and `EditVolume` (v2.5 §6) |
| Palettes with 15 or 255 materials (v1, v2) | Material numbers (v2.5 §6.2) |
| Voxel atlas (v1), one pair of images per model, 32 models (v2) | Chunk pool and BVH (v2.5 §7) |
| Pick image over the whole screen (v1 §6.8) | One small result buffer (v2 §6.3) |
| Scale of a `Transform`, cell size per model (v1) | One voxel size per project (v2 §4.4) |
| Jolt, 1/120 s, module `sim` (v1 §8.1) | Own collision for characters, 1/60 s, module `play` (v3 §7.2) |
| Scripts write through commands, sol2 (v1 §8.2) | Direct changes to the play world, plain Lua (v3 §4) |
| Play saves and restores the scene (v1 §8.1) | A copy with shared chunks (v3 §3.1) |
| Particles in a compute shader (v1 §8.4) | On the CPU (v3 §9) |
| Four nearest point lights (v1) | One list of lights, a setting, *Important* (v3 §5.2) |

## 7. Rules that the designs do not contain

The notes to each version have the complete lists, under "Choices the design left open". The ones that matter most for a new
design:

- A new group goes to the place in the order where the picture stays the same. One made of loose voxels goes to the lowest.
- Hidden groups can be moved and deleted. Adding to them and ungrouping them is refused.
- The program looks for groups in the folder that `project.vxproj` does not list, and keeps them as blueprints.
- Scripts of hidden objects go on running. A script that made an error does not run again on that object until the next Play.
- `position` and `rotation` in scripts are those in the world, `local_position` that in the group.
- `character:walk` goes on until it is called again.
- Keys are named by their place on a US keyboard.
- A character that is squeezed passes through what pushes it.

## 8. Not built, and not verified

**Not built, as the designs say:** clouds, a calculated moon, shaders of the user, video export, sound, animation,
network, falling and tumbling objects, menus in games, games without the editor, tools written as scripts, languages other than
Lua, turning, mirroring and scaling groups in the editor, resampling, export, several scenes in the interface (the format
allows them), Windows (only an unused CMake preset).

**Not verified.** Do not present these as working or met:

| What | State |
|---|---|
| Speed of 0.5.1 and 0.5.2 on the RTX 4080 | Not measured. On the software renderer, 0.5.1 is not slower than 0.5.0, and 0.5.2 needs 14 to 49 % less time for views across the sea |
| Everything of 0.6.0 and 0.7.0 on a real GPU: speed, memory, how it looks in motion | Never tried. All numbers and tests are from lavapipe. The guide values of v4 (60 and 30 fps) are estimates |
| Speed with reflections on a real GPU | Never recorded |
| Any GPU other than the RTX 4080 laptop and lavapipe | No results, also none for AMD and Intel |
| Ubuntu on a real computer | Only in CI containers |
| v3 M16: "someone outside the team can rebuild the lamp and the player from the documentation" | Only the scripts of the guide are tested, and the steps were followed by the agent that wrote them |
| `--validation gpu` on a real GPU | Untested |
| design.md §3.3: start in under 1 s | The default scene was built in 0.05 s on the laptop (0.1.0). The whole start was not recorded |

**Targets that are met,** measured by the owner on the RTX 4080 laptop at 1080p ([all numbers](perf.md)):

| Target | Allowed | Measured |
|---|---|---|
| One model of 512³ (v1 F10) | 33.3 ms | 3.5 ms (0.1.0) |
| 500 copies on 1024 × 1024 voxels (v2.5 §7.4) | 33.3 ms | 3.8 ms (0.4.1) |
| Lighthouse, picture (v3 §12.1) | 33.3 ms | 6.5 ms (0.5.0) |
| Lighthouse, CPU per frame (v3 §12.1) | 8 ms | 1.8 ms median, 15 ms in the worst frame (0.5.0) |

## 9. Known limits and open points

**Open, for the owner to decide**

1. Whether and when 0.7.0 goes to `main`.
2. **Thin floors:** a chunk that is not all one material takes 64 KiB, however little is in it. 2048 × 2048 × 1 voxels take
   256 MiB, both in RAM and on the GPU. This was reported by the owner and left alone in 0.5.1, because it needs another way
   to store voxels. A candidate for a later version. Until then, a floor 32 voxels thick with its top at a multiple of 32 takes almost
   nothing.
3. The name of the project (design.md O1).

**Limits**

- A ray gives up after *Max steps* (512) cells or empty blocks and shows the sky. Flat ground is no problem since 0.5.1. Rough
  ground that reaches very far still can be.
- The exact order of faces (5.5) is only in `traceVolume` in `dda.glsl`. `core/raycast.cpp`, which the brushes use, still
  derives a cell from a rounded place. Very near an edge, it can differ from the picture.
- A ray of a script tests every group: about 0.1 ms with 1000 groups, 0.9 ms with 8000.
- Water fills everything hollow below its level. Groups that move or are made during play have no shore.
- Characters are upright boxes, also on ground that tilts.
- Particles change from their first colour to their last, but do not glow and are never transparent.
- In real time, glass behind glass mirrors only the sky, and beams are not seen in mirrors or through glass.
- After a group was moved, ungrouping it can shift the images on it (v3 §6.2 accepts this).

## 10. Working on it

**Build and test.** The README has the packages for both systems.

```bash
cmake --preset dev
```

```bash
cmake --build --preset dev
```

```bash
ctest --preset dev
```

The `dev` preset treats warnings as errors and runs with synchronization validation: any validation message is a bug. One test
alone: `./build/dev/tests/vx_tests <prefix of its name>`. There are 338 tests, which `ctest` runs in 34 groups. CI runs them on every push that changes more
than documentation: Ubuntu 24.04 with GCC and Clang, Fedora 45 with GCC in dev and release, all on lavapipe.

**Keep these true**

1. Only commands change the edited world. A new command needs its inverse, and the `undo` tests run random ones.
2. `editor` never touches files, Vulkan or SDL, and never changes the world itself.
3. No POSIX functions outside of `src/app/`. nlohmann/json, stb and `ogt_vox` stay inside of `src/io/`, and tests cannot
   include them.
4. The same scene gives the same image, bit by bit, on one device. Golden images change only on purpose, and are made again on
   lavapipe.
5. Loading never crashes, whatever is in the files, and saving never destroys what could not be read. In `ProjectReader`, use
   `lost()` for everything that is left out: it warns, and keeps the file.
6. Scenes without glass, water or particles do not pay for them.
7. A change of the project format raises `kProjectFormatVersion`, needs at least a new `MINOR` version, a sample in
   `tests/projects`, and code that reads the old one.
8. A new entry for scripts is a promise to users. Something that breaks scripts raises `kScriptApiVersion`.

**Traps**

- What an edit creates exists only in the next frame. Select it with `selectMade`, not `select`. Doing it at once was the
  crash in 0.5.0.
- `EditVolume` contains the result, not the intention. Two edits of one chunk cannot be made from the same state of the world.
- A new component: a struct in `components.h`, `visit()` and `componentName()` in `reflect.h`, an entry at the **end** of
  `AnyComponent` (see V3-7).
- The shader compiler copies all of the ray walk into every place that traces a ray. A small addition to `dda.glsl` can make
  compiling much slower. The CI tests `gpu_assisted.*` show it first: their
  limit is 600 s each. Both together took 100 to 150 s on usual machines of GitHub, and more than 300 s on a slow one. A function that
  is long and used in several places, such as the sky, should be called in one place only.
- Two values from one random generator as arguments of one call: GCC and Clang take them in different order.
- Reading a field of a buffer inside of a loop that also traces rays crashed the program on lavapipe (LLVM 20). Read it before
  the loop, as `lightCount` in `integrator.glsl`.
- A new setting: a field in `RenderSettings` with its line in `visit()`, and a line in `src/core/settings_info.cpp`. The panel,
  the files, `--set`, the scripts and their reference follow from these.
- `docs/script-reference.md` and `examples/lighthouse` are generated. The README says how; tests compare them.
- Dear ImGui ignores clicks on tree entries while a modifier key is held. `scene_panel.cpp` handles them itself.

## 11. Where to look

| Question | Source |
|---|---|
| How does the user do something? | [README](../README.md), [scripting guide](scripting.md) |
| What can scripts do? | [script-reference.md](script-reference.md) |
| Why was it decided? | [adr/](adr/README.md) |
| Which requirement is checked by which test? | "Requirements" or "Tests" in the notes of [v1](v1-notes.md), [v2](v2-notes.md), [v2.5](v2.5-notes.md), and "Corrections" in [v3](v3-notes.md) |
| How fast is it? | [perf.md](perf.md) |
| Commands and their inverses | `src/core/commands.h`, `src/core/world.cpp` |
| GPU data | `src/core/gpu_shared.h`, `shaders/include/common.glsl` |
| Loading and saving | `src/io/project_file.cpp`, `src/io/project_reader.cpp`, `src/io/old_project.cpp` (older formats) |
