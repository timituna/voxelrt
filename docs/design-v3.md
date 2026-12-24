# Voxel engine v3: play mode and scripting

**Status:** draft 0.2, 2026-12-23. All proposals from draft 0.1 are decided (§15).
**Builds on:** [`design-v2.5.md`](design-v2.5.md), [`design-v2.md`](design-v2.md) and
[`design.md`](design.md) (v1).
**"v3" is a planning codename**, not a release version. No dates or durations are attached.

**Precedence:** each document overrides the ones before it: v3, then v2.5, then v2, then v1. §13
lists what v3 changes. Anything not mentioned here stays as it was.

---

## 1. Purpose

v2 and v2.5 let a user build a scene. **v3 lets them press Play and see it run.** Objects move, waves
roll, and the user walks around as a character. Users control all of this with scripts, without
touching engine code.

### 1.1 The acceptance test: a lighthouse by the sea

v3 is finished when a user can build this scene with the released editor and API alone:

| In the scene | Provided by |
|---|---|
| A lighthouse whose lamp turns | Script (§4), spotlight (§5.2) |
| Textured walls and rocks | Textures (§6) |
| Blocky waves rolling towards a beach | Built-in water (§8) |
| Spray where waves meet the sand | Shore contacts (§8.4), particles (§9) |
| A character who walks around the scene | Input, character and camera (§7) |
| A door that opens, and a lift to the top | Scripts moving groups (§5.1), platforms (§7.2) |
| Sand that changes where the character digs | Script editing voxels (§5.3) |

The finished scene ships as an example project.

### 1.2 Not in v3

| Feature | Note |
|---|---|
| Falling and tumbling objects (full physics) | v3 has collision for characters only |
| Audio, animation, networking | The character glides; its legs don't move |
| In-game menus and text | Later |
| Games that run without the editor | Later |
| Custom editor tools and brushes | Later, through the same API (§4.8) |
| Languages other than Lua | Later; prepared for in §4.1 |
| Visible light beams, path tracing, refraction | Graphics upgrades, later |
| Turning groups in the editor | Groups stay on the grid while editing |

---

## 2. Requirements

| ID | Requirement | Milestone |
|---|---|---|
| H1 | Play, Pause, Step and Stop; stopping restores the scene exactly | M11 |
| H2 | Lua scripts as components, with properties in the inspector | M11 |
| H3 | Script console; script errors never crash the engine | M11 |
| H4 | Scripts can move and turn objects and change their components | M11 |
| H5 | Spotlights | M11 |
| H18 | The inspector can be used during play; changes are lost on Stop | M11 |
| H6 | Colour textures on materials, with optional different images per side | M12 |
| H7 | Samples-per-pixel setting | M12 |
| H8 | Scripts can change graphics settings during play only | M12 |
| H9 | Named input actions, editable per project | M13 |
| H10 | Character that walks, jumps, climbs one-voxel steps and collides | M13 |
| H11 | First-person and third-person camera | M13 |
| H17 | Moving and turning platforms carry the character | M13 |
| H12 | Built-in water with adjustable waves | M14 |
| H13 | Scripts can read and edit voxels | M14 |
| H14 | Shore contacts reported to scripts and particles | M14 |
| H15 | Particle emitters | M15 |
| H16 | The complete lighthouse example project | M16 |

---

## 3. Play mode

### 3.1 Play runs on a copy

Pressing Play creates a **play world**, a copy of the scene. Scripts and game systems change only the
copy. Stop throws it away.

- The edited project is never touched, so there is nothing to restore. Undo history, selection and
  unsaved-change status are exactly as before.
- **The copy is cheap.** Voxel chunks are shared between both worlds until one of them changes a
  chunk, and only then is that chunk copied. The GPU chunk pool works the same way. To allow this,
  volumes hold their chunks through shared pointers to read-only data.
- Materials and project settings are copied too, so changing them during play doesn't affect the project.
- Autosave ignores the play world.

### 3.2 Controls

