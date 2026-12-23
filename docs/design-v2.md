# Voxel engine v2: scene editor design document

**Status:** draft 0.2, 2026-12-22. All proposals from draft 0.1 are decided (§13).
**Builds on:** [`design.md`](design.md) v0.8, which defines v1. That document is unchanged.
**"v2" is a planning codename**, not a release version.

**Which document wins:** `design.md` is the authority on v1. It also contains an early sketch of
v2: §3.2, the v2 parts of §5–§6, §6.8, §9.1, and milestones M6–M9 in §10. **This document replaces
that sketch.** Where the two disagree about v2, follow this one. Anything not mentioned here
(frame phases, module rules, coding conventions, synchronisation) carries over unchanged.

---

## 1. Purpose

v1 is a renderer with basic editing through number fields. **v2 turns it into a scene editor:** a
user starts the program, creates or opens a project, builds a scene from voxel models with the
mouse, edits its materials, undoes mistakes, saves, and comes back to it later.

### 1.1 Goals, in order

1. **Projects are safe.** Saving and loading are reliable, and nothing is lost by accident.
2. **Scenes are built with the mouse.** Select, move, place, erase and paint in the viewport.
3. **Materials belong to the user.** Every parameter is editable and shared across models.
4. **Every project change can be undone.**
5. **Graphics options belong to the user**, in one place that later versions can extend.

### 1.2 Not in v2

| Feature | Status |
|---|---|
| Rotating models | Later, undecided. Rotation data exists (§4.1), so it isn't blocked |
| Scaling individual models or voxels | Not planned. One voxel size per project, changeable at any time (§4.4) |
| Resampling models to a finer or coarser grid | Later |
| Voxel region selection (move, copy, mirror) | Later |
| True refraction, frosted glass | Later. Prepared for in §7.3 |
| Samples per pixel, path tracing, denoising | Later. Prepared for in §3.4 |
| Export to other tools | Later |
| Other rendering backends | Later. No backend abstraction until a second one is planned |
| Physics, scripting, particles | Later (`design.md` §8) |

---

## 2. Requirements

| ID | Requirement | Priority | Milestone |
|---|---|---|---|
| E1 | Graphics settings tab with every v1 graphics option, remembered between runs | Must | M6 |
| E2 | Launcher: browse recent projects, open, create with a default scene | Must | M7 |
| E3 | Save and load projects | Must | M7 |
| E4 | Prompt before unsaved changes are discarded | Must | M7 |
| E5 | Undo/redo for every project change, including assets and materials | Must | M7, then every milestone |
| E6 | Several voxel models in a scene, up to 32 visible | Must | M8 |
| E7 | Click in the viewport to select | Must | M8 |
| E8 | Move gizmo; models snap to whole voxels | Must | M8 |
| E9 | Asset panel: create, duplicate, rename, delete, assign models | Must | M8 |
| E10 | Brushes: place, erase, paint, pick material | Must | M9 |
| E11 | Material editor, including "make unique" | Must | M9 |
| E12 | Simple transparency (§7) | Should | M10 |
| E13 | Autosave and crash recovery | Should | M10 |
| E14 | Box fill and box erase | Should | M10 |
| E15 | Import MagicaVoxel `.vox` files | Could | M10 |
| E16 | Change the project's voxel size at any time (§4.4) | Must | M7 |

**Cut order when time runs short:** E15, E14, E13, E12. A "must" is never traded for a "should".

**Performance:** at least 30 fps at 1080p on the RTX 4080 Max-Q laptop, with 20 model entities
sharing 5 models, default graphics settings and no transparent materials.

---

## 3. Graphics settings (M6)

### 3.1 One place for every option

v1's options are spread across command-line flags, shader constants and a component. v2 collects
them in plain data that the renderer receives next to `SceneView`:

```cpp
// core/settings.h
enum class RenderResolution : uint32_t { R720p, R1080p, MatchViewport };

struct RenderSettings {
    RenderResolution resolution  = RenderResolution::R720p;
    bool             reflections = false;
    uint32_t         maxSteps    = 512;     // DDA step limit per ray
};
struct DisplaySettings  { bool vsync = true; };
struct GraphicsSettings { RenderSettings render; DisplaySettings display; };
```

