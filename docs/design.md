# Voxel ray-tracing engine — design document

**Status:** draft v0.8 — entity–component world model (EnTT), asset/entity split, command-only
writes, explicit frame phases, 6-month plan through v2 (ADR-0018 – 0024). Builds on v0.7
(Vulkan-only renderer). **M0 repo skeleton landed 2026-12-06** (`voxel-app/`); the M0.1 follow-up
(§10) drops CUDA and adds the dependencies.
**Supersedes:** v0.7. The CUDA-era interop research in [`interop-research.md`](interop-research.md)
is archived.
**Working title:** TBD, directory `voxel-app/` (neutral, rename later).

### Stage codenames (planning only)

"v1" and "v2" are **internal planning stages, not release versions.** Releases will follow normal
version numbering, decided separately.

| Stage | Meaning | Target |
|---|---|---|
| **v1** | Feature-complete **renderer**: Vulkan compute ray tracing, ECS world, GUI editing by fields | End of week 12 |
| **v2** | Finished **renderer + voxel modelling application**: save/load, undo/redo, mouse picking and brushes, multi-model scenes, assets | Feature freeze end of week 22; weeks 23–26 test, debug, buffer |
| **later** | **Game-engine ambition**, not committed: physics, scripting, particles, path tracing, Windows, hybrid raster | Not in the 6-month plan; the architecture must not block it (§8) |

### What changed since v0.7

| Area | v0.7 | v0.8 |
|---|---|---|
| World model | `Instance` with one `InstanceKind` + per-kind arrays | **Entities with components (EnTT)**; an entity can combine any components (§5.1) |
| Voxel data | Grid owned by the instance | **Assets**: `VoxelModel` in an `AssetRegistry`, referenced by `AssetHandle` (§5.2) |
| Writes to the world | Editor commands | **Commands are the only intent-driven write path**, invertible from day one, keyed by persistent ids (§5.4) |
| Frame structure | Loop in `main.cpp` | **Ordered phases**; no global event bus (§4.1, §4.5) |
| Properties panel / serialization | Unspecified | One **`visit()` field list per component** drives the inspector, save/load and future script bindings (§5.5) |
| Coding style | Implicitly OOP | **OOP for services, plain data for things** (§4.4) |
| Scope after v1 | Physics next | **v2 = modelling app** (save/load, undo, picking, brushes, multi-model). Physics and scripting move to "later" |
| Schedule | Optimistic per-milestone estimates | Planned durations with learning margin, 26 weeks total (§10) |

---

## 1. Purpose

A voxel rendering and modelling engine where **Vulkan does all GPU work** (ray tracing in compute
shaders and display), **SDL3 owns the window and input**, and the **CPU owns an entity–component
world model** that every other part reads from. A three-person team builds it incrementally on top of
a walking skeleton, within **six months**.

The product goal is a complete **voxel renderer + modelling application** (v2). Turning it into a
game engine is an ambition, not a requirement, but no decision in v1/v2 may make that impossible.
This document marks those decisions explicitly ("door kept open").

The core bets:

1. *The hard parts are the voxel ray tracer and the world model.* Every Vulkan feature is introduced
   only when a milestone needs it; boilerplate goes to vk-bootstrap and VMA.
2. *Extensibility comes from a few data rules, not from frameworks.* An ECS world, assets by handle,
   commands as the only write path, ordered frame phases and one field-reflection convention keep
   save/load, undo, scripting and physics possible. Event buses, plugin systems and job systems are
   deliberately not built.

### 1.1 Why Vulkan only (and what we knowingly give up)

Reasons (ADR-0011):

- **One open, widely supported, specialised API.** Linux, Windows, NVIDIA, AMD and Intel are reached
  with the same code.
- **Right tool for the job.** Display needs Vulkan anyway. Doing compute in a second API meant paying
  for interop, a second toolchain and two sets of synchronisation rules.
- **Simpler development.** No interop, no device-UUID matching, no exported memory or semaphores. A
  frame is one command buffer on one queue.
- **Validation layers cover the render path**, including synchronisation validation.

What we give up:

| Lost | Replacement |
|---|---|
| CUDA C++ in kernels (templates, shared host/device functions, recursion, pointers) | GLSL: C-like, no recursion, no pointers. Shared *data layouts* via `gpu_shared.h` (§5.6) |
| Nsight Compute, `cuda-gdb`, kernel `printf`, compute-sanitizer | Nsight Graphics, RenderDoc, `GL_EXT_debug_printf`, GPU-assisted + synchronisation validation |

Performance is roughly neutral: a DDA voxel tracer is limited by memory coherence and ray divergence,
which don't depend on the API.

### 1.2 Non-goals (v1 and v2)

- No hardware ray tracing (`VK_KHR_ray_query` / RT pipelines); software DDA in compute.
- No CPU renderer of any kind.
- No custom graphics pipelines, vertex/fragment shaders, render passes or framebuffers. The only
  graphics pipeline is ImGui's.
- No async-compute queue, no multi-queue, no bindless / descriptor indexing (revisit at M8, §6.7).
- No physics, particles, scripting, audio, networking, animation (later; designed for in §8).
- No global event bus, plugin system, job system or asset hot-reload pipeline.
- No multi-GPU. **No Windows build** unless the week 23–26 buffer allows (§7.2).
- No Monte-Carlo noise / denoiser.

---

## 2. Team and workstreams

Three people. Roles keep their old names for continuity, but physics is no longer in the 6-month
plan, so the "physics owner" becomes the **platform owner**: GPU context, display, then persistence.

| Workstream | Owns | First task | Person |
|---|---|---|---|
| **core** (shared) | `src/core/`: ECS components, World, commands, AssetRegistry, `visit()` reflection, `gpu_shared.h` | Land the headers in §5 as code | Editor owner; renderer owner reviews `gpu_shared.h`, platform owner reviews assets |
| **gpu** (shared) | `src/gpu/`: vk-bootstrap device, VMA, upload ring, shader loading, frames in flight, timestamps, headless readback | **Headless compute dispatch → readback** | Platform owner; renderer owner pairs on the headless path |
| **render** | `src/render/` + `shaders/`: extract, compute pipeline, descriptor set, DDA, shading, accumulation; v2: pick buffer, multi-model | GLSL include files (DDA, BRDF, sky, AgX) in week 1 | Renderer owner |
| **display** | `src/present/`: SDL3 window/input, swapchain, ImGui backends, submit/present | Window clear colour via vk-bootstrap swapchain | Platform owner |
| **editor** | `src/editor/`: panels, inspector over `visit()`, camera controls, voxel tools; v2: undo stack, brushes | Instance tree + inspector over the ECS | Editor owner |
| **io** | `src/io/`: PNG/PPM (v1); scene + model files, `.vox` import (v2) | `writePng` | Platform owner (v2 persistence), editor owner (v1 PNG) |
| **app** (integrator) | `src/app/main.cpp`: flags, frame phases, wiring | Phase loop (§4.1) | Editor owner (single writer) |

Why this ordering:

- **`core` and `vx_gpu` headless land first**; they are everyone's dependency. The renderer owner
  writes GLSL includes and the editor owner writes the ECS + inspector before either lands.
- **The editor can be built without any rendering.** The ECS, commands and inspector are plain C++
  and testable headless.
- **Platform owner moves to persistence at v2** (M6), which is mostly `vx_io` + asset registry work,
  while the editor owner builds undo/picking/brushes and the renderer owner builds multi-model
  rendering. Three parallel v2 tracks with little overlap.

Rule: `main.cpp` has exactly one owner. Others add a CLI flag + a construction call; the integrator
merges. Nobody else edits the loop.

---

## 3. Requirements

### 3.1 Functional — v1 (renderer)