| State | Behaviour |
|---|---|
| **Edit** | As in v2.5 |
| **Playing** | Drawing tools, the gizmo and undo are off. The inspector and material editor stay usable (§3.4) |
| **Paused** | As in Playing, but time stands still. The user can fly around freely and advance one frame at a time |

Clicking the viewport gives the mouse to the game. **Escape always gives it back**, so a game can
never trap the cursor.

### 3.3 What happens in a frame

```
 1. platform      window events; input state is updated
 2. ui            editor panels
 3. changes       edit mode: commands; play mode: inspector changes to the play world
 4. scripts       start, then waiting events, then update
 5. simulation    fixed steps of 1/60 s: character, particles
 6. derived       positions of nested objects, water heights, shore contacts
 7. extract       flat list of volumes, lights, particles
 8. render
```

- `update` runs once per rendered frame. The simulation uses fixed steps, so movement doesn't depend
  on the frame rate. Character and camera positions are blended between steps to look smooth.
- After a very slow frame, the game slows down instead of trying to catch up. A frame counts as at
  most 0.1 s.
- Events from steps 5 and 6 reach scripts in step 4 of the next frame.
- Scripts run in the order of the Scene panel. New objects start in the next frame, and removed ones
  disappear at the end of step 4.

### 3.4 Changing values during play

The inspector works during play, so users can tune a scene while it runs: component fields, script
properties, materials and visibility.

- **Changes go to the play world and are lost on Stop.** The inspector has a coloured frame and a short
  notice during play, so nobody mistakes it for edit mode.
- They skip commands and undo, like script changes.
- Values update live. While the user is typing in or dragging a field, that field stops updating, so a
  running script can't overwrite the input halfway.
- If a script sets the same value every frame, the script wins as soon as the user lets go. That is
  expected, and the documentation should mention it.
- On a linked copy, a change affects only that copy during play, following the same rule as scripts
  (§4.5). Materials are shared, so a material change shows everywhere it is used.
- Adding or removing components and drawing voxels by hand remain edit-mode features.

---

## 4. Scripting

### 4.1 Structure

```
 lamp.lua ──► Lua adapter ──┐
                            ├──► Script API ──► play world
 lamp.cs  ──► C# adapter ───┘    (one definition)
              (later)
```

**The API is defined once and knows nothing about Lua.** Each entry is registered in C++:

```cpp
using ScriptValue = std::variant<std::monostate, bool, double, std::string,
                                 glm::vec2, glm::vec3, ObjectId, ScriptList>;

struct ApiFunction {
    std::string_view name;            // "object.turn"
    std::span<const ApiParam> params; // name, type, description
    ApiType returns;
    std::string_view description;
    ScriptValue (*call)(PlayContext&, std::span<const ScriptValue>);
};
```

- The Lua functions, the reference documentation and the code-completion file are all **generated**
  from this list. Adding a feature means adding one entry.
- Component fields need no entries. They come from the `visit()` lists that already drive the
  inspector and the save files.
- An `ObjectId` is a safe handle. Using one after its object was removed gives a script error, never a
  crash.
- Scripts talk to each other through engine messages, so scripts in different languages could work
  together.
- **A new language** needs an adapter that loads a file, creates an instance, passes on events and
  converts `ScriptValue`. This interface is the one abstraction built before a second user exists,
  because other languages are an explicit goal.
- The project stores the API version it was made for. Breaking changes raise that number.

### 4.2 Writing a script

Scripts are files in the project's `scripts/` folder. Users edit them in their own editor, such as VS
Code, and attach them to objects in the inspector. An object can have several scripts.

```lua
-- lamp.lua: turns the lighthouse lamp
properties = {
    speed = 30,                         -- degrees per second
}

function update(self, dt)
    self.object:turn(self.speed * dt)
end
```

```lua
-- player.lua: walks and jumps
properties = {
    speed = 12,                         -- voxels per second
}

function update(self, dt)
    local direction = camera.ground_direction(input.axis2("move"))
    self.object.character:walk(direction * self.speed)
    if input.pressed("jump") then
        self.object.character:jump()
    end
end
```