Each struct has a `visit()` field list, like a component. The settings tab, the settings file and
the reset button are all generated from it. The visitor needs one new hint, `Choices{...}`, for
drop-down lists.

**Rule for new renderer code:** a constant that a user could reasonably want to tune goes in
`RenderSettings`, not in the shader.

### 3.2 Settings and scene look are separate

| | Graphics settings | Scene look |
|---|---|---|
| Examples | Resolution, reflections, vsync, step limit | Sky, sun, ambient light |
| Belongs to | The user and their machine | The project |
| Stored in | `settings.json` in the user's preferences folder (`SDL_GetPrefPath`) | The scene file |
| Undoable | No. The tab has a "Reset to defaults" button | Yes |

`maxSteps` currently sits in the `Environment` component. It moves to `RenderSettings`.

### 3.3 Applying a change

The renderer compares old and new settings and does the least work needed:

| Kind of setting | Example | Cost |
|---|---|---|
| Value read by the shader each frame | `maxSteps` | None |
| Compiled into the pipeline | `reflections` | Pipeline rebuild, brief hitch |
| Changes image sizes | `resolution` | Wait for the GPU, recreate images |
| Swapchain option | `vsync` | Recreate the swapchain |

- Changing any render setting resets accumulation.
- Command-line flags override the saved settings for that run and are not saved.
- **Headless runs and golden-image tests always use the built-in defaults**, never the user's file.
- Options the GPU can't support are greyed out with a reason.
- A missing or damaged settings file means defaults and a log message, never a failure to start.

### 3.4 Room for later (do not build)

| Future setting | What it will need |
|---|---|
| Samples per pixel | A loop around `sampleRadiance()`. Cost grows linearly |
| Rendering mode: direct or path traced | Another mode of the same Vulkan renderer, not a backend |
| Bounce count, denoiser, refraction | New fields plus their shader work |

---

## 4. Data model changes

### 4.1 What v2 changes in v1's structures

v1 is built exactly as `design.md` describes. v2 then makes these changes. **Every change that
affects saved data lands in week 13, before the first save file exists**, so no file migration is
needed.

| v1 structure | v2 change | When |
|---|---|---|
| Graphics options in flags and constants | Moved to `GraphicsSettings` (§3) | M6 |
| `Environment.maxSteps` | Moved to `RenderSettings` | M6 |
| `Transform.scale` | **Removed** | M7, week 13 |
| `VoxelModel.cellSize` | **Removed**; one voxel size per project | M7, week 13 |
| Positions and distances in world units | **Stored in voxels** (§4.4). Same numbers as v1's default cell size of 1.0 | M7, week 13 |
| `VoxelModel.palette`, 16 inline materials | 255 slots that reference material assets (§4.2) | M7, week 13 |
| `VoxelModel.pivot` as a decimal position | Whole cells, so snapped models line up | M7, week 13 |
| Model capacity: power of two, 512³ default | Multiple of 32 per axis, sized to the model (§4.3) | M7, week 13 |
| `World::assets()` gives write access | Read-only; changes go through commands (§5) | M7 |
| Palette inside `gpu::ModelInstance` | Separate palette and material buffers (§6.2) | M7 |
| One voxel image, one occupancy image | One pair per model (§6.1) | M8 |
| Shadow rays return yes or no | They return a colour (§7.2) | M10 |

`Transform.rotation` stays, because the sun and cameras need it. For voxel models the inspector
hides rotation, and the renderer uses only their world position, even if a parent is rotated.

### 4.2 Materials are assets

Voxels aren't entities, so a material can't be a component on a voxel. Storing full parameters in
every voxel would also take several gigabytes for one 512³ model. Instead:

```
voxel cell (1 byte)  ─►  palette slot 1..255 of its model  ─►  material asset, shared by the project
```

```cpp
struct MaterialAsset {                 // edited, saved and shown through visit()
    glm::vec3 albedo{0.8f};            // surface colour; also the tint of transparent materials
    float     roughness    = 0.8f;
    float     metallic     = 0.0f;     // 0 = dielectric (plastic, wood, stone, glass)
    float     emission     = 0.0f;
    float     transmission = 0.0f;     // 0 = opaque, 1 = clear
    float     tintDistance = 1.0f;     // distance in voxels at which light takes the full tint
};
// In VoxelModel: slot 0 is air; a zero Uuid means "unassigned" and renders as Default.
std::array<Uuid, 256> palette{};
```

