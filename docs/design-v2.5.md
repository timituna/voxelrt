# Voxel engine v2.5: free drawing and groups

**Status:** draft 0.2, 2026-12-23. The editing rules are agreed (§10.1). Two technical defaults are listed in §10.2.
**Builds on:** [`design-v2.md`](design-v2.md) draft 0.2 and [`design.md`](design.md) v0.8.
**"v2.5" is a planning codename**, not a release version.

**Precedence:** each document overrides the ones before it: v2.5, then v2, then v1. This document
changes v2's design before v2 is built, so there are no old projects to convert. Anything not
mentioned here stays as v2 describes it.

---

## 1. Why this change

In v2, every voxel belongs to a model. Before drawing anything, the user has to create a model,
choose its size, and select it. Drawing stops at the model's edge. That suits making separate
objects, but it gets in the way when building a scene.

v2.5 turns the order around: **draw freely in the world first, and group voxels afterwards.**

| | v2 | v2.5 |
|---|---|---|
| Where voxels live | Inside a fixed-size model | Loose in the world, or in a group |
| Before drawing | Create, size and select a model | Nothing |
| Edges | Drawing stops at the model's bounds | None, apart from a very large world limit |
| Objects | Decided first | Made later from a selection |
| Repeated objects | Entities sharing a model | Linked copies of a group |

### 1.1 Not in v2.5

Turning groups (including 90° steps), mirroring, scaling, resampling voxel size, individual changes
to one linked copy, and export.

---

## 2. Concepts

| Term | Meaning |
|---|---|
| **Loose voxel** | A voxel in the world that belongs to no group |
| **Group** | A named object holding voxels, and optionally lights, cameras and other groups |
| **Open group** | The group being edited. New voxels go into it |
| **Closed group** | Every other group. It behaves as one solid object |
| **Linked copies** | Groups that share the same contents. Editing one changes all of them |
| **Independent copy** | A group with its own contents |

Loose voxels and groups share **one world grid**: groups always sit on whole voxels, so everything
lines up.

---

## 3. Editing rules

### 3.1 Drawing

1. **New voxels go to the open group. If no group is open, they are loose.** This holds even when
   they are drawn on or next to a closed group.
2. **Any visible surface can be drawn on**, whichever object it belongs to.
3. **Place and box fill only fill cells that look empty.** Filling a box through a house fills the
   space around it and leaves the house alone. Nothing gets hidden inside something else by accident.
4. **Where there is nothing to draw on,** the ground plane at height 0 is used, shown as a grid.
5. **Closed groups are protected.** Paint and erase skip their voxels. To change them, open the group.

v2's rule that a place or erase stroke stays on the plane of the first click still applies.

### 3.2 Opening and closing

- **Double-click** a group to open it. **Escape**, or a double-click outside it, closes it.
- A path above the viewport shows the current level, for example `Scene > House > Door`. Clicking a
  level goes back to it.
- While a group is open, everything outside it is slightly dimmed.
- Opening a linked group shows a notice such as "Editing 12 linked copies".
- Opening and closing are not undo steps, because they don't change the project.

### 3.3 Overlaps

Moving a group onto existing voxels **changes neither of them**. Both keep all their voxels, and
moving the group away shows what was underneath.

Where two objects occupy the same cell, one voxel is visible:

1. the open group, while it is open;
2. otherwise, the group that comes later in the Scene panel;
3. loose voxels come last.

Users can reorder groups in the Scene panel, like layers in an image editor. Rule 1 affects only the
editor viewport, never headless renders.

### 3.4 Merging

Grouping, ungrouping and adding voxels to a group can bring two voxels together in one cell. One
rule covers every case: **the voxel that was visible is kept.** The picture never changes because of
grouping.

---

## 4. Selecting voxels

v2 postponed voxel selection. Groups are made from selections, so it is now essential.

| Tool | Selects |
|---|---|
| **Click** | One voxel at the current level, or a whole closed group |
| **Box select** | Voxels in a box. Closed groups count when they are completely inside it |
| **Brush select** | Voxels painted over |
| **Connected** | Every voxel touching the clicked one, optionally limited to the same material |