- **Properties** appear in the inspector, and their type comes from the default value: number, yes/no,
  text or vector. Helpers cover other types and limits, for example `property.object()` and
  `property.number(30, { min = 0, max = 360 })`. Only values that differ from the default are saved.
- **`self`** holds the object, its properties, and anything the script wants to remember. Every object
  has its own.
- In linked copies, each copy runs its own scripts, with the same property values.

### 4.3 Events

| Function | Called |
|---|---|
| `start(self)` | Once, before the first update |
| `update(self, dt)` | Every frame |
| `stop(self)` | When play stops or the object is removed |
| `on_touch(self, other)` | When a character starts touching this object, or this character touches another |
| `on_shore(self, contacts)` | When waves reach the shore, on water objects |
| `on_message(self, name, value)` | When another script sends a message |
| `on_timer(self, name)` | When a timer runs out |

### 4.4 API contents

| Area | Contents |
|---|---|
| **Objects** | Position, move, turn, rotate around an axis, look at a point, show, hide, remove, parent, children |
| **Scene** | Find by name, create a copy of a blueprint, elapsed time |
| **Components** | Read and write any field, such as `self.object.spotlight.intensity = 5` |
| **Voxels** | Read, place, remove, fill a box, in the world or inside a group |
| **Queries** | Cast a ray and get the object, cell and distance |
| **Input** | Axis values; pressed, held and released actions |
| **Character** | Walk, jump, on ground, in water |
| **Camera** | Active camera, view direction, `ground_direction` |
| **Water** | Surface height at a position; waves through component fields |
| **Particles** | Start, stop, emit a burst |
| **Graphics** | Read and change graphics settings (§4.7) |
| **Other** | Messages, timers, random numbers, console output |

Positions and distances are in voxels, angles in degrees and times in seconds.

### 4.5 Rules during play

1. **Scripts change the play world directly.** `design.md` planned to send script changes through
   undoable commands. That isn't needed, because Stop discards everything.
2. **A script affects only its own copy.** If it edits voxels in a linked group, that copy gets its own
   contents for the rest of the play session. Other copies don't change.
3. Every API call checks its arguments and gives a clear error for wrong ones.

### 4.6 Errors and safety

- **An error stops that script on that object.** Everything else keeps running. The console shows the
  message, file and line.
- **Endless loops are stopped.** A script call that takes longer than 100 ms is ended with an error.
  Scripts also share a memory limit of 256 MiB.
- **No access to files, the network or other programs.** Lua's `io`, `os`, `debug` and native module
  loading are removed. `require` works only for files in `scripts/`. Only source text is loaded, never
  precompiled Lua, because damaged precompiled code can crash Lua.
- These limits reduce the risk of running someone else's project. They are not a guarantee against a
  determined attacker, and the documentation should say so.

### 4.7 Graphics settings

Scripts can change the settings in the graphics tab, such as samples per pixel or reflections. **Play
uses a copy of the user's settings.** Stop returns to the original, and the copy is never saved. Values
outside the allowed range are refused. Some settings cause a short hitch, so the documentation marks
which ones are safe to change during action.

### 4.8 Later: editor tools

Custom brushes and tools can use the same API with one difference: their changes go through commands,
so the user can undo them. v3 doesn't build this, but API functions must not assume that a game is
running unless they need to.

### 4.9 Lua details

- Use plain Lua with its C API, not LuaJIT and not a binding library. The generated bindings don't
  need one. Choose and pin the exact version at M11.
- Compile Lua as C++, so that Lua errors clean up C++ objects correctly.
- Code completion uses a generated definition file for the Lua language server.
- Scripts are loaded when play starts. Changes made during play take effect at the next Play.

---

## 5. Objects in motion

### 5.1 Moving and turning groups

Groups can have any position and angle during play. In the editor they stay on the grid.

- The renderer already carries a full matrix per volume, so rays need no new method. v2 ignored the
  rotation of voxel objects; the play world uses it, including for nested groups.
- The BVH is rebuilt whenever something moved, using boxes that enclose the turned groups.
- **Overlap order** (v2.5 §3.3) applies only between objects on the grid. For turned objects, the
  nearest surface is shown.