- **Shared by default.** Editing "Steel" changes every voxel in the project that uses it.
- **Make unique for this voxel:** copies the material, puts the copy in a free palette slot, and
  reassigns the clicked voxel. The paint brush can then spread it.
- **Make unique for this model:** copies the material and points the model's existing slot at the
  copy, so all of its voxels change together and other models don't.
- **Full palette:** the action is refused with a message that offers "Remove unused slots".
- A built-in **Default** material always exists and can't be deleted.
- `transmission` and `tintDistance` are in the file format from the first save. The editor hides
  them until M10 implements them.
- When a material is metallic and reflections are off, the material editor shows a hint, because
  smooth metals look dark without reflections.

### 4.3 Model size and memory

A model needs one byte per cell on the CPU and again on the GPU:

| Size | Memory, each side |
|---|---|
| 64³ | 256 KiB |
| 128³ | 2 MiB |
| 256³ | 16 MiB |
| 512³ | 128 MiB |

With v1's fixed 512³ allocation, 32 different models would need 4 GiB on each side. v2 therefore
allocates only the size a model needs, rounded up to whole 32³ chunks. **New models default to 64³
and can be up to 512³ per axis.** The "New model" dialog shows the memory cost, and the Stats panel
shows the total.

### 4.4 Voxel size and units

**Everything spatial is stored in voxels:** positions, light ranges, tint distances and camera
distances. The project's voxel size is a single number that says how large one voxel is in metres.

- **Changing it changes one number.** Models stay aligned, lights stay in place relative to them,
  and nothing is rounded. Undo restores the exact previous state.
- **The rendered image doesn't change**, because the whole scene grows or shrinks together. What
  changes is every measurement shown in metres, and later the scale that physics works at.
- The interface shows voxels, with metres alongside where useful. Camera speed is in voxels per
  second, so editing feels the same at any voxel size.
- It is set when the project is created and edited later under "Project settings". Values must be
  greater than zero.
- Code that needs metres, such as physics later, converts at its own boundary.

This does not add detail to existing models. Splitting each voxel into smaller ones means resampling
the model, which is a separate feature for later.

---

## 5. Undo and commands (M7 onward)

v1 already routes edits through commands and computes an inverse for each one. v2 adds the missing
commands and the undo history.

### 5.1 New commands

| Command | Inverse |
|---|---|
| `CreateModel`, also used for duplicate and import | `DestroyModel` |
| `DestroyModel` | `CreateModel` with the compressed contents |
| `CreateMaterial` / `DestroyMaterial` | Each other |
| `SetMaterial { id, value }` | Previous value |
| `RenameAsset { id, name }` | Previous name |
| `SetPaletteSlot { model, slot, material }` | Previous material |
| `SetVoxelSize { metres }` | Previous size |

`World` exposes assets as read-only. Only `World::apply` changes them. The renderer collects changed
chunks through `takeDirtyChunks()`.

### 5.2 Undo history

- `UndoStack` lives in `vx_core`, so it can be tested without a window or GPU.
- It stores **transactions**. One user action is one undo step, however many commands it contains: a
  brush stroke, a gizmo drag, a slider drag, or "make unique".
- During a drag, commands are applied every frame, but the transaction keeps only the first old value
  and the last new value of each component or material.
- Deleted models are kept compressed, with the same encoder the file format uses (§8.2).
- The history has a memory limit, 512 MiB by default. The oldest steps are dropped first.
- **Saving keeps the history.** Closing the project clears it.
- The project has unsaved changes whenever the current history position isn't the last saved one.

**Not undoable:** saving, opening or creating projects, graphics settings, selection, panel layout,
and moving the viewport camera. Editing a camera entity in the inspector is undoable.

### 5.3 Deleting assets that are in use

The user sees how many entities or models are affected and confirms. Then, in a single undo step:

- **Model:** entities that use it lose their `VoxelModelRef`, and the model is destroyed.
- **Material:** palette slots that use it switch to Default, and the material is destroyed.