| ID | Requirement | Notes |
|---|---|---|
| F1 | Entities in a scene | Components: Name, Transform, Hierarchy, VoxelModelRef, Camera, SunLight, PointLight, Environment, Disabled (§5.1). Persistent ids. |
| F2 | Entity tree in GUI | Add / delete / rename / reparent / select / enable-disable; inspector for the selection, generated from `visit()` |
| F3 | Voxel model, default 512³ | Resizable; 16 materials per model palette; sparse content allowed |
| F4 | Voxel editing via GUI fields | Place / delete a voxel at integer (x, y, z) with a material. Picking is v2 |
| F5 | Interactive camera | Fly camera (WASD/QE + right-drag look) driving the `ActiveCamera` entity |
| F6 | Vulkan compute ray-traced view | Primary rays, DDA + coarse occupancy skip, Lambert + GGX, sun + analytic sky, hard sun shadows, 1-ray AO, progressive accumulation. No Monte-Carlo noise |
| F7 | Vulkan display | Rendered image in a GUI viewport, upscaled to the window |
| F8 | Render resolution control | 720p / 1080p / "match viewport", decoupled from window size |
| F9 | Resizable window | Swapchain recreation, correct aspect, validation-clean |
| F10 | Performance | ≥ 30 fps at 1080p render res on the dev laptop (RTX 4080 Max-Q), by GPU timestamps |
| F11 | Headless mode | `--headless out.png` renders with Vulkan but without a window |
| F12 | Software-Vulkan support | Runs (slowly) on Mesa lavapipe; used for golden-image CI and GPU-less development |
| F13 | All world edits are commands | Every edit from the GUI is a `Command` with a computed inverse (undo UI comes in v2) |

### 3.2 Functional — v2 (modelling application)

| ID | Requirement | Notes |
|---|---|---|
| G1 | Save / load scenes | Project = scene file (JSON) + voxel model files; format has a version field from day one |
| G2 | Voxel model files | Own binary `.vxm` (chunked, empty chunks skipped, RLE). **Stretch:** MagicaVoxel `.vox` import |
| G3 | Undo / redo | Command inverses on a stack; a brush stroke or multi-edit is one transaction |
| G4 | Mouse picking | Click the viewport to select an entity and get voxel + face under the cursor (GPU pick buffer, §6.8) |
| G5 | Voxel brushes | Place on face, erase, paint material, box fill / box erase; preview highlight |
| G6 | Multi-model scenes | Several voxel-model entities with full transforms rendered together (brute force up to 32 visible models) |
| G7 | Asset panel | List models in the project; create / duplicate / rename / delete; assign to entities |
| G8 | Robustness | Unsaved-changes prompt; load errors reported, never crash; autosave to a recovery file |

### 3.3 Non-functional

- **Platform:** Linux (Fedora 45 + Ubuntu 24.04). Windows designed-for (§7.2).
- **GPU:** any Vulkan 1.3 device with the features in §7.1; no vendor-specific extensions on the
  required path. Performance target: the team's NVIDIA laptops.
- **Modularity:** each module is one CMake target; removing an optional module leaves the app
  building.
- **`core` is plain C++ plus glm and EnTT.** No Vulkan/SDL/ImGui/VMA/file-format libraries in `core`
  headers.
- **Validation-clean:** any validation-layer message is a bug; sync validation in CI.
- **Deterministic rendering:** same scene + camera + resolution + device → bit-identical image.
- **Data rules (§4.4, §5):** components are plain data; cross-references by persistent id or handle,
  never raw pointers; all intent-driven writes are commands.
- **Startup < 1 s** for a default scene; loading a 512³ model < 2 s.

### 3.4 Out of scope for v1/v2 (but designed for)

Physics; particles; scripting; audio; animation; networking; multi-viewport; denoisers; path
tracing; hardware ray query; sparse voxel octree / brick *storage*; GPU rasterization; Windows build;
asset streaming.

---

## 4. Architecture

### 4.1 Frame phases

The app runs the frame as a fixed, ordered list of phases. **When something happens is decided by
its position in this list, not by who subscribed to what.** Later stages insert phases; they don't
reorder existing ones.

```
 1. platform     SDL3 events → ImGui IO; window/resize requests
 2. ui           ImGui::NewFrame; editor panels read the World (const) and *emit* Commands
 3. commands     World::apply(cmd) for each queued Command → inverse pushed to undo stack (v2)
                 → chunk dirty marks, entity created/destroyed notifications (§4.5)
 4. [scripts]    later: scripts read the World and emit Commands (applied in phase 3 next frame)
 5. [simulation] later: fixed-step accumulator; physics writes simulated state directly (§8.1)
 6. derived      transform propagation: Hierarchy + Transform → WorldTransform
 7. extract      render::extract(World) → SceneView (plain data) + taken dirty-chunk lists
 8. render       record: upload dirty chunks → dispatch trace.comp → ImGui → submit → present
```

Ownership of mutable state:

- **Intent** (user edits, later script actions) changes the World **only through Commands**, in
  phase 3. That is what makes undo, save/load replay, and a scripting API possible.
- **Derived data** (WorldTransform, occupancy) is written by its own system in its own phase and is
  never saved or undone.
- **Simulated state** (later: physics) is written by the simulation phase directly; it is not undoable
  user intent (§8.1).
- **Rendering only reads.** It sees the ECS in exactly one function, `extract`.

### 4.2 Modules and dependency rules

```
            ┌────────────────────────── app ───────────────────────────┐
            │       (flags, frame phases, wiring; owns main.cpp)       │
            └──┬──────────┬───────────┬───────────┬──────────┬─────────┘
               │          │           │           │          │
            editor     render      present       io      [sim, script]
               │          │           │           │       (later)
               │          └─────┬─────┘           │          │
               │               gpu                │          │
               └────────────────┴───────┬─────────┴──────────┘
                                        ▼
                                       core            ◄── std + glm + EnTT only
```

| Target | May include | Must not include |
|---|---|---|
| `vx_core` | std, **glm**, **EnTT** | Vulkan, SDL3, ImGui, VMA, vk-bootstrap, stb, JSON, Jolt |
| `vx_gpu` | Vulkan, vk-bootstrap (PRIVATE), VMA, `vx_core` (math/shared layouts only) | SDL3, ImGui, ECS headers |
| `vx_render` | `vx_gpu`, Vulkan, `vx_core` | SDL3, ImGui, file libraries; **ECS headers only in `extract.cpp`** |
| `vx_present` | `vx_gpu`, Vulkan, SDL3, Dear ImGui + backends, `vx_core` | `vx_render`, VMA calls, ECS writes |
| `vx_editor` | Dear ImGui, `vx_core` | Vulkan, SDL3, VMA, file libraries |
| `vx_io` | stb, nlohmann/json, ogt_vox (all PRIVATE), `vx_core` | everything GPU/GUI |
| `vx_sim`, `vx_script` (later) | Jolt / Lua+sol2, `vx_core` | Vulkan, SDL3, ImGui |
| `vx_app` | all public module headers | — |

Notes: vk-bootstrap never leaves `vx_gpu`'s `.cpp` files; only `vx_gpu` calls `vma*`. `vx_present`
does not link `vx_render`; the app passes the scene image view across. `vx_editor` has no SDL: input
comes through ImGui IO. **`vx_editor` never mutates the World**; it only emits Commands. That is
enforced by giving it `const World&`.

### 4.3 Module/person map

`core`+`editor`+`app` → editor owner; `render` + `shaders` → renderer owner;
`gpu`+`present`+`io` → platform owner. Contract changes to `core` headers, and any change to
`gpu_shared.h`, component definitions or the Command set, need one other owner's review.

### 4.4 Coding conventions: services are classes, things are data

Data-oriented design here means one thing: **the data that many loops touch is stored as plain
arrays of plain structs, and processed in batches.** It does not mean avoiding classes.

| Kind of code | Style | Examples |
|---|---|---|
| **Services**: exist once, own resources | Classes with RAII, private state, no inheritance hierarchies unless two real implementations exist | `gpu::Context`, `render::Renderer`, `present::Display`, `AssetRegistry`, `UndoStack` |
| **Things**: there are many of them | Plain structs, no virtual functions, no `update()` methods, no owning pointers; stored in ECS pools or `std::vector` | Components, voxel cells, chunks, commands, GPU structs |
| **Logic over things** | Free functions ("systems") that take a view/span and process all items | `propagateTransforms(registry)`, `extract(world)`, `applySetVoxels(model, edits)` |

The five rules every PR is reviewed against:

1. **Components and assets are plain data.** No behaviour, no virtuals, no raw pointers to other
   objects.