- **To move many voxels, move a group.** A door, a lift or a boat is a group that a script moves. That
  costs almost nothing, unlike rewriting voxels.

### 5.2 Spotlight

```cpp
struct SpotLight { glm::vec3 color{1}; float intensity = 1, range = 50, innerAngle = 20, outerAngle = 30; };
```

It shines along the object's forward direction and casts hard shadows. It lights surfaces, but the
beam itself isn't visible in the air.

**Light limit.** v1 uses only the 4 point lights nearest to the camera. A distant lighthouse would
lose to nearby lamps and go dark. In v3:

- point lights and spotlights share one list;
- the limit becomes a graphics setting, 8 by default;
- a light can be marked **Important**, which puts it ahead of all others.

### 5.3 Editing voxels from scripts

Scripts can edit loose voxels in world coordinates, or a group's voxels in the group's own
coordinates. Edits appear in the same frame unless they exceed the upload limit of 8 MiB per frame.
The rest then follows in the next frames. Large box fills are efficient, because whole chunks of one
material take almost no storage.

---

## 6. Textures

### 6.1 For the user

A material can have colour images. The material's colour tints them, and white leaves them unchanged.

| Setting | Meaning |
|---|---|
| **Layout** | Same image on all sides; top, sides and bottom; or each of the six sides |
| **Images** | One per side in the chosen layout. PNG or JPEG, copied into the project |
| **Size** | How many voxels one repetition covers. 1 puts the full image on every voxel; 16 spreads it over 16 voxels |
| **Filter** | Pixelated or smooth |

- A grass block, for example, uses "top, sides and bottom" with three images.
- A side without an image shows the plain colour.
- Size and filter apply to all sides. Images are upright on walls, and their transparency is ignored.
- The six sides are called top, bottom, north, south, east and west. The editor shows which is which.

### 6.2 Technical design

- **Sides:** a material always stores six image references. The layout only decides how many fields the
  editor shows, so changing the layout never needs a file conversion. The side the ray hit selects the
  image.
- **Position:** texture coordinates come from the voxel's position and the side that was hit. Inside a
  group they use the group's own coordinates, so the images and their sides move and turn with it.
- **Grouping must not shift the image.** v2.5 promises that grouping never changes the picture, but a
  group has a different origin from the world. Each group definition therefore stores an offset, set
  when the group is made. After a group has been moved, ungrouping it may still shift the pattern,
  because the voxels then line up with the world again.
- **Distance:** images get smaller versions (mipmaps). Compute shaders can't choose between them
  automatically, so the shader picks one from the ray's distance and angle. Without this, distant
  walls would shimmer.
- **Storage:** an array of up to 256 different images per project. An image used by several materials or
  sides counts once. They are at most 4096 × 4096 each and use the array indexing feature that v2
  already required. Images use an sRGB format, so colours are converted correctly when read.
- **Missing images** show the plain colour and a warning.

### 6.3 Samples per pixel

`RenderSettings` gains `samplesPerPixel`, with 1, 2, 4, 8 or 16. The shader traces that many slightly
shifted rays per pixel and averages them. Cost rises in proportion.

v1 smooths edges by averaging frames while the picture stands still. During play something nearly
always moves, so this setting is what keeps edges smooth. The sample pattern must restart identically
in every frame that resets accumulation; otherwise edges shimmer.

---

## 7. Playing a character

### 7.1 Input

Scripts ask for **actions**, not keys. The project's Input panel connects them.

| Default action | Type | Default keys |
|---|---|---|
| `move` | Two directions | W A S D |
| `look` | Two directions | Mouse |
| `jump` | Button | Space |
| `run` | Button | Left Shift |
| `use` | Button | E |

Users can add, rename and change actions. This is part of the project and can be undone. `vx_present`
fills a plain `InputState` structure each frame, so tests can play back recorded input.

### 7.2 Character

A `Character` component makes a group controllable. A script decides where it goes, and the engine
handles collision.

| Setting | Meaning |
|---|---|
| Width, height | Size of the collision box; taken from the group at first |
| Jump height | In voxels |
| Step height | 1 voxel: small steps are climbed without jumping |