---

## 6. Scene editing (M8 and M9)

### 6.1 Rendering several models

The shader already loops over a `ModelInstance` array in v1, with one entry. v2 fills it with up to
**32 visible instances**. For each ray it tests every instance's bounding box, runs the DDA inside
the boxes it enters, and keeps the nearest hit.

**GPU storage: one pair of 3D images per model**, bound as arrays of 32. `design.md` leaned towards
packing all models into one large image (an atlas). Separate images are simpler: creating a model
means creating an image, with no packing, fragmentation or repacking when a model grows.

- This needs one more Vulkan 1.2 feature, `shaderSampledImageArrayNonUniformIndexing`. Add it to
  device selection and `--self-test`.
- Unused array entries point at a tiny empty image, so every entry is always valid.
- Creating, resizing or removing a model image waits for the GPU and rewrites the descriptor set.
  These are rare actions, so a short hitch is fine.
- Entities that share a model share its images.
- Beyond 32 visible instances, the nearest 32 are drawn and the Stats panel shows a warning.

**Stable order:** `extract` sorts instances and lights by `Uuid`. Otherwise two models with touching
or overlapping faces could render differently after a reload, because EnTT's iteration order changes.

**Checkpoint, end of week 14:** measure 20 instances with naive loops. If the target is at risk, try
in this order: visit boxes nearest-first and stop early, cull instances per screen tile, lower the
instance limit.

### 6.2 GPU data

```glsl
struct Material {                      // 32 B, matches MaterialAsset
    vec3  albedo;       float roughness;
    float metallic;     float emission;
    float transmission; float tintDistance;
};
struct ModelInstance {                 // 160 B
    mat4  localFromWorld;  mat4 worldFromLocal;   // translation only in v2
    uvec3 dims;            uint imageIndex;        // no cell size: one voxel is one unit
    uint  paletteOffset;   uint _r0; uint _r1; uint _r2;
};
struct PickResult { uvec3 voxel; uint face; uint instance; uint hit; };
```

| Binding | Resource | Change from v1 |
|---|---|---|
| 0, 1 | Scene image, accumulation image | None |
| 2, 3 | Voxel and occupancy images | Arrays of 32 |
| 4, 5 | Scene data, point lights | `maxSteps` now comes from `RenderSettings` |
| 6 | `ModelInstance[32]` | Palette and cell size removed |
| 7 | Palettes: 256 material indices per model | New |
| 8 | `Material[1024]`, the project's materials | New |
| 9 | `PickResult[2]`, one per frame in flight | New |

Editing a material updates 32 bytes on the GPU, whichever voxels use it. A project can hold up to
1024 materials.

### 6.3 Picking

The renderer reports what is under the cursor, so the user always clicks what they see.

1. The app sends the cursor's render-image pixel with the per-frame push constants.
2. When the shader traces that pixel, it writes the first voxel hit to this frame's `PickResult`.
3. The CPU reads the result once that frame's fence has signalled, about two frames later.
4. The instance index is translated to a `Uuid` with the instance list **from that same frame**.

This replaces the full-screen pick image in `design.md` §6.8 with one small buffer. Glass counts as a
hit, so it can be selected.

### 6.4 Tools

| Tool | Click or drag |
|---|---|
| **Select / Move** | Selects the entity, shows the clicked voxel's material in the material editor, and shows the move gizmo |
| **Place** | Adds voxels of the active material on the clicked face |
| **Erase** | Removes voxels |
| **Paint** | Changes the material of existing voxels |
| **Pick material** | Makes the clicked voxel's material active |
| **Box fill / Box erase** (M10) | Drags out a box |

Entities without voxels, such as lights and cameras, are drawn as clickable icons in the viewport.

**Voxel tools edit only the selected entity's model.** Clicking another model does nothing, which
prevents accidental edits. If the model is shared, the tool panel says how many entities will change
and offers "Make model unique".

**Strokes stay on one plane.** A naive "place" stroke hits the voxels it has just added and builds
towards the camera, and "erase" drills inwards. So the first click fixes a plane, and the rest of the
stroke follows the cursor on it. Gaps from fast mouse movement are filled in. Paint follows the
surface instead, because it doesn't change the shape.