- Shift adds to the selection and Alt removes from it.
- Only voxels at the current level can be selected: loose ones, or those directly in the open group.
- A selection can combine voxels, groups, lights and cameras.
- Box select and box fill share one gesture: drag a rectangle on a surface, then move to set the
  depth and click.

**Actions:** move, duplicate, delete, change material, group, and add to group.

**Moving selected voxels** lifts them out. They float above the scene until they are deselected, so
they can be moved several times without damaging what is underneath. On deselecting, they replace
whatever is in their cells at that level.

Selection itself is not undoable. Moving, deleting and grouping are.

---

## 5. Working with groups

| Action | Result |
|---|---|
| **Group** | The selection becomes a new group. Selected groups become groups inside it |
| **Add to group** | The selection moves into a chosen existing group |
| **Ungroup** | The contents move up one level. Inner groups stay groups. Other linked copies are not affected |
| **Move** | In whole voxels, with v2's gizmo |
| **Delete** | Removes this copy only |

- Groups can be nested to any depth. A lighthouse can contain a lamp room, which contains a light.
- A new group's origin is the bottom centre of its contents, rounded to a whole voxel. Groups can
  grow in any direction later, and the origin stays in place.
- Every action is one undo step.

### 5.1 Duplicating

| Option | Result |
|---|---|
| **Duplicate** | An independent copy |
| **Duplicate linked** | A copy that shares its contents with the original |
| **Make independent** | Turns a linked copy into an independent one |

The new copy appears next to the original, selected and ready to move.

- **Linked copies share all contents:** voxels, inner groups and lights. Each copy has its own name,
  position and visibility. There are no other differences between copies.
- **Independent means fully independent.** Inner groups are copied too, so editing a window in the
  new house never changes the old house. If the house had three linked windows, the three windows in
  the copy are linked to each other.
- A group can't contain a linked copy of itself. The editor blocks this and explains why.

### 5.2 The Blueprints panel

This replaces v2's asset panel for models. It lists every group with linked copies, plus any group
the user saves there. Dragging one into the scene places a linked copy. Saved blueprints stay in the
project even when no copy is in use. Deleting a blueprint that is in use offers to delete its copies
or make them independent.

---

## 6. Data model

### 6.1 Voxel storage

`VoxelModel`, with its fixed size, is replaced by a volume that stores only the space it uses:

```cpp
struct Chunk {                              // 32³ cells
    std::vector<uint16_t> cells;            // empty when the whole chunk is one material
    uint16_t uniform = 0;                   // material number in that case
    uint64_t occupancy = 0;                 // one bit per 8³ brick (derived)
    uint32_t filled = 0;                    // number of non-air cells (derived)
};
struct VoxelVolume {
    std::unordered_map<glm::ivec3, Chunk> chunks;   // signed coordinates; empty chunks are removed
    std::vector<glm::ivec3> dirtyChunks;            // drained by extract
};
```

- Loose voxels are one volume, owned by the scene. Each group's contents have their own volume. The
  same code handles both.
- A mixed chunk takes 64 KiB. A chunk of a single material takes almost nothing, so large solid
  boxes are cheap.
- Coordinates are signed, so a volume can grow in every direction.
- **World limit:** 8192 × 8192 voxels horizontally and 2048 vertically, centred on the origin. The
  editor shows the boundary.

### 6.2 Materials: project-wide numbers

v2 gave each model a palette of 255 materials. With voxels moving between the world and groups all
the time, every move would have to translate palette slots and could fail on a full palette.

Instead, **each voxel stores a two-byte material number that means the same thing everywhere in the
project.** Number 0 is air.

- Palettes, `SetPaletteSlot`, and the "palette full" message are removed.
- Grouping and ungrouping copy numbers unchanged.
- "Make unique" is offered for **this voxel**, **the selection**, or **this group**.
- Cells take twice the memory, which sparse storage more than makes up for in ordinary scenes.
- A project can hold up to 4096 materials. A deleted material's number is not reused while undo might
  still need it.

### 6.3 Groups