- Gravity is a project setting in metres per second squared, 9.81 by default. The voxel size converts
  it, which is the first real use of that number.
- **The collision box stays upright** and doesn't turn with the group.
- **Solid objects:** loose voxels are always solid. Groups are solid unless their "Solid" option is
  off. Water is never solid. A character doesn't collide with its own group.
- **Method:** movement is split into steps of at most half a voxel and handled one axis at a time. For
  turned groups, the collision box is converted into the group's coordinates and tested against nearby
  voxels.
- A moving object, such as a door, pushes the character aside.

**Moving platforms.** A character standing on a group moves with it, whether it is a lift, a boat or a
turning platform. No script is needed.

- While standing, the character's position is stored **relative to the platform**. This matters because
  scripts move platforms once per frame while characters move in fixed steps. Without it, the character
  would visibly shake on a smooth platform.
- When the platform turns, the character is carried around and turned with it.
- Jumping or walking off keeps the platform's speed, so a jump on a moving boat lands on the boat.
- Walls still stop the character. A platform can carry it into a wall, where it slides or falls off.
- If the character is squeezed between two objects, the moving one passes through it until there is
  room. Scripts can use `on_touch` to react differently.
- If the platform is removed or made non-solid, the character falls.

### 7.3 Camera

A `FollowCamera` component follows a chosen object. Distance 0 is first person; anything larger is
third person.

- The `look` action turns it. Height, turning speed and vertical limits are settings.
- In third person, it moves closer when a wall is in the way.
- In first person, the character's own group is hidden from the camera but still casts a shadow.
- Scripts can switch cameras or control one directly.

---

## 8. Water

### 8.1 For the user

**Water** is an object added from the menu. It fills a rectangular area up to a water level.

| Setting | Meaning |
|---|---|
| Area and depth | In voxels; up to 2048 × 2048 per water object |
| Material | Any material; usually a transparent one |
| Waves | Up to 4, each with height, length, speed and direction. Combining several looks more natural |

- **The surface is blocky:** each column of water is a whole number of voxels high and moves in steps.
- Solid voxels take priority, so the sea fits any coastline without preparation.
- In the editor the water stands still, with a "Preview waves" button.
- Scripts can change every setting during play, for example to start a storm.

### 8.2 How it works

Water is **not stored as voxels**. Rewriting a whole sea every frame would be wasteful. Instead:

1. The CPU calculates one height per column from the waves and the elapsed time.
2. The heights are uploaded as a small image: 2 MiB for 1024 × 1024 columns.
3. When a ray enters the water area, the shader treats every cell below the height as water.

Heights are calculated only on the CPU, so what the character feels always matches what is drawn. The
wave formula can be split into separate parts for each row and column, which avoids a costly sine
calculation for every column. An additional coarse image with the highest value per 8 × 8 columns lets
rays skip empty space above the waves.

### 8.3 Appearance

See-through water depends on v2's transparency (M10). Without it, water is opaque and everything else
still works. One addition is needed: when the camera is under water, rays must start with the water's
tint.

### 8.4 Shore contacts

The engine reports where a wave **reaches a new column of ground** or **rises against a wall**. Each
contact has a position and a strength, based on how fast the water rises.

- Particle emitters can use them directly, without a script.
- Scripts receive them through `on_shore`, at most 256 per frame. If there are more, an even sample is
  chosen.
- The coastline is worked out when play starts and updated when voxels change. Moving groups, such as
  boats, don't create contacts in v3.

### 8.5 Known limits

- Water doesn't flow, spill or fill holes.
- **Hollow objects below the water level fill with water**, including the inside of a boat.
- The character sinks and walks on the sea floor. Scripts can read `in_water` and react, for example by
  slowing down.

---

## 9. Particles

A `ParticleEmitter` creates small coloured cubes.

| Setting | Meaning |
|---|---|
| Source | A point, a box, or the shore of a water object |
| Rate, burst | Particles per second, or a number at once |
| Lifetime, size | How long they live, and how large they are in voxels |
| Speed, direction, spread | Starting movement |
| Gravity | How strongly they fall; negative values rise, like smoke |
| Colour | At the start and at the end of their life |
| On contact | Pass through, stop, or disappear |