**Empty models:** there is nothing to click in an empty model, so when the ray hits nothing, Place
uses the bottom plane of the selected model's box.

**Model edges:** voxels can't be placed outside the model's size. The tool shows the boundary and
offers "Resize model". Growing automatically is left for later.

### 6.5 Move gizmo

- **ImGuizmo** draws the handles over the viewport. Only its move mode is used.
- **Models snap to whole voxels in world space.** We round the position ourselves. Lights and cameras
  move freely.
- Positions are stored in voxels as ordinary decimals, so a snapped position is a whole number.
  Snapping is an editor rule, not a storage limit, so smooth motion stays possible later.
- For a child entity, the world position is converted back to a position relative to its parent.
- Selection boxes and brush previews are drawn with ImGui lines, so the shader isn't involved.

---

## 7. Transparency (M10)

Simple transparency: light passes straight through a material and picks up its colour. There is no
bending and no blur.

### 7.1 View rays

`sampleRadiance()` is already a loop. When a ray meets a transparent surface, the loop adds that
surface's highlight and its opaque share (`1 − transmission`), then continues through.

- **Tint depends on distance:** the remaining light is `albedo ^ (distance / tintDistance)` per
  colour channel, so thicker glass is darker. Clamp `albedo` slightly above zero first.
- **Neighbouring voxels of the same material are one solid.** Only a change of material counts as a
  surface; otherwise a glass block would show its internal grid.
- **A limit on surfaces per ray**, 8 by default, is a new field in `RenderSettings`. At the limit,
  the next surface is drawn as opaque.
- With reflections on, a glass surface also gets the single reflection ray that v1 uses.

### 7.2 Shadows and ambient occlusion

Shadow rays return a colour instead of yes or no: black behind an opaque voxel, tinted behind glass,
white when clear. A red window therefore casts red light. Ambient occlusion ignores transparent
voxels.

### 7.3 Prepared for refraction

One function decides where a ray goes after a transparent surface. In v2 it returns the same
direction. True refraction later needs a refractive index on the material, a new direction from that
function, and a file version increase. The distance-based tint stays the same.

**Known limit:** where transparent models overlap each other, the tint may be slightly wrong. Glass
that only touches is fine.

---

## 8. Projects (M7)

### 8.1 Launcher

The launcher is a start screen inside the same program and window, not a separate application.

```
start ──► Launcher ──open or create──► Editor ──"Close project"──► Launcher
  └── --project <path> ──────────────────►┘
```

| Action | Behaviour |
|---|---|
| **Recent projects** | Name, path, last opened. Stored in the user's preferences folder |
| **Open other** | Folder dialog (`SDL_ShowOpenFolderDialog`), plus a text field in case the desktop has no dialog |
| **Create** | Name, location, voxel size. The target folder must be new or empty |
| **Missing project** | Greyed out, with "Locate" and "Remove from list". The launcher never deletes project files |

- **Default scene:** a ground model, a sun, a camera, scene settings and a few starter materials.
- **Voxel size** starts at the value chosen here and can be changed later (§4.4).
- `--project <path>` skips the launcher, for development and testing.
- `--headless` never shows it. Without a project it renders v1's built-in scene, so existing golden
  tests keep working.
- While the launcher is open, no scene exists and nothing is ray traced.

A `Session` object owns everything tied to an open project: the World, its assets, the undo history
and the path. Opening a project builds a complete new `Session` and swaps it in only if loading
succeeded, so a failed load never damages what was open.

### 8.2 Files

A project is a folder. It holds shared assets and its scenes. The format allows several scenes, but
the v2 interface handles one.

```
MyProject/
  project.vxproj          JSON: format version, name, voxel size, asset list, scene list
  materials.json          JSON: every material, by Uuid
  scenes/main.vxscene     JSON: entities and their components
  models/<uuid>.vxm       binary: one file per model
  .recovery/              autosave (M10)
```

- JSON is written and read through `visit()`, so new component fields need no extra code.
- Model files are named by `Uuid`, so renaming an asset never moves files.
- **`.vxm`:** identifier, version, size, pivot, palette (used slots only), then the non-empty 32³
  chunks, run-length encoded, little-endian. The encoder lives in `vx_core`, because undo uses it
  too. `vx_io` handles the files.