```cpp
struct EntityRecord { Uuid id; std::vector<AnyComponent> components; };

struct GroupDefinition {                    // an asset: the contents of a group
    Uuid id;
    std::string name;
    VoxelVolume voxels;
    std::vector<EntityRecord> children;     // lights, cameras, inner groups
    bool savedAsBlueprint = false;
};
struct GroupRef { Uuid definition; };       // component; replaces VoxelModelRef
```

**A group in the scene is an entity with a `Transform` and a `GroupRef`.** Linked copies are simply
several entities that refer to the same definition. An independent group is a definition with one
user, so linking needs no separate prefab system.

- A scene has the same shape as a definition: one volume plus a list of entities.
- **Expansion:** in the "derived" frame phase, each group's children are created as entities in the
  registry for that copy. They are marked as derived and are never saved. When a definition changes,
  its copies are expanded again.
- In v3 this gives each copy its own running entities, so scripts can act on every tree separately.

### 6.4 Commands

| Command | Change from v2 |
|---|---|
| `EditVolume { volume, chunk changes }` | Replaces `SetVoxels` and `ResizeModel`. Stores each touched chunk before and after, compressed, so large fills undo quickly |
| `CreateDefinition` / `DestroyDefinition` | Replace `CreateModel` / `DestroyModel` |
| Entity and component commands | Gain an owner: the scene, or a group definition |
| Material commands | Unchanged, except that `SetPaletteSlot` is gone |

Grouping, ungrouping and duplicating are transactions made of these commands. They need no commands
of their own.

---

## 7. Rendering

v2 bound one image per model, with at most 32 visible. That can't represent an open world or a
forest, so both parts are replaced. The picture itself looks the same.

### 7.1 Chunk pool

All chunks live in shared 3D images, called pages:

- A page is 512³ cells in `R16_UINT` format: 4096 chunk slots, 256 MiB. Pages are added as needed, up
  to 8.
- Every slot has the same size, so any free slot fits any chunk. This avoids the packing problems
  that made v2 reject a shared atlas.
- Each volume has a **chunk table** in a storage buffer, covering its bounds. An entry says that a
  chunk is empty, a single material, or stored in slot *n*. Single-material chunks need no slot.
- Linked copies share chunks and tables.
- When the pool is full, the editor refuses the edit with a message instead of failing.

A ray moves in three step sizes: 32 cells through empty chunks, 8 through empty bricks, then single
cells.

### 7.2 Finding objects

- Each frame, `extract` produces a flat list of visible volumes: the loose voxels plus one entry per
  group copy, at every nesting level.
- A **bounding volume hierarchy** (BVH), a tree of boxes, lets a ray skip objects it can't hit. It is
  built on the CPU and rebuilt only when something moves or changes size.
- The limit rises from 32 to **4096 visible group copies**.

```glsl
struct VolumeInstance {                          // 176 B
    mat4  localFromWorld;  mat4 worldFromLocal;  // whole-voxel translation only in v2.5
    ivec3 chunkMin;        uint tableOffset;
    uvec3 chunkDims;       uint priority;         // overlap order (§3.3)
    uint  flags;           uint _r0; uint _r1; uint _r2;   // dimmed, highlighted
};
```

The matrices stay so that later versions can turn groups freely.

**Overlaps:** the nearest hit wins. At equal distance, the higher priority wins. The distance must be
calculated from the world-space voxel boundary with the same formula for every volume; otherwise
rounding differences would make overlapping surfaces flicker.

### 7.3 Showing the selection

Selected voxels are copied into a temporary volume that is drawn with the highest priority and a
highlight. Moving a selection only moves that volume. This needs no new rendering path and never
appears in headless output.

### 7.4 Performance target

At least 30 fps at 1080p on the RTX 4080 Max-Q laptop, with 500 group copies made from 20 different
groups, on terrain of 1024 × 1024 voxels. This is a target, not a measurement. Test it with a
generated scene as soon as the chunk pool and BVH work.

---

## 8. Files