- They are calculated on the CPU in the fixed simulation step, with at most 16,384 alive at once.
- They get their own BVH, built with the same code as the one for objects and rebuilt every frame.
- They are visible to the camera and receive light and shadow. **They cast no shadows and don't appear
  in reflections**, which keeps their cost down.
- If rebuilding is too slow, the fallback is drawing them onto the finished image using the distance of
  each pixel.

---

## 10. Data and files

### 10.1 New components

`Scripts`, `SpotLight`, `Character`, `FollowCamera`, `Water`, `ParticleEmitter`, and `Collision` (the
"Solid" option). All have `visit()` lists, so the inspector, saving, undo and the script API support
them without extra work.

### 10.2 Project folder additions

```
MyProject/
  scripts/                Lua files with readable names, edited by the user
  textures/<uuid>.png     imported images (or .jpg)
  input.json              actions and keys
  .api/                   generated: code completion and documentation
```

- The project file links each script's `Uuid` to its path. New files in `scripts/` are found
  automatically. If a script was renamed outside the editor, the editor asks for its new location.
- Materials gain a layout, six image references, a size and a filter. Group definitions gain a texture offset.
- v2.5 projects open in v3 and are upgraded when saved. This is the first real use of the file version
  numbers.

---

## 11. Modules and libraries

| Module | Contents | May use |
|---|---|---|
| `vx_play` (new) | Play world, character, water, particles, ray queries | `vx_core` |
| `vx_script` (new) | API registry, script instances, events, generated documentation | `vx_core`, `vx_play` |
| `vx_script_lua` (new) | Lua adapter. The only place where Lua types appear | `vx_script`, Lua |
| `vx_render` | Textures, spotlights, water, particles, samples per pixel | As before |
| `vx_present` | `InputState`, mouse capture | As before |
| `vx_editor` | Play controls, console, input panel | As before |
| `vx_io` | Scripts, textures, input settings | As before |

`vx_play` has no dependency on the GPU, window or Lua, so games can be tested without any of them. This
replaces the `vx_sim` module sketched in `design.md`.

**New library:** Lua (MIT licence). Images are read with stb, which is already in use.

---

## 12. Performance, testing and risks

### 12.1 Targets

Measured on the RTX 4080 Max-Q laptop with the lighthouse scene at 1080p. These are goals, not
measurements.

| Target | Value |
|---|---|
| Frame rate at 1 sample per pixel | At least 30 fps |
| CPU time per frame for scripts, simulation, water and particles | At most 8 ms |
| Delay after pressing Play | Under 0.5 s |

### 12.2 Tests

| Test | Shows that |
|---|---|
| Play, change everything possible, stop, compare | The project is untouched |
| Fixed frame time and recorded input, run twice | Play gives the same result on the same machine |
| One small test script per API function | The API works as documented |
| Scripts with errors, endless loops, huge memory use, removed objects | Bad scripts never crash the engine |
| Character against walls, steps, corners and turned groups | It never passes through or gets stuck |
| Character on a lift, a sideways platform and a turning one, at several frame rates | It stays in place on the platform without shaking |
| A material with six different images, on a still and a turned group | Every side shows the right image the right way up |
| Change values in the inspector during play, then stop | The project is untouched, and undo history is unchanged |
| Water height on the CPU against the rendered image | Both agree |
| Group a textured wall | The picture doesn't change |
| A second, minimal adapter used only in tests | The API doesn't depend on Lua |

`--headless --play <frames>` runs a scene in CI and compares the last image.

### 12.3 Risks

| Risk | Response |
|---|---|
| The API grows without a plan and becomes hard to change | Add only what the lighthouse needs; review each entry like a public promise |
| Large scripts make the game slow | Heavy work stays in the engine: water, particles, box fills |
| Constant motion makes ray tracing expensive | Measure at M11 with moving groups; samples per pixel stays a setting |
| Collision with turned groups and moving platforms is unreliable | Build it in stages: grid objects, turned groups, then platforms, with tests for each |
| Wave transparency needs many surfaces per ray | v2's surface limit applies; opaque water is the fallback |