- **Every file has a version number.** Newer versions are refused with a clear message. Older ones
  are upgraded in one place in the code.

### 8.3 Saving safely

1. Write every changed file under a temporary name.
2. Only when all of them succeeded, rename them over the old files, with `project.vxproj` last.
3. Remove model files that no longer belong to the project.

If the disk fills up or a write fails, the previous save is still intact. A crash during the short
rename step could still mix old and new files. Autosave covers that case once M10 lands.

Closing the project, opening another one, or quitting with unsaved changes asks: Save, Discard or
Cancel.

### 8.4 Loading damaged projects

Loading checks every size, index and reference, and never crashes.

| Problem | Result |
|---|---|
| Unreadable project or scene file | Loading fails with a message; back to the launcher |
| Missing or damaged model file | The entity stays, without a visible model. A warning lists the file. Its reference is kept on the next save |
| Unknown material reference | Default is used, with a warning |

### 8.5 Autosave (M10)

Every 3 minutes, if there are unsaved changes and no drag is in progress, the project is written to
`.recovery/` with the normal save code. A successful save or a clean exit removes it. If a newer
recovery copy exists when a project opens, the user chooses which version to load.

### 8.6 `.vox` import (M10, first to cut)

This is file import only, not integration with MagicaVoxel. Models become model assets, colours
become material assets, and placed objects become entities.

- A `.vox` palette has at most 255 usable colours, so it fits our palette without loss.
- MagicaVoxel uses a different up axis, so axes are swapped on import.
- Its rotated objects are imported as separate, already rotated models, because our models don't
  rotate.
- Scenes with more than 32 objects import with a warning about the visible limit.
- The whole import is one undo step.

---

## 9. Modules and libraries

Module rules from `design.md` §4.2 stay in force. What each module gains:

| Module | Gains |
|---|---|
| `vx_core` | Settings structs, material assets, new commands, `UndoStack`, model encoder |
| `vx_render` | Multi-model tracing, picking, transparency, applying `RenderSettings` |
| `vx_present` | Folder dialog, preferences path, vsync at runtime |
| `vx_editor` | Launcher screen, settings tab, tools, gizmo, asset panel, material editor |
| `vx_io` | Project, model and settings files; `.vox` import |
| `vx_app` | `Session`, switching between launcher and editor |

`vx_editor` never touches files. The launcher and menus return requests such as "open this path",
and `vx_app` carries them out.

| New library | Module | Used for | Needed from |
|---|---|---|---|
| nlohmann/json | `vx_io`, private | Settings, project and scene files | M6 |
| ImGuizmo | `vx_editor`, private | Move gizmo | M8 |
| ogt_vox | `vx_io`, private | `.vox` import | M10, only if built |

Pin ImGuizmo to a version that builds against our pinned ImGui docking version. Check this in week
13, not week 16.

---

## 10. Milestones

Weeks continue from v1, which ends in week 12. **If v1 finishes late, these weeks move with it** and
the cut order in §2 applies. Every milestone also has to be free of Vulkan validation messages.

| Weeks | Milestone | Done when |
|---|---|---|
| 13 | **M6** Graphics settings | Every v1 graphics option is in the tab, works while running, and survives a restart |
| 13–15 | **M7** Projects, undo, material data | Create a project, change it, undo, save, quit, reopen: the scene is identical |
| 16–18 | **M8** Scene editing | A 20-model scene can be built with the mouse and meets the performance target |
| 19–20 | **M9** Voxel and material editing | A 50-step session mixing all edit types can be fully undone and redone. **All must-haves are done** |
| 21–22 | **M10** Should-haves | E12–E14 work or have been cut on purpose. **Feature freeze** |
| 23–26 | Testing and buffer | Bug fixes only |

### 10.1 Who does what

| Weeks | Renderer owner | Editor owner | Platform owner |
|---|---|---|---|
| 13 | Apply settings at runtime | Settings tab; data changes in §4.1 | Settings file; file format |
| 14–15 | Multi-model rendering, week 14 measurement | New commands, undo history | Save/load, launcher, project settings |
| 16–18 | Finish multi-model, picking | Tools framework, select, move gizmo | Asset panel |
| 19–20 | Start transparency | Brushes | Material editor |
| 21–22 | Finish transparency | Box fill/erase | Autosave, then `.vox` |