2. **Reference by id or handle, never by pointer.** Entities by `Uuid` in persistent data,
   `entt::entity` only in transient code; assets by `AssetHandle`. Pointers obtained from a handle
   live for one function call.
3. **Write functions over batches.** Take a view, span or whole array; avoid per-item virtual calls.
4. **Keep hot data dense.** Voxel cells stay a flat byte array; GPU structs are scalar-layout POD.
5. **Measure before optimising layout.** At hundreds of entities, layout is not the bottleneck; the
   GPU and the voxel volume are.

### 4.5 Events: commands and queues, no event bus

There is no global publish/subscribe bus. Callbacks that fire immediately from anywhere make control
flow invisible and ordering a source of bugs.

- **Intent** travels as **Commands** (§5.4), queued by the UI (later scripts) and applied in phase 3.
- **Notifications** that genuinely need fan-out are **typed queues drained at a fixed phase**. v1/v2
  need only: dirty voxel chunks (per model, drained by `extract`), and `EntityDestroyed` (drained by
  the editor to clear the selection). Use `entt::dispatcher` with `enqueue` + `update` at the end of
  phase 3; never `trigger` (immediate).
- **EnTT construct/destroy signals** (`on_construct`, `on_destroy`) are allowed only inside `core`,
  for bookkeeping such as the `Uuid → entity` index.

New queue types need an entry in this section and a named drain phase.

---

## 5. Core data model (the shared contract)

### 5.1 Entities and components (`core/components.h`)

The world is an `entt::registry`. An entity is an id; everything about it is a component. Library
choice: **EnTT** (header-only, MIT, sparse-set storage), pinned via FetchContent, ADR-0018.

```cpp
namespace vx {
using Entity = entt::entity;               // runtime only; never saved, never in commands
struct Uuid { uint64_t hi = 0, lo = 0; };  // persistent identity; hex in files and UI

// ---- identity and hierarchy (every entity has PersistentId + Name) --------------
struct PersistentId { Uuid value; };
struct Name         { std::string value; };
struct Hierarchy    { Uuid parent{}; uint32_t order = 0; };   // zero parent = root

// ---- spatial --------------------------------------------------------------------
struct Transform      { glm::vec3 position{0.0f}; glm::quat rotation{1, 0, 0, 0}; float scale = 1.0f; }; // local
struct WorldTransform { glm::mat4 worldFromLocal{1.0f}; };    // derived (phase 6); never saved
struct Disabled       {};                                      // tag: excluded from extract

// ---- content --------------------------------------------------------------------
struct VoxelModelRef { Uuid model; };                // asset by persistent id; resolved to a handle at extract
struct Camera        { float fovY = 1.0472f; float maxDistance = 2000.0f; };
struct ActiveCamera  {};                              // tag; exactly one entity
struct SunLight      { glm::vec3 color{1.0f}; float intensity = 3.0f; };          // direction = −Z of WorldTransform
struct PointLight    { glm::vec3 color{1.0f}; float intensity = 1.0f; float range = 10.0f; };
struct Environment   { glm::vec3 skyTop{}, skyBottom{}; float ambient = 0.2f; uint32_t maxSteps = 512; }; // one "Scene settings" entity

// The list of component types that are saved, undoable and shown in the inspector.
using AnyComponent = std::variant<Name, Hierarchy, Transform, Disabled, VoxelModelRef,
                                  Camera, ActiveCamera, SunLight, PointLight, Environment>;
}
```

Why these shapes:

- **Composable.** A "lamp" is Transform + VoxelModelRef + PointLight. A later physics prop is the
  same entity plus a `RigidBody`. Nothing in v1 has to change to allow that (door kept open).
- **Persistent references use `Uuid`**, not `entt::entity`, because entity values change across
  save/load and across undo of a delete. `World` keeps a `Uuid → Entity` index (maintained with
  `on_construct`/`on_destroy` on `PersistentId`).
- **Tags are empty components** (`Disabled`, `ActiveCamera`). Systems filter with
  `view<...>(entt::exclude<Disabled>)`.
- **Editor-only state stays out of the World** (selection, panel layout, tool settings). The World
  holds what is saved.

### 5.2 Assets (`core/assets.h`)

Voxel data is an **asset**, separate from the entities that use it, so many entities can share one
model and models can be loaded, saved and later streamed without touching the world model (ADR-0019).

```cpp
template <class T> struct AssetHandle { uint32_t index = ~0u; uint32_t generation = 0; };

struct ChunkCoord { uint32_t x, y, z; };      // in units of kEditChunk

struct VoxelModel {
    // Capacity fixed at allocation (power of two per axis); logical dims <= capacity.
    // Index: x + capX * (y + capY * z).
    std::vector<uint8_t> cells;               // 0 = air, 1..15 = palette index
    std::vector<uint8_t> occupancy;           // one byte per kBrick³ brick (derived)
    glm::uvec3 capacity{0}, dims{0};
    float      cellSize = 1.0f;               // model space; placement comes from the entity Transform
    glm::vec3  pivot{0.0f};                   // model-space origin offset
    std::array<gpu::Material, kMaterialCount> palette{};
    std::vector<ChunkCoord> dirtyChunks;      // drained by extract
};

struct AssetInfo {
    Uuid id; std::string name;
    std::filesystem::path source;             // empty = not yet saved
    bool modified = false;
};

class AssetRegistry {                         // a service: one per World
public:
    AssetHandle<VoxelModel> create(VoxelModel, AssetInfo);
    AssetHandle<VoxelModel> find(Uuid) const;                 // invalid handle if absent
    VoxelModel*       get(AssetHandle<VoxelModel>);           // nullptr if stale; do not store
    const AssetInfo*  info(AssetHandle<VoxelModel>) const;
    void              destroy(AssetHandle<VoxelModel>);
    template <class F> void forEach(F&&) const;               // asset panel, save
};
```

- Handles are generational: a destroyed slot bumps its generation, so stale handles return `nullptr`
  instead of dangling.
- v1 has exactly one model asset in practice; the data model already supports many (v2 G6).
- Loading and saving assets is `vx_io`'s job (v2); `core` never touches files.
- **Door kept open:** other asset types (textures, sounds, scripts, meshes) become further
  `AssetHandle<T>` stores in the same registry.

### 5.3 The World service (`core/world.h`)

```cpp
class World {
public:
    const entt::registry& registry() const;     // read access for everyone
    AssetRegistry&        assets();
    const AssetRegistry&  assets() const;
    Entity                find(Uuid) const;     // entt::null if absent

    ApplyResult apply(const Command&);          // phase 3; the only intent-driven write path

    // Derived-data and (later) simulation systems only; never the editor.
    entt::registry& registryForSystems();

    entt::dispatcher& events();                 // §4.5 queues
};
```

### 5.4 Commands (`core/commands.h`)

Every intent-driven change is a `Command`. Every command computes its **inverse** when applied, from
day one, even though the undo UI arrives in v2 (ADR-0020).

```cpp
struct VoxelEdit { uint16_t x, y, z; uint8_t material; };   // material 0 = erase

struct CreateEntity    { Uuid id; std::vector<AnyComponent> components; };
struct DestroyEntity   { Uuid id; };                         // inverse = CreateEntity with a full snapshot
struct SetComponent    { Uuid id; AnyComponent value; };     // adds or replaces; inverse = old value or Remove
struct RemoveComponent { Uuid id; std::size_t type; };       // AnyComponent index
struct SetVoxels       { Uuid model; std::vector<VoxelEdit> edits; };   // inverse = previous values
struct ResizeModel     { Uuid model; glm::uvec3 dims; };     // inverse stores removed cells

using Command = std::variant<CreateEntity, DestroyEntity, SetComponent,
                             RemoveComponent, SetVoxels, ResizeModel>;

struct ApplyResult { bool ok; std::string error; Command inverse; };
```

- Commands refer to entities and assets by **`Uuid`**, so an inverse stays valid after the entity was
  deleted and recreated.
- `apply` validates (bounds, material range, ids exist) and reports errors to the GUI; it never
  partially applies.
- `SetVoxels` updates cells, occupancy and dirty chunks in one place, so every voxel change, whether
  from the field editor, a brush or a later script, goes through the same code.