---

## 13. What this changes in earlier documents

| Earlier | v3 |
|---|---|
| `design.md` §8.1: play mode saves and restores the scene | Play runs on a copy (§3.1) |
| `design.md` §8.1: Jolt physics in `vx_sim`, steps of 1/120 s | No physics library; `vx_play` with steps of 1/60 s |
| `design.md` §8.2: scripts write through commands | Direct changes during play (§4.5) |
| `design.md` §8.2: Lua with sol2 | Plain Lua with generated bindings (§4.9) |
| `design.md` §8.4: particles in a compute shader | Calculated on the CPU (§9) |
| v1: the 4 nearest point lights | Shared light list, a setting, and "Important" lights (§5.2) |
| v2: voxel objects ignore rotation | Still true in the editor; full rotation during play (§5.1) |
| v2 §3.4: samples per pixel later | Added (§6.3) |
| v2.5 §6.1: volumes own their chunks | Chunks are shared until changed (§3.1) |

---

## 14. Milestones

Each one adds a visible part of the lighthouse scene.

| Milestone | Contents | Done when |
|---|---|---|
| **M11** Play mode and Lua | Play world, inspector during play, API registry, Lua adapter, console, turning groups, spotlight | A script turns the lamp, and Stop leaves the project unchanged |
| **M12** Textures and samples | Textures with images per side, samples per pixel, graphics settings from scripts | Textured walls don't shimmer at a distance, and edges stay smooth in motion |
| **M13** Character | Input actions, collision, moving platforms, follow camera, ray queries | A user can walk through the door, climb the lighthouse stairs and ride a lift |
| **M14** Water and voxels | Water, shore contacts, voxel editing from scripts | Waves reach the beach, and digging changes the sand |
| **M15** Particles | Emitters, shore source | Spray appears where waves meet the sand |
| **M16** Finished sample | Full scene, API documentation, performance work | Someone outside the team can rebuild the lamp and the player from the documentation |

M12 doesn't depend on M11, and M14's water doesn't depend on M13, so parts can be built in parallel.

---

## 15. Decisions

### 15.1 Agreed by the team

| # | Decision |
|---|---|
| D29 | The lighthouse scene is v3's acceptance test |
| D30 | Lua is the first scripting language. The API is independent of it, so others can follow |
| D31 | Users never touch engine code. The API must be easy to extend |
| D32 | Scripts change the running scene directly, and Stop restores everything |
| D33 | A script affects only its own copy of a linked group |
| D34 | Script errors never crash the engine. Scripts can't access files or the network |
| D35 | Scripts are written in the user's own editor |
| D36 | Scripts can change graphics settings during play; the user's settings return on Stop |
| D37 | Both built-in water and script-driven voxels. Water is blocky |
| D38 | Collision only, no full physics |
| D39 | Samples per pixel are added; visible light beams are not |
| D40 | Play happens inside the editor only |
| D41 | Groups turn freely during play and stay on the grid in the editor |
| D42 | Custom brushes and editor tools are out of scope |
| D43 | No in-game menus or text in v3 (§1.2) |
| D44 | Water fills hollow objects below its level (§8.5) |
| D45 | Particles cast no shadows and don't appear in reflections (§9) |
| D46 | Moving platforms carry the character (§7.2) |
| D47 | A material can use different images on its sides (§6.1) |
| D48 | The inspector can be used during play; changes are lost on Stop (§3.4) |

### 15.2 ADRs to write

| ADR | Title |
|---|---|
| 0037 | Play mode runs on a copy with shared chunks |
| 0038 | One language-neutral script API with generated bindings |
| 0039 | Plain Lua as the first script language, with safety limits |
| 0040 | Scripts change the play world directly |
| 0041 | Water as a height map calculated on the CPU |
| 0042 | Own voxel collision for characters, no physics library |
| 0043 | Textures positioned by voxel coordinates, with six image references per material |
| 0044 | Characters are positioned relative to the platform they stand on |