**Two handovers to protect:**

- **End of week 13:** the data changes in §4.1 must be merged. Saving and multi-model rendering both
  depend on them. This makes week 13 the editor owner's tightest week; if it slips, finish the data
  changes before the settings tab.
- **End of week 16:** picking must work, because selection and all brushes depend on it.

---

## 11. Testing

| Test | What it proves | From |
|---|---|---|
| Apply a command, then its inverse, for every command | Undo restores the exact state | v1, extended in M7 |
| Random sequence of commands, undo all, redo all | Commands work in combination | M7 |
| Save, load, compare the World and the rendered image | Nothing is lost or reordered | M7 |
| Load truncated and randomly damaged files | Bad files never crash the app | M7 |
| Change the voxel size: the image stays identical, and undo restores the exact value | Spatial data is stored in voxels everywhere | M7 |
| Simulate a failed write during save | The previous save survives | M7 |
| Golden images: several models, overlaps, shared models | Multi-model rendering is correct | M8 |
| Golden images: glass thickness, glass shadows, glass next to glass | Transparency is correct | M10 |

All of these run in CI without a dedicated GPU, using lavapipe for the images. Keep one small sample
project per file version in the repository, so old projects are always tested.

---

## 12. Risks

| Risk | Impact | Response |
|---|---|---|
| v1 finishes late | Less time for v2 | Weeks move with v1; cut order in §2; four buffer weeks |
| 20 models are too slow | M8 misses its target | Measure in week 14, not week 18; fallbacks in §6.1 |
| M7 is overloaded | Everything after it slips | Data changes first; the launcher can start as a plain list |
| A project gets corrupted | Users lose work and trust | Safe saving, damage tests, versioned files |
| An edit bypasses commands | Undo and unsaved-change detection break | Read-only assets, `const World&` in the editor, review rule |
| 32 visible objects feels too few | Scenes feel small | Accepted for v2. Put related objects in one model. An acceleration structure comes later |
| Transparency costs too much | Frame rate drops in scenes with glass | Surface limit is a setting; opaque scenes shouldn't pay for it |

---

## 13. Decisions

| # | Decision |
|---|---|
| D1 | v2 is a scene editor. "Finished renderer" is no longer a goal |
| D2 | The graphics settings tab is the first v2 milestone |
| D3 | The launcher is a start screen in the same program |
| D4 | Projects are folders with shared assets. The format allows several scenes, the interface handles one |
| D5 | Materials are shared assets, referenced through a palette of up to 255 slots |
| D6 | Every project change is undoable, including asset actions |
| D7 | One voxel size per project, changeable at any time. No scaling of single models, no model rotation controls |
| D8 | Models snap to whole voxels |
| D9 | Simple transparency now, designed so refraction can follow |
| D10 | Reflections stay off by default and become a user setting |
| D11 | `.vox` support is import only, at the lowest priority. No export |
| D12 | v1 is not changed. v2 makes the changes in §4.1 |
| D13 | One GPU image pair per model, not a shared atlas (§6.1) |
| D14 | New models are 64³ by default, up to 512³ per axis (§4.3) |
| D15 | Spatial data is stored in voxels, so changing the voxel size changes one number (§4.4) |
| D16 | Voxel tools edit only the selected model (§6.4) |
| D17 | Placing voxels outside a model's bounds is blocked; the tool offers to resize the model (§6.4) |
| D18 | Place and erase strokes stay on the plane of the first click (§6.4) |

### ADRs to write

| ADR | Title |
|---|---|
| 0025 | Graphics settings are per-user data, separate from the scene |
| 0026 | Materials are shared assets referenced through palettes |
| 0027 | One changeable voxel size per project; spatial data stored in voxels; no scale |
| 0028 | One 3D image pair per model (changes ADR-0016) |
| 0029 | Picking through a small result buffer |
| 0030 | Project folder format and safe saving |
| 0031 | Transparency: straight rays with distance-based tint |