- **Transactions (v2):** the undo stack groups the commands between `begin()` and `end()` (one brush
  stroke, one multi-select delete) into one undo step.
- **Door kept open:** scripts and network replication emit/replay the same Commands.

### 5.5 Field reflection: one `visit()` per component (`core/reflect.h`)

Each component lists its fields once. Every feature that needs to walk fields uses that list:

```cpp
template <class V> void visit(Transform& c, V& v) {
    v("position", c.position);
    v("rotation", c.rotation);
    v("scale",    c.scale, Range{0.001f, 1000.0f});
}
template <class V> void visit(PointLight& c, V& v) {
    v("color", c.color, Color{});
    v("intensity", c.intensity, Range{0.0f, 100.0f});
    v("range", c.range, Range{0.0f, 1000.0f});
}
template <class T> constexpr std::string_view componentName();   // "Transform", ...
```

| Visitor | Stage | Does |
|---|---|---|
| `InspectorVisitor` | v1 | Draws an ImGui widget per field; on change emits `SetComponent` (one undo step per drag, v2) |
| `JsonWriter` / `JsonReader` | v2 | Scene save/load, generically over `AnyComponent` |
| Script binder | later | Exposes fields to Lua (§8.2) |

Hand-written, about five lines per component, no library and no macros. Adding a component = struct +
`visit` + an entry in `AnyComponent`; the inspector and save/load then work automatically (ADR-0022).

### 5.6 CPU↔GPU shared layouts (`core/gpu_shared.h`)

Unchanged from v0.7 except for the multi-model additions marked v2. Struct layouts and constants are
defined once and included by both C++ and GLSL; all buffer and push-constant blocks are
`layout(scalar)` (`scalarBlockLayout`, Vulkan 1.2 feature), so `vec3` packs like glm, and
`static_assert`s make mismatches compile errors.

```glsl
#ifndef VX_GPU_SHARED_H
#define VX_GPU_SHARED_H
#ifdef __cplusplus
  #include <cstdint>
  #include <glm/glm.hpp>
  namespace vx::gpu {
  using vec2 = glm::vec2; using vec3 = glm::vec3; using vec4 = glm::vec4;
  using uvec3 = glm::uvec3; using mat4 = glm::mat4; using uint = std::uint32_t;
  #define VX_CONST inline constexpr
#else
  #define VX_CONST const
#endif

VX_CONST uint kMaterialCount  = 16u;
VX_CONST uint kEditChunk      = 32u;
VX_CONST uint kBrick          = 8u;
VX_CONST uint kMaxPointLights = 4u;
VX_CONST uint kMaxModels      = 32u;   // v2 G6
VX_CONST uint kLocalSize      = 8u;

struct Material   { vec3 albedo; float roughness; float metallic; float emission; };   // 24 B
struct PointLight { vec3 position; float intensity; vec3 color; float range; };        // 32 B

struct Scene {                         // uniform buffer
    vec3 sunDirection; float sunIntensity;
    vec3 sunColor;     uint  pointLightCount;
    vec3 skyTop;       float ambient;
    vec3 skyBottom;    uint  maxSteps;
    uint modelCount;   uint  flags;  uint _r0; uint _r1;
};

struct ModelInstance {                 // storage buffer, one per visible model (v1: exactly 1)
    mat4  localFromWorld;              // ray → model space (handles rotation and scale)
    mat4  worldFromLocal;              // hit normal/position → world
    uvec3 dims;        float cellSize;
    uvec3 atlasOffset; uint  entityIndex;    // v2: placement in the voxel atlas; pick id
    Material palette[kMaterialCount];
};

struct Frame {                         // push constants, 80 B
    vec3 camPos;     float tanHalfFovY;
    vec3 camRight;   float aspect;
    vec3 camUp;      uint  frameIndex;
    vec3 camForward; uint  sampleIndex;
    vec2 jitter;     uint  resetAccum;  float maxDistance;
};

#ifdef __cplusplus
  static_assert(sizeof(Material) == 24 && sizeof(PointLight) == 32);
  static_assert(sizeof(Frame) == 80);
  }  // namespace vx::gpu
#endif
#endif
```

v1 already renders through a one-element `ModelInstance` array with a transform, so v2's multi-model
work extends a loop rather than changing the data path.

### 5.7 Voxel volume decisions

- **Capacity vs logical size.** Allocate the full capacity once per model (default 512³ = 128 MiB).
  Changing logical dims = `ResizeModel` command + full re-upload; no reallocation.
- **Growing capacity** is a rare explicit action; allowed to hitch ~200 ms.
- **Dirty tracking at 32³ chunks**, per model; only dirty chunks are uploaded, as region copies.
- **Coarse occupancy (required):** one byte per 8³ brick, maintained by `SetVoxels` on the CPU,
  uploaded with its chunk.
- **GPU storage:** `R8_UINT` 3D images read with `texelFetch` (tiled layout, better DDA locality than
  a linear buffer). v1: one image per the one model. v2: a **voxel atlas**, one large 3D image with
  models packed by simple shelf allocation and `ModelInstance.atlasOffset`. This keeps a single
  descriptor set; the alternative (descriptor array, needs descriptor indexing) is decided at M8
  (ADR-0016 revisit).

---

## 6. Frame and display pipeline

### 6.1 What each module does in Vulkan

- **`vx_gpu`** (vk-bootstrap + VMA): instance (+ validation in debug), device selection, logical device
  with the §7.1 features, one graphics+compute queue, VMA allocator, image/buffer RAII wrappers, a
  per-frame staging ring, shader-module loading, one-shot submits, timestamp queries, debug names.
- **`vx_render`**: `extract`, one compute pipeline (`trace.comp`), its descriptor set and push
  constants, the scene/accumulation/voxel/occupancy images, upload and dispatch recording; v2: pick
  buffer, model atlas.
- **`vx_present`**: SDL3 window, surface, swapchain (rebuilt on resize/out-of-date), acquire/present,
  ImGui backends, dynamic rendering of ImGui into the swapchain image.

Init order: `gpu::Context` creates the instance with SDL's extensions → `present` creates the surface →
`gpu::Context` selects the device (surface or none for headless) → renderer and display create resources.

**Vulkan concepts to learn for v1, the whole list:** instance/device/queue (mostly vk-bootstrap),
memory (VMA), buffers, images, views, samplers, command pools/buffers, fences, binary semaphores,
swapchain acquire/present, **pipeline barriers with synchronization2**, image layouts, **compute
pipelines**, pipeline layouts, **descriptor set layouts/pools/sets**, **push constants**, SPIR-V
modules, specialization constants, dynamic rendering (only to host ImGui), timestamp queries.

### 6.2 How the scene image reaches the screen

The compute shader writes **`sceneImage`** (`R8G8B8A8_UNORM`, `STORAGE | SAMPLED | TRANSFER_SRC`,
render resolution). ImGui draws it in the "Viewport" window: no fullscreen pipeline, no copy.

- Register with `ImGui_ImplVulkan_AddTexture(VkSampler, VkImageView, VkImageLayout)`; re-register after
  a render-resolution change. The app passes the view: `display.setSceneImage(renderer.output())`.
- `sceneImage` and the accumulation image stay in `VK_IMAGE_LAYOUT_GENERAL` for life: barriers only,
  no layout transitions.
- Re-check ImGui API names against the pinned tag (`ImTextureID`/`ImTextureRef`, `PipelineInfoMain`).
  Use the docking branch; enable dynamic rendering as the backend header instructs.

**Colour:** the shader writes tone-mapped, sRGB-encoded values into a UNORM image, and the **swapchain
is UNORM** too (`B8G8R8A8_UNORM`, fallback `R8G8B8A8_UNORM`, colour space `SRGB_NONLINEAR`). An `_SRGB`
swapchain would encode twice and mis-render ImGui.

### 6.3 The frame, command by command

Two frames in flight. Per frame slot: command buffer, fence, "acquired" semaphore, staging-ring slice,
timestamp pool. Per swapchain image: one "render done" semaphore.