```
MyProject/
  project.vxproj          as in v2
  materials.json          every material, with its project-wide number
  scenes/main.vxscene     entities of the scene
  scenes/main.vxm         loose voxels of the scene
  groups/<uuid>.json      name and children of a group definition
  groups/<uuid>.vxm       its voxels
```

- `.vxm` now stores a list of chunks with signed coordinates and two-byte cells. Size, pivot and
  palette are gone.
- Definitions that have no copies and aren't saved as blueprints are left out when saving. Undo can
  still restore them, and the next save writes them again.
- Loading also checks that no group contains itself.
- **`.vox` import:** each MagicaVoxel model becomes a group, and repeated models become linked copies.
- v2's safe saving, versioning and autosave rules apply unchanged.

---

## 9. What this replaces in v2

| v2 | v2.5 |
|---|---|
| §4.2 palettes | Project-wide material numbers (§6.2). Materials are still shared assets |
| §4.3 model size and memory | Sparse volumes (§6.1) |
| §5.1 model and palette commands | §6.4 |
| §6.1 one image pair per model, 32 instances | Chunk pool and BVH (§7) |
| §6.4 tools edit the selected model; bounds; empty models | §3 |
| E9 asset panel for models | Blueprints panel (§5.2) |
| E14 box fill as a "should" | **Must**, and moved earlier |
| Voxel region selection "later" | **Must** (§4) |
| Decisions D13, D14, D16, D17 | Replaced |

**Unchanged:** graphics settings, launcher, saving rules, undo history, picking, the move gizmo,
stroke planes, material editing, transparency, and voxel units.

### 9.1 Milestones

M6 stays as it is. M7 to M10 keep their numbers but change content, because free drawing now comes
before objects. No dates are attached.

| Milestone | Contents | Done when |
|---|---|---|
| **M7** Projects and data | v2's M7, built on sparse volumes, group definitions and material numbers | A project survives save, quit and reopen unchanged |
| **M8** Drawing in the world | Chunk pool, picking, brushes, box fill, material editor | A terrain with a house can be drawn without creating any object |
| **M9** Selection and groups | Selection tools, groups, nesting, linked copies, Blueprints panel, BVH, move gizmo | A village of linked houses and trees meets the performance target |
| **M10** Remaining features | Transparency, autosave, `.vox` import | As in v2 |

### 9.2 Additional tests

- Group, then ungroup: the scene and the rendered image are unchanged.
- Move a group onto other voxels and away again: nothing is lost.
- Edit one linked copy: all copies change. Edit an independent copy: nothing else changes.
- Overlapping objects render the same after saving and reloading.
- Random drawing, grouping and moving, then undo everything: the project matches its starting state.

---

## 10. Decisions

### 10.1 Agreed by the team

| # | Decision |
|---|---|
| D19 | Voxels are drawn freely in the world and grouped later |
| D20 | Groups stay separate when moved onto existing voxels |
| D21 | New voxels stay loose unless a group is open |
| D22 | Groups can be duplicated as linked or independent copies |
| D23 | v2.5 is a separate document that overrides v2 |
| D24 | Closed groups are protected from paint and erase; double-click opens them (§3.1) |
| D25 | Place and box fill skip occupied cells (§3.1) |
| D26 | Overlaps follow the order in the Scene panel, with loose voxels last (§3.3) |
| D27 | Linked copies differ only in name, position and visibility (§5.1) |
| D28 | Independent copies also separate their inner groups (§5.1) |

### 10.2 Technical defaults

These stand unless the team objects.

| # | Default | Alternative |
|---|---|---|
| Q1 | Project-wide material numbers replace palettes (§6.2) | Keep palettes and translate on every move |
| Q2 | The world is limited to 8192 × 8192 × 2048 voxels (§6.1) | Unlimited, with a more complex lookup |

### ADRs to write

| ADR | Title |
|---|---|
| 0032 | Free drawing in the world, with groups made afterwards |
| 0033 | Sparse chunked volumes replace fixed-size models |
| 0034 | Group definitions; linked copies share a definition |
| 0035 | Project-wide material numbers replace palettes |
| 0036 | Chunk pool and BVH (replaces ADR-0028) |