```
1. wait fence[f]; reset cmd[f]; read timestamps of slot f
2. vkAcquireNextImageKHR(acquired[f]) → i       (OUT_OF_DATE → recreate swapchain, skip frame)
3. record cmd[f]:
   a. upload   vkCmdUpdateBuffer(Scene, ModelInstance[]) if changed;
               copy dirty chunks + occupancy from staging[f] → voxel / occupancy images
               barrier TRANSFER write → COMPUTE read
   b. trace    barrier sceneImage, accum (and pick image, v2): FRAGMENT read | COMPUTE write → COMPUTE r/w
               bind pipeline + set 0, push Frame, vkCmdDispatch(⌈w/8⌉, ⌈h/8⌉)
               barrier sceneImage: COMPUTE write → FRAGMENT read
               (v2) copy 1 pick texel under the cursor → pick readback buffer[f]
   c. gui      swapchain[i] UNDEFINED → COLOR_ATTACHMENT_OPTIMAL; BeginRendering;
               ImGui_ImplVulkan_RenderDrawData; EndRendering; → PRESENT_SRC_KHR
4. vkQueueSubmit2: wait acquired[f] @ COLOR_ATTACHMENT_OUTPUT, signal renderDone[i], fence[f]
5. vkQueuePresentKHR(wait renderDone[i])
```

**Headless (F11):** `a` and `b`, then copy `sceneImage` → readback buffer, wait, `vx_io` writes PNG.

### 6.4 GUI and input gating

- Dockable panels: **Viewport**, **Scene** (entity tree from `Hierarchy`), **Inspector** (selected
  entity's components via `visit()`, "Add component" menu over `AnyComponent`), **Voxel Editor**
  (v1 fields; v2 brush tools), **Assets** (v2), **Stats** (fps, GPU ms per pass, device, VRAM).
- Camera and (v2) brush input are active only when the Viewport is hovered/focused and
  `WantTextInput` is false; read through ImGui IO.
- Window resize → swapchain recreate only. Render-resolution change → device idle, recreate
  `sceneImage` + accumulation (+ pick image), rewrite descriptor set, re-register ImGui texture.
- Present mode FIFO by default, `--vsync off` → MAILBOX/IMMEDIATE. Judge performance by GPU timestamps.

### 6.5 Lighting, sampling and accumulation (decided)

Phong is a *reflectance model*; path tracing is a *transport algorithm*. v1 pairs a modern reflectance
model with cheap deterministic transport: a **Whitted-style ray tracer with direct lighting, ray-traced
shadows and AO, PBR microfacet shading, and progressive accumulation.**

| Effect | Rays per pixel | Note |
|---|---|---|
| Primary visibility | 1 | DDA + coarse occupancy skip |
| Sun shadow | 1 | Hard shadows |
| Ambient occlusion | 1 | Cosine-weighted hemisphere, hashed per pixel (stable) |
| Glossy reflection | 0 (off by default) | `--reflections` (specialization constant) |
| Sky / ambient | 0 | Analytic sky along the normal, modulated by AO |
| Point lights | 1 shadow ray each | Up to 4, nearest to the camera, chosen in `extract` |

Reflectance: Lambert + single-scatter GGX with Schlick Fresnel, energy conserving. Output: AgX tone map
→ sRGB encode → `rgba8` store. Emissive materials emit directly.

**Shader structure:** `shaders/trace.comp` (local size 8×8) plus `include/common.glsl`, `rng.glsl`,
`dda.glsl`, `brdf.glsl`, `sky.glsl`, `integrator.glsl`, `tonemap.glsl`.

**The integrator is loop-shaped** (GLSL has no recursion), so path tracing later only raises a
specialization constant and fills in the bounce:

```glsl
vec3 sampleRadiance(Ray ray, inout uint rng) {
    vec3 radiance = vec3(0), throughput = vec3(1);
    for (uint bounce = 0u; bounce <= MAX_BOUNCES; ++bounce) {   // MAX_BOUNCES = 0 in v1/v2
        Hit hit;
        if (!traceScene(ray, hit)) { radiance += throughput * sky(ray.dir); break; }
        radiance += throughput * (emission(hit) + directLighting(hit, rng));
        // later: throughput *= brdfSample(hit, rng, ray);
    }
    return radiance;
}
```

`traceScene` loops over the `ModelInstance` array: transform the ray into model space, intersect the
model's bounds, DDA inside, keep the nearest hit. With one model in v1 the loop runs once.

**Progressive accumulation:** jitter the camera ray within the pixel each frame, `RGBA32F`
accumulation image + sample counter, running average, reset on camera move / scene change /
resolution change.

**Cost estimates at 1080p (validate at M3 with timestamps):**

| Configuration | Est. render time | Verdict |
|---|---|---|
| Primary + sun shadow + 1 AO ray (v1) | 7–11 ms | 60+ fps |
| v1 + 4 point lights + reflections | 15–20 ms | 30–50 fps |
| 1 spp path tracing, 3 bounces (later) | 20–28 ms | ≈30 fps at 1 spp |

**Renderer upgrade ladder (all later than v2 unless the buffer allows):** L1 = v1 model; L2 =
1-bounce indirect + camera reprojection; L3 = spatial denoiser or upscaling; L4 = many-light sampling
or hardware ray query.

### 6.6 Hybrid raster and hardware ray query: deferred

Rasterizing a greedy mesh would replace primary visibility (~2–4 ms with DDA + occupancy vs ~1–2 ms
rasterized) at a cost of ~3–5 weeks (meshing + our first graphics pipeline). Hardware ray query is an
optional extension (not on lavapipe) with acceleration-structure management. Neither is worth it in
v1/v2. **Revisit trigger:** primary visibility > 40 % of frame time, multi-km/streamed worlds, many
(> 32) visible models, or imported triangle meshes (ADR-0010).

### 6.7 Descriptors and per-frame data (decided by default)

One descriptor set for `trace.comp`, allocated once, rewritten only after a resolution/capacity/atlas
change with the device idle:

| Binding | Type | Resource |
|---|---|---|
| 0 | storage image `rgba8` (write) | `sceneImage` |
| 1 | storage image `rgba32f` (read/write) | accumulation |
| 2 | combined image sampler `usampler3D` (nearest) | voxel cells (v2: atlas) |
| 3 | combined image sampler `usampler3D` (nearest) | occupancy (v2: atlas) |
| 4 | uniform buffer `layout(scalar)` | `gpu::Scene` |
| 5 | storage buffer `layout(scalar) readonly` | `gpu::PointLight[kMaxPointLights]` |
| 6 | storage buffer `layout(scalar) readonly` | `gpu::ModelInstance[kMaxModels]` |
| 7 (v2) | storage image `rg32ui` (write) | pick buffer (§6.8) |

Per-frame data in push constants (`gpu::Frame`); scene/model/light data updated with
`vkCmdUpdateBuffer` inside the frame's command buffer; ImGui manages its own descriptors. **Revisit
trigger:** more than ~3 compute passes, per-frame-changing resources, or choosing a descriptor array
over the atlas at M8 (ADR-0016).

### 6.8 Picking (v2): the GPU tells you what you clicked

The trace shader writes, per pixel, the **entity index and the hit voxel + face** of the primary ray
into the pick buffer (`rg32ui`: model index | face in one word, packed voxel x/y/z in the other). Each
frame, the texel under the cursor is copied to a small readback buffer and read 2 frames later, when
that frame's fence has signalled.

Why on the GPU rather than a CPU raycast: what you click is exactly what was rendered (same DDA, same
transforms, same disabled-entity rules), and no second DDA implementation has to be kept in sync. The
2-frame latency is invisible for editing. Brushes use hit voxel + face normal → "place on face" cell.

---

## 7. Device selection, portability and failure modes

### 7.1 Device selection and required features

vk-bootstrap `PhysicalDeviceSelector`: API **1.3**; present support unless headless; features 1.3
`dynamicRendering`, `synchronization2`, 1.2 `scalarBlockLayout`; device extension `VK_KHR_swapchain`
(windowed); instance extensions from SDL plus `VK_EXT_debug_utils` in debug. **Prefer a discrete GPU**;
`--device <index|name>` overrides; lavapipe is never auto-selected when hardware exists.

`--self-test` prints loader/instance version, every device (type, driver, API version, required
features ✓/✗, `maxImageDimension3D`, timestamp support), the selection and why, then renders one
headless frame and compares it with the golden image.

| Situation | Behaviour |
|---|---|
| No Vulkan 1.3 device with the required features | Diagnostic listing what's missing; exit |
| Only an iGPU | Run, warn in log + Stats |
| Only lavapipe | Run (very slow), warn; CI configuration |
| No display | `--headless` works; GUI unavailable |
| Validation layer missing in debug | Warn and continue |

### 7.2 Platform portability (Windows: designed for)

There is no platform-specific GPU code; SDL3, Vulkan, vk-bootstrap, VMA, ImGui, glm, EnTT, stb and
nlohmann/json are cross-platform. Rules for all code now: no POSIX APIs outside `src/app/`; use
`std::filesystem`/`std::chrono`/`std::thread`; locate files via `SDL_GetBasePath()`; build
warning-clean with GCC and Clang; keep a `windows` CMake preset stub. **File formats are
endian-explicit and use `/`-independent relative paths** inside projects. Port estimate: a few days,
done in the week 23–26 buffer only if it is unused, otherwise after v2 (ADR-0017).

### 7.3 Vendor portability

Vulkan 1.3 core + listed features + KHR/EXT only; optional extensions behind capability flags.
Golden-image CI on lavapipe guards against vendor-specific behaviour.

---

## 8. Later stages: how the architecture admits them (design only)

None of this is scheduled. Each subsection names what v1/v2 already provide so the feature can be
added without restructuring.

### 8.1 Physics

- **Jolt on the CPU**, in a `vx_sim` module (Jolt types never leave it).
- **Data:** a `RigidBody` component (shape kind, mass, motion type) plus a runtime-only `BodyId`
  component created by the sim system.
- **Phase 5** runs a fixed 1/120 s accumulator; it writes simulated transforms **directly** into
  `Transform` (simulated state, not user intent, so not commands and not undoable). Phase 6
  propagates them as usual; extract and render are unchanged.
- **Editor vs play mode:** "Play" snapshots the World (the same serializer as save), simulation runs,
  "Stop" restores the snapshot. This is why save/load comes before physics.
- **Voxel colliders:** greedy-mesh visible surfaces of dirty chunks → one `JPH::MeshShape` per chunk,
  rebuilt asynchronously. The same mesher would serve hybrid raster (§6.6).

### 8.2 Scripting

- **Candidate:** Lua 5.4 / LuaJIT via sol2, in a `vx_script` module; decided when scheduled.
- **Scripts read** the World through query functions and **write only by emitting Commands**, so
  script actions are validated, undoable in the editor, and serializable.
- **Phase 4** runs script updates; `Script { Uuid asset; }` components reference script assets.
- **Bindings** are generated from `visit()`, so every component is scriptable without per-type glue.

### 8.3 Asset management beyond v2

Further `AssetHandle<T>` stores (textures, sounds, scripts, meshes) in the same `AssetRegistry`;
reference counting or explicit unload; hot reload as an `AssetReloaded` queue drained in phase 3.
Streaming would replace "load whole model" inside `vx_io` + the atlas allocator without touching
components.

### 8.4 Particles

A second compute pipeline that includes `dda.glsl` for collision against the voxel atlas; triggers the
§6.7 descriptor revisit.

---

## 9. Editing pipeline

```
ImGui panel / tool (const World&)
   └─► emits Command { CreateEntity | DestroyEntity | SetComponent | RemoveComponent | SetVoxels | ResizeModel }
        └─► phase 3: World::apply(cmd)  → validates, applies, returns inverse
             ├─► v2: UndoStack::push(inverse) inside the current transaction
             ├─► SetVoxels: cells + occupancy + model.dirtyChunks
             └─► events: EntityDestroyed → editor clears selection
        └─► phase 7: extract drains dirtyChunks → renderer uploads them in phase 8
```

- **v1:** inverses are computed and tested (apply → apply(inverse) → world equals original, as a unit
  test for every command type), but not yet exposed in the UI.
- **v2 undo/redo:** `UndoStack` (editor service) holds transactions of inverses; redo re-applies the
  original commands. A brush stroke = one transaction; an inspector drag = one transaction (begin on
  mouse-down, end on release). Memory cap with oldest-first eviction.
- **v2 brushes:** tools turn pick results (§6.8) + modifiers into `SetVoxels` edits; box tools collect
  all cells into one command. A transient preview (highlight box) is drawn by the shader from a push
  constant, not written into the model.
- Staging-ring slices are reused only after their fence signals; dirty data above 8 MiB per frame
  carries over to the next frame.

### 9.1 Persistence (v2)

- **Project = folder:** `project.vxproj` (JSON: format version, scene settings, list of model assets by
  `Uuid` + relative path), `scenes/*.vxscene` (JSON: entities as `PersistentId` + `AnyComponent` list via
  `JsonWriter`), `models/*.vxm` (binary).
- **`.vxm`:** magic, format version, little-endian header (dims, cellSize, pivot, palette), then only
  non-empty 32³ chunks, each RLE-encoded. A mostly empty 512³ model is a few MiB.
- **Versioning:** every file has a version field from the first save; readers reject newer versions
  with a clear message and upgrade older ones in one place.
- **`.vox` import (stretch):** via `ogt_vox`; each MagicaVoxel model becomes an asset, each instance an
  entity with Transform + VoxelModelRef; palette reduced to 16 entries by nearest colour, with a warning.
- Load = parse into a fresh World + AssetRegistry, then swap; a failed load leaves the current
  project untouched.

---

## 10. Milestones and schedule (26 weeks)

Durations include a learning margin for a team new to Vulkan and ECS. Week 1 = first full development
week; map to calendar weeks yourselves, the holidays fall early. "Validation-clean" = zero
validation-layer messages with sync validation on.

| Weeks | Milestone | Stage |
|---|---|---|
| 1 | M0.1 Drop CUDA, add dependencies | v1 |
| 1–3 | M1 Core ECS, headless GPU, window | v1 |
| 4 | M2 First ray-traced pixels in the window | v1 |
| 5–9 | M3 Renderer features + editor on the ECS | v1 |
| 10 | M4 Tooling, CI, robustness | v1 |
| 11–12 | M5 **v1 complete** | v1 |
| 13–14 | M6 Persistence | v2 |
| 15–17 | M7 Picking, brushes, undo/redo | v2 |
| 18–20 | M8 Multi-model scenes + asset panel | v2 |
| 21–22 | M9 `.vox` import (stretch), polish, **v2 feature freeze** | v2 |
| 23–26 | Test, debug, docs, buffer | v2 |

### M0 — Repo skeleton — **DONE 2026-12-06**
SDL3 window, ESC quits, resize works, `--version`. Verified on Fedora 45 (GCC 16.2.1, Vulkan 1.4.350,
SDL3 3.4.20): clean under `-Werror`, 4/4 CTest. Owners still to run it on the two Ubuntu machines.
`Window::resized()` ignores the creation-time resize event.

### M0.1 — Drop CUDA, add dependencies (week 1, ~½ week)
Remove CUDA from CMake and `--version`; fix any smoke test that checks it. Pinned FetchContent for
glm, EnTT, vk-bootstrap, VMA, Dear ImGui (docking), stb, Vulkan-Headers. `glslc` build rule with a
trivial `test.comp`. Replace `core/math.h` with glm.
**Exit:** clean build on all three machines with no CUDA installed.

### M1 — Core ECS, headless GPU, window (weeks 1–3)
- `core`: components (§5.1), AssetRegistry (§5.2), World (§5.3), all Commands with inverses + the
  apply/inverse round-trip tests (§5.4), `visit()` for every component (§5.5), `gpu_shared.h` with
  `static_assert`s, transform propagation system.
- `gpu` + `render`: headless `gpu::Context`; `trace.comp` gradient → naive DDA of one model; `extract`
  from the ECS; readback; PNG via `vx_io`.
- `present`: surface + swapchain, clear colour, resize/out-of-date handling.
**Exit:** `--headless out.png` renders an ECS-defined scene on NVIDIA **and** lavapipe; window clears and
survives resizing; command round-trip tests pass; validation-clean.

### M2 — First ray-traced pixels in the window (week 4) ← integration milestone
Phase loop in `main.cpp`, frames in flight, `sceneImage` in the Viewport, Stats with GPU timestamps.
**Exit:** ray-traced image at 720p; window and render resolution both changeable; validation-clean.

### M3 — Renderer features + editor on the ECS (weeks 5–9, parallel)
- `render`: occupancy skip, Lambert+GGX, sun/sky/hard shadows/AO, point lights, accumulation, AgX,
  dirty-chunk uploads.
- `editor`: Scene tree (Hierarchy), Inspector over `visit()` with "Add component", voxel field editor,
  entity create/delete/reparent, all via Commands.
- `present`: docking layout, input gating, render-resolution control.
**Exit:** add a camera/light/model entity, edit voxels and components through the GUI, see each change;
no stale chunks; golden images NVIDIA vs lavapipe agree within tolerance; perf numbers in `docs/perf.md`.

### M4 — Tooling, CI, robustness (week 10)
Shader hot reload (debug), debug names on all Vulkan objects, `debugPrintfEXT` toggle, `--self-test`,
CI on Ubuntu + Fedora with headless golden tests on lavapipe and the command round-trip tests.
**Exit:** a deliberately broken barrier is caught by CI; shader edits show without restart.

### M5 — v1 complete (weeks 11–12)
Performance pass to 30 fps @1080p; error paths (§7.1); VMA leak report empty; README + this doc updated.
**Exit:** all F1–F13 demonstrated on the dev laptop from a clean build.

### M6 — Persistence (weeks 13–14) — platform owner
`vx_io`: JSON scene via `visit()`, `.vxm` model files, project folder, versioning, load-into-fresh-World
then swap, unsaved-changes prompt, autosave recovery file.
**Exit:** save → quit → load reproduces the scene bit-identically (golden image + World comparison test);
corrupt/newer files fail cleanly.

### M7 — Picking, brushes, undo/redo (weeks 15–17) — editor owner + renderer owner (pick buffer)
Pick buffer (§6.8); select by click; brushes: place on face, erase, paint, box fill/erase, preview;
`UndoStack` with transactions; Ctrl+Z / Ctrl+Shift+Z.
**Exit:** a 50-step editing session can be undone to the start and redone to the end with identical
images at each end.

### M8 — Multi-model scenes + asset panel (weeks 18–20) — renderer owner + platform owner
Voxel atlas (or descriptor array; decide in week 18, ADR), `ModelInstance` array, `traceScene` loop over
up to 32 models with arbitrary rotation/scale; Assets panel (create/duplicate/rename/delete, assign).
**Exit:** a scene with 20 models sharing 5 assets renders ≥ 30 fps at 1080p; picking and brushes work
on every model.

### M9 — `.vox` import (stretch) + polish → v2 feature freeze (weeks 21–22)
`.vox` import via ogt_vox; UX pass (shortcuts, tooltips, error messages); docs.
**Exit:** all G1–G8 demonstrated (G2 `.vox` optional); feature freeze.

### Weeks 23–26 — Test, debug, buffer
Bug fixing only, plus performance and memory checks on all three machines. If and only if the buffer
is unused: Windows port (§7.2) or renderer L2 (§6.5).

---

## 11. Toolchain, libraries and build

### 11.1 Toolchain

| Piece | Choice | Notes |
|---|---|---|
| CMake | ≥ 3.28, presets | `dev`, `release`, `windows` stub |
| Host C++ | C++20 | `CMAKE_CXX_EXTENSIONS OFF`; GCC and Clang warning-clean |
| Vulkan | API 1.3 | Vulkan-Headers pinned via FetchContent; system `libvulkan` at runtime |
| Shaders | GLSL → SPIR-V with `glslc` | `--target-env=vulkan1.3 -O`, `-MD` depfiles, `-g -O0` in debug, `spirv-val` in CI |
| Shader loading | `.spv` next to the binary (via `SDL_GetBasePath()`) | Enables hot reload |
| Debug tools | Validation layer, RenderDoc, Nsight Graphics | Sync + GPU-assisted validation in CI |

### 11.2 Third-party libraries

All pinned via FetchContent, permissive licences.

| Library | Module | Stage | Design impact |
|---|---|---|---|
| **glm** | `vx_core` (public) | v1 | The math vocabulary; mirrors GLSL types, enabling `gpu_shared.h`. Never define `GLM_FORCE_DEFAULT_ALIGNED_GENTYPES` |
| **EnTT** | `vx_core` (public) | v1 | Entity–component storage, views, `dispatcher` for phase-drained queues. Only the registry, views, signals and dispatcher are used; no EnTT meta/reflection (we use `visit()`) |
| **vk-bootstrap** | `vx_gpu` (private) | v1 | Instance, device selection, device, swapchain |
| **VMA** | `vx_gpu` | v1 | All allocations, staging ring, readback, VRAM budget, leak report |
| **Dear ImGui** (docking) | `vx_present`, `vx_editor` | v1 | Composites the scene image; editor UI and input source |
| **SDL3** | `vx_present` | v1 | Window, events, surface, base path. SDL's own GPU API is not used |
| **stb** | `vx_io` (private) | v1 | PNG write; later image load |
| **nlohmann/json** | `vx_io` (private) | v2 | Scene and project files, driven by `JsonWriter`/`JsonReader` visitors |
| **ogt_vox** | `vx_io` (private) | v2 stretch | MagicaVoxel `.vox` import |
| Jolt, Lua + sol2 | `vx_sim`, `vx_script` | later | §8 |

**Adding a library:** pinned, permissive licence, assigned to exactly one module in §4.2, `PRIVATE`
unless its types must appear in a public header, one line in ADR-0015. Nothing enters `vx_core` except
glm and EnTT.

### 11.3 Targets, tests and process

Targets: `vx_core`, `vx_gpu`, `vx_render` (+ `vx_shaders`), `vx_present`, `vx_editor`, `vx_io`,
`vx_app`, `vx_tests`.

Tests: command apply/inverse round trips for every command type; `visit()` coverage (every
`AnyComponent` alternative has a `visit`, checked at compile time); headless golden images; v2:
save/load round trip, undo/redo session replay.

Process: one branch per milestone-part, < 2 days, one reviewer; `core` headers, component definitions,
the Command set and `gpu_shared.h` need two approvals; PRs are also checked against the five rules in
§4.4; ADRs in `docs/adr/` when a decision contradicts this document.

---

## 12. Performance budget

- 1080p @ 30 fps → 33.3 ms; 720p @ 60 fps → 16.7 ms. ≈ 16 ns/pixel at 1080p for everything.
- The risk is memory: 128 MiB of voxels doesn't fit in L2. Mitigations: render scale (F8), ray
  early-out, occupancy (required), 3D-image tiling, workgroup shape experiments, brick storage (later).
- Shadows add +30–60 % render time; early-out at half `maxSteps` if over budget.
- v2 multi-model: cost grows with the number of models a ray must test; per-model bounds tests first,
  cap at 32 visible models, revisit trigger in §6.6.
- CPU side: ECS iteration at hundreds of entities is microseconds. The CPU costs to watch are
  `SetVoxels` on large box fills (batch by chunk) and save/load of large models (chunked RLE).
- VRAM (1080p, one 512³ model): ≈ 185 MiB; v2 atlas sized to the project, shown in Stats.
- Measured with GPU timestamps per pass; recorded in `docs/perf.md` per milestone.

---

## 13. Risks

| Risk | Impact | Mitigation |
|---|---|---|
| Whole team learning Vulkan **and** ECS at once | slow M1–M3 | vk-bootstrap/VMA hide setup; ECS use limited to registry + views; vkguide + EnTT wiki (§16); margins in §10 |
| Synchronisation bugs | flicker, corruption | single queue, `GENERAL` layouts, §6.3 recipe, sync validation in CI, lavapipe |
| C++ ↔ GLSL layout mismatch | silent garbage | scalar layout, one header, `static_assert`s, two approvals |
| Commands bypassed "just this once" | undo, save and scripting break later | editor gets `const World&`; round-trip tests; review rule |
| Inverse commands wrong for an edge case | corrupt undo history | round-trip test per command type from M1; session-replay test at M7 |
| File format churn after users have files | broken projects | version field from the first save; upgrade code in one place |
| "Game engine" ambition creeps into the 6 months | v2 slips | §8 is design only; additions need an ADR and must fit the buffer |
| Multi-model rendering harder than estimated | M8 slips | brute force ≤ 32 models; atlas vs descriptor array decided in week 18; cut to "multiple entities sharing one model" if needed |
| ImGui / vk-bootstrap / EnTT API drift | a day lost | pin tags |
| 512³ perf at 1080p | misses F10 | render scale, early-out, occupancy, measure at M3 |
| Machines differ (Ubuntu/Fedora, drivers) | build breakage | pinned headers, CI on both distros from M4 |
| Code quietly becomes Linux-only | expensive Windows port | §7.2 rules |

---

## 14. Resolved decisions

| # | Question | Resolution |
|---|---|---|
| O1 | Project/repo name | **Undecided**; neutral directory |
| O2 | Docking ImGui vs fixed layout | **Docking** |
| O3 | Default render resolution | **720p**, switchable |
| O4 | Shadows | **Required**, hard sun shadows |
| O5 | Voxel capacity growth | **512³ default**; growth reallocates |
| O6 | Save/load | **v2 (M6)**; was "not in v1", still true |
| O7 | Tone mapper | **AgX** |
| O8 | Lighting model | **Deterministic direct + hard shadows + AO + accumulation** |
| O9 | Shader language | **GLSL** via `glslc` |
| O10 | CPU reference renderer | **Dropped**; validation + lavapipe |
| O11 | Traversal | **Compute DDA** with occupancy |
| O12 | Platform scope | **Linux**; Windows designed-for, ported after v2 or in the buffer |
| O13 | Descriptor strategy | **One static set + push constants + in-stream updates** |
| O14 | Why Vulkan-only | Open standard; right tool; no interop (§1.1) |
| O15 | Libraries | glm, EnTT, vk-bootstrap, VMA, ImGui, SDL3, stb; v2 adds nlohmann/json, ogt_vox |
| O16 | Swapchain format | **UNORM** |
| O17 | Stage codenames | v1 = renderer, v2 = renderer + modelling app (6-month target), later = game-engine ambition; not release versions |
| O18 | World model | **ECS with EnTT** |
| O19 | Voxel data ownership | **Assets by handle**, shared between entities |
| O20 | Write path | **Commands only**, invertible, keyed by `Uuid` |
| O21 | Events | **Ordered phases + phase-drained queues**; no global bus |
| O22 | Reflection | **Hand-written `visit()` per component** |
| O23 | Coding style | **Services are classes, things are data** (§4.4) |
| O24 | Post-v1 priority | **Modelling features (save, undo, picking, brushes, multi-model) before physics** |

---

## 15. ADRs

| ADR | Title | Status |
|---|---|---|
| 0001 | CUDA for all compute | Superseded by 0011 |
| 0002 | CPU-authoritative World; GPU gets uploads | Kept; the World is now an ECS (0018) |
| 0003 | ImGui composites the scene image | Kept |
| 0004 | Staging-first upload, interop at M4 | Superseded by 0012 |
| 0005 | Capacity/logical split, 32³ dirty chunks | Kept; per model asset; v2 atlas |
| 0006 | Jolt on CPU for rigid bodies | Kept as later-stage design (§8.1) |
| 0007 | Interop platform isolation | Obsolete |
| 0008 | CUDA for learning | Superseded by 0011 |
| 0009 | v1 lighting model, Monte-Carlo-shaped integrator | Kept; loop-shaped GLSL |
| 0010 | Hybrid raster / ray query deferred | Amended: adds "> 32 visible models" trigger |
| 0011 | Vulkan is the only GPU API | v0.7 |
| 0012 | Compute writes `sceneImage` directly; single queue, 2 frames in flight | v0.7 |
| 0013 | GLSL + `gpu_shared.h` + scalar layout | v0.7 |
| 0014 | No CPU renderer; lavapipe for CI | v0.7 |
| 0015 | Library set and adoption rule | v0.7; amended: EnTT in core, nlohmann/json and ogt_vox in io |
| 0016 | Descriptor strategy | v0.7; revisit at M8 |
| 0017 | Windows designed-for | v0.7; port after v2 or in buffer |
| **0018** | **Entity–component world with EnTT** | New |
| **0019** | **Assets separate from entities; generational handles; `Uuid` references** | New |
| **0020** | **Commands are the only intent-driven write path; every command is invertible** | New |
| **0021** | **Ordered frame phases; phase-drained queues; no global event bus** | New |
| **0022** | **`visit()` field reflection drives inspector, serialization, script bindings** | New |
| **0023** | **Coding convention: services are classes, things are data** | New |
| **0024** | **Stage codenames and 6-month scope; modelling before physics** | New |

---

## 16. Reading list

Scope discipline: only what v1/v2 need. Path tracing, denoisers and ReSTIR wait.

**Engine architecture (new):**

| # | Topic | Source | What to take from it |
|---|---|---|---|
| A1 | ECS in practice | EnTT wiki: "Crash Course: entity-component system" | registry, views, `exclude`, signals, dispatcher. Skip meta, groups, snapshots |
| A2 | Why ECS / DOD | Mike Acton, *Data-Oriented Design and C++* (CppCon 2014 talk) | the mindset behind §4.4: know your data, process it in batches |
| A3 | Patterns, and their costs | Robert Nystrom, *Game Programming Patterns* (free online): Command, Component, Event Queue, Game Loop, Data Locality | the exact patterns this document uses, including why event *queues* beat immediate observers |
| A4 | Undo via commands | same book, "Command" chapter | inverse commands and transactions (M7) |

**Vulkan:**

| # | Topic | Source | What to take from it |
|---|---|---|---|
| V1 | Our stack end to end | *vkguide.dev* (current edition) | vk-bootstrap, VMA, ImGui, glm, dynamic rendering, compute drawing to an image: almost exactly M1–M2. Uses SDL2 |
| V2 | Concepts | Khronos *Vulkan Guide* | synchronization2, descriptors, push constants |
| V3 | Barriers | Khronos *Synchronization Examples* | the recipes in §6.3 |
| V4 | Memory | VMA docs, "Recommended usage patterns" | staging, readback, mapped buffers |
| V5 | Debugging | validation layer docs (sync, GPU-AV, debug printf); RenderDoc; Nsight Graphics | finding bugs before guessing |
| V6 | GPU performance | NVIDIA "Vulkan dos and don'ts" / AMD GPUOpen guides | occupancy, divergence, memory coherence |

**Rendering:**

| # | Topic | Source | What to take from it |
|---|---|---|---|
| 1 | Ray tracing mental model | *Ray Tracing in One Weekend* | rays, hit records; skip Monte-Carlo chapters |
| 2 | Transport | Whitted, CACM 1980 | shadow and reflection rays |
| 3 | RTAO, shadow rays | *Ray Tracing Gems* (2019) | hemisphere sampling, self-intersection bias |
| 4 | BRDF math | *PBR* book ch. 8–9 | Lambert, GGX/Smith, Schlick |
| 5 | Production formulas | SIGGRAPH *Physically Based Shading* course | minimal formula set |
| 6 | Voxel traversal | Amanatides & Woo, 1987 | the DDA |
| 7 | Accumulation | Haeberli & Akeley, SIGGRAPH 1990 | jittered sampling, running average |
| 8 | Tone mapping | AgX; Blender's implementation | one function |
| 9 | Sky | gradient + sun disc; Preetham / Hosek-Wilkie later | sky radiance |
| 10 | Shipped reference (optional) | Teardown / Claybook talks | how a shipped voxel engine organises shadows/AO |

Search traps: "ambient occlusion" returns SSAO, search *RTAO*. "Voxel AO" returns per-vertex raster
tricks. "Vulkan tutorial" returns render-pass triangle tutorials, prefer vkguide. "ECS tutorial" often
means writing your own ECS: we use EnTT and don't. "Event system" articles mostly describe immediate
observer buses, which §4.5 deliberately avoids.
