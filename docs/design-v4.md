# Voxel engine v4: path tracing and atmosphere

**Status:** Approved by the project owner on 2026-12-26. It is kept as it was approved: "proposed" further down is from
before that. How it is built is in the [notes](v4-notes.md).
Headings marked *(changed)* differ from draft 0.3; §17 lists every change with its reason.
**Builds on:** [`design-v3.md`](design-v3.md), [`design-v2.5.md`](design-v2.5.md),
[`design-v2.md`](design-v2.md) and [`design.md`](design.md) (v1).
**"v4" is a planning codename**, not a release version. No dates or durations are attached.

**Precedence:** each document overrides the ones before it. §14 lists what v4 changes. v3.5 (better
editor) and v3.6 (Windows and installers) come before v4 but have no documents yet. Nothing here
depends on their details.

---

## 1. Purpose

Up to v3, light travels from the sun or a lamp to a surface and stops there. **v4 makes light behave
realistically:** it bounces, bends, blurs and shows up in the air. It does this in real time, while
the user edits or plays.

### 1.1 The acceptance test: the lighthouse, day and night

v4 is finished when v3's lighthouse project, with v4's settings turned on, shows all of this:

| In the scene | Provided by |
|---|---|
| The beam sweeps through the night air | Haze and beams (§8) |
| Lamp voxels light the room around them | Glowing voxels (§5.3) |
| Daylight from one window fills the stairwell | Bounced light (§5) |
| Soft shadows that widen with distance | Light size (§5.2) |
| The sea floor looks shifted through the water | Refraction (§6) |
| Bright ripples of light on the sea floor | Caustics (§6.4) |
| Metal railings reflect softly | Blurry reflections (§6.3) |
| Sunrise and sunset, and a starry night | Sky (§9) |
| The lamp dazzles, and the eye adjusts indoors | Glow and automatic exposure (§10) |
| A large, clean picture for a poster | Capture (§4) |

### 1.2 Not in v4

| Feature | Note |
|---|---|
| Clouds | Later |
| Shaders written by users, for example for a custom sky | On the list for a later version (§9.3) |
| A calculated moon and stars | The night sky is an image (§9) |
| Video export | Later |
| Vendor-specific upscaling, generated in-between frames, AI denoising | Later, and only as optional extras |
| Blocky light, with one brightness per voxel face | A possible style option later |

---

## 2. Requirements *(changed)*

| ID | Requirement | Priority | Step |
|---|---|---|---|
| J1 | Path traced mode with bounced light, soft shadows and glowing voxels | Must | A |
| J2 | Capture: high-quality still images | Must | A |
| J17 | Adjustable number of main lamps | Must | A |
| J18 | Fast mode without visible grain, also while waves move | Must | 0 |
| J19 | Resolution that can follow the GPU time, in both real-time modes | Must | 0 |
| J22 | Every part of the renderer can be switched off, on or adjusted by the user (§3.1) | Must | 0, then with every feature |
| J20 | Water that is cheaper to draw | Must | 0 |
| J3 | Real-time path tracing with denoising and upscaling, in the editor and during play | Must | B |
| J4 | Refraction in glass and water | Must | C |
| J5 | Blurry reflections | Must | C |
| J15 | Caustics, as a switch for path tracing | Must | C |
| J6 | Visible light beams in haze | Must | D |
| J8 | Fast mode gains haze and beams, camera effects, sky and surface detail | Must for each one that is built | D–F |
| J7 | Glow and automatic exposure | Must | E |
| J16 | Sky image, with a default night sky | Must | E |
| J9 | Frosted glass | Should | C |
| J10 | Fog that is thicker near the ground | Should | D |
| J11 | Realistic sky with time of day | Should | E |
| J12 | Surface detail images: bumps, roughness, glow | Should | F |
| J13 | Background blur | Should | F |
| J14 | Ray tracing hardware as a switch | Should | F |
| J21 | Empty distances for chunks and bricks (§11.3) | Should | F |
| J23 | Experimental caustics from glass and metal in Path traced mode (§6.4) | Should | F |

**Cut order:** J23, J14, J13, J12, J10, J9, J11, J21.

**Performance has no hard targets for now.** Too many things affect it: the scene, the view, the settings and the graphics
card. These numbers are a guide, on the RTX 4080 Max-Q laptop, shown at 1080p with default settings:

| Mode | Guide value |
|---|---|
| Fast | Around 60 fps |
| Path traced, caustics off | Around 30 fps |

No step fails because of them. Instead, **every step measures the same eight views** and writes the results into `perf.md`:
lighthouse default, out to sea, low over the sea, straight down, inside the tower and the lighthouse at night, plus the
built-in village and terrain. The median and the slowest 1 % of frames are recorded, because one median in one view hides
the frames that stutter. When v4 is implemented, the team uses these numbers to decide what is worth improving.
`--headless` needs a camera option for these views.

---

## 3. Rendering modes *(changed)*

The graphics tab gains a **Mode** setting. Capture isn't a mode but an action that can be started from
either one. **The table shows what each mode starts with.** Users can change nearly all of it (§3.1).

| | Fast | Path traced | Capture |
|---|---|---|---|
| Sun and lamp light | Yes | Yes | Yes |
| Shadows | Hard | Soft | Soft |
| Ambient occlusion | One ray per pixel, filtered | Part of bounced light | Part of bounced light |
| Bounced light | No; the ambient setting stands in | Yes | Yes, more bounces |
| Glowing voxels | Look bright | Light their surroundings | Light their surroundings |
| Glass and water | Straight, tinted | Refraction | Refraction |
| Frosted glass | Partly opaque | Yes | Yes |
| Caustics | No | Off | On |
| Reflections | Sharp, fading into the sky colour with roughness; optional | Sharp to blurry | Sharp to blurry |
| Haze and beams | Coarser | Yes | Yes, finest |
| Sky, camera effects, surface detail | Yes | Yes | Yes |
| Noise handling | Filter for ambient occlusion | Denoiser | Many samples |
| Resolution | Follows the GPU time (§7.5) | Follows the GPU time (§7.5) | Fixed |

- **Fast mode must keep the mood of a scene.** In v5, players with weaker cards will run games designed
  in Path traced mode. Each feature's tests therefore include a Fast image.
- **Fast is the default.** Users turn on path tracing in the graphics tab.
- **Fast mode isn't free of noise today.** Its ambient occlusion is one random ray per pixel, and that ray causes most of
  the grain in 0.5.2. Fast mode therefore uses the first surface images, the plane filter (§7.4), the render scale and
  the upscaler of §7. It doesn't need the reuse of earlier light.
- Its reflections use one mirrored ray instead of a random one, so they add no grain.
- The ambient setting is ignored in Path traced mode, because real sky light replaces it.
- The limit of 8 lights is a setting of Fast mode. Path traced mode uses all lights (§5.2).

**Older projects keep their look.** Haze is off, the simple sky stays, exposure stays fixed, and
bending and
ripples are off, and glowing voxels don't light their surroundings (§5.3) until the user changes them. Fast mode does
change in three ways: its grain disappears, its optional reflections become sharper on slightly rough materials, and light
on the surface of water ignores shadows. The setting "All" in §3.1 brings those shadows back.

### 3.1 Everything can be adjusted *(new)*

**Rule: whatever costs time or changes the picture gets a setting.** A new pass isn't finished until users can switch it off
and change its quality. This extends v2 §3.1, which already keeps all options in one place.

| Group | Settings | Fast | Path traced |
|---|---|---|---|
| **Resolution** | Output size: 720p, 1080p, 1440p, 4K, match viewport | 1080p | 1080p |
| | Render scale: automatic, or fixed from 33 to 100 % | Automatic | Automatic |
| | Automatic: frame rate to aim for, lowest and highest scale | 60 fps, 67 to 100 % | 30 fps, 50 to 100 % |
| | Upscaler: simple, temporal; sharpness | Temporal | Temporal |
| | Samples per pixel, 1 to 16 | 1 | 1 |
| **Light** | Shadows: off, hard, soft | Hard | Soft |
| | Main lamps, 0 to 16 | 3 | 3 |
| | Other lights: all up to a limit (1 to 64), or chosen at random (1 to 8 per pixel) | All, up to 8 | Random, 1 |
| | Bounces, 0 to 8 | 0 | 2 |
| | Glowing voxels light their surroundings | Off | On |
| | Ambient occlusion while bounces are 0: off, on; distance, strength | On, 48 voxels | Not used |
| | Limit for very bright dots | Not used | On |
| **Noise** | Filter for light, reflections and shadows: a switch and a strength for each | On | On |
| | Earlier frames used, 0 to 64 | 0 | 32 |
| | Extra paths for new surfaces, 0 to 3 | 0 | 3 |
| **Glass and water** | Bending, frosting, ripples: a switch for each | Off | On |
| | Reflection and view through: one per pixel, or both | Not used | One |
| | Shadow rays for light on the surface of water: none, one, all | None | One |
| | Transparent surfaces per ray, 1 to 32 | 8 | 8 |
| | Caustics from water: off, on; sharpness of the map | Not used | Off |
| | Caustics from glass and metal, **experimental**: off, on; photons per frame (50,000 to 1 million), distance | Not used | Off, 250,000, 128 voxels |
| **Reflections** | Off, sharp, blurry; highest roughness that still gets a ray | Off | Blurry |
| **Haze** | Haze, beams: a switch for each | On | On |
| | Grid: coarse, medium, fine; share of cells updated per frame | Coarse | Medium |
| **Camera effects** | Glow, background blur, automatic exposure: a switch for each | On | On |
| **Surface detail** | Colour, bump, roughness and glow images: a switch for each | On | On |
| **Tracing** | Steps per ray, 16 to 4096 | 512 | 512 |
| | Light too weak to follow (§5.4) | Medium | Low |
| | Ray tracing hardware (§11.2) | Off | Off |

The defaults are a first proposal, and the measurements in §2 may change them. Capture has its own copy of the settings that
apply to it.

**Presets and details**

- The tab first shows the mode, a preset (**Low, Medium, High, Ultra**) and the resolution. "Medium" is the table above.
  All other settings are in groups that can be opened. After a change, the preset reads "Custom".
- Users can save their own presets under a name, and export them as a file to share.
- Each mode remembers its own values, so a change in Fast mode doesn't affect Path traced mode.
- Every changed setting is marked and has its own reset button, next to "Reset to defaults" for all.
- **Each switch shows what it costs:** the GPU time of its pass, from the same measurement as the Stats panel. This is also
  how the team finds out what to improve.

**Mixing modes.** Modes are starting points. Fast mode with soft shadows or one bounce is allowed, and so is Path traced
mode without the filter. A setting that needs another one says so and is greyed out with the reason. For example, soft
shadows without a filter are allowed but marked as grainy, while caustics from water need bending and ripples.

**Who owns what.** Graphics settings belong to the user and their computer. The look of a scene belongs to the project: the
colour of the haze, the strength of ripples, the size of a lamp. The user's switches can turn an effect off or make it
cheaper, but they never change the project. Scripts can read and change graphics settings during play (v3 §4.7), and the
user's own values return on Stop. Whether a game may lock settings is a question for v5.

**Tests and headless runs** use the built-in defaults, as in v2 §3.3, but always with a fixed render scale of 100 %.
An automatic scale would make every picture depend on the speed of the machine.

**What stays fixed.** The rules that decide when an earlier frame may be reused (§7.1), the order of the passes, and the
limits that protect memory and the driver. A wrong value there gives a broken picture, not a different one.

---

## 4. Capture *(changed)*

Capture renders one still image with far more samples than real time allows.

| Setting | Values |
|---|---|
| Size | Any, up to 8K (33 million pixels), independent of the window |
| Quality | Draft 64, Good 512 or Best 4096 samples per pixel, any other number, or "until I stop" |
| Bounces | 0 to 32, 8 by default |
| Everything else | The settings of §3.1 that apply, with their own values and presets |
| Format | PNG, or `.hdr` with the full brightness range for editing in other programs |

- The image improves on screen while it renders. The user can save at any time, continue or cancel.
- It works in the editor and while a game is **paused**. The scene is locked until the capture ends.
- No upscaling. Denoising is a switch, off by default. Rooms lit through a small window can stay grainy at 512
  samples, and the filter of §7.4 exists anyway.
- **The dialog shows the expected time,** measured from the first samples, and the image can be saved at any point. An 8K
  image has 36 times the pixels of a 1280 × 720 frame, so "Best" can take from ten minutes to more than an hour.
- Selections, grids, icons and gizmos never appear.
- Work is sent to the GPU in small pieces of about 50 ms. The window stays responsive, and the
  operating system doesn't mistake a long capture for a crashed driver.
- The running average uses 32-bit floats (§12.1): 530 MB at 8K. The image for display and the copy for saving come on
  top, up to about 1.2 GB together. Saving in strips keeps the copy small. The total is checked before it starts.

**Capture is also the reference for real time.** It has a **"Match real time"** preset for this: the same bounces, the same
brightness limit (§5.4), the same caustics and haze. Only with this preset does a lasting difference come from
denoising or upscaling alone. With the normal settings, 8 bounces against 2 already look different. That is why it is built first, even
though real time has priority: whenever a design choice helps one and hurts the other, real time wins.

---

## 5. Path tracing

### 5.1 The basic loop *(changed)*

v1's `sampleRadiance()` was written as a loop for exactly this step. Each path starts at the camera. At
every surface it collects light, picks a new direction that suits the material, and continues. Real
time uses 2 bounces by default, set in the graphics tab.

Random choices come from a blue-noise sequence, which spreads grain evenly and makes it easier to
remove. **The sequence moves on in every frame and never restarts** when the camera, a wave or a voxel moves. Today it
restarts after every change. Reusing earlier frames would then average the same random choice again and again. Tests
stay repeatable because they start at a fixed frame number.

After the last bounce, the path takes the sky's average light, weakened by how closed in the place is, instead of
black. Otherwise rooms get too dark with 2 bounces. The white object test (§13.2) runs with this switched off.

A ray that runs out of steps counts as dark on a bounce and as blocked towards a light. Today it shows the sky, which
would let light into closed rooms.

### 5.2 Light from the sun and lamps *(changed)*

Lights gain a size: the sun an angle, 0.53° by default, and lamps a radius. **Size is what makes shadows
soft.**

Lights fall into two groups:

| Group | Method | Why |
|---|---|---|
| **Main lights:** the sun, and lamps marked "Important" | Brightness calculated exactly for every pixel; only the soft shadow is sampled and denoised | The turning lighthouse lamp never leaves trails, because its brightness doesn't rely on earlier frames |
| **All other lights** | A few candidates are picked at random, favouring strong ones, and the most useful is used | The cost stays the same with 10 or 1000 lamps |

At bounces, one light of either group is chosen.

**Number of main lamps.** A graphics setting from 0 to 16, 3 by default. Each one adds a ray per pixel and
its own beam (§8), so the setting shows a note about its cost. If more lamps are marked than the setting
allows, those with the strongest effect at the camera are used. The others still light the scene like
ordinary lamps, but without a beam. The Stats panel then shows, for example, "5 marked, 3 used". Scripts can
change the number during play, like any graphics setting.

A lamp that gains or loses its place among the main lamps fades over 0.5 s, and it must be clearly stronger than another
one to replace it. Otherwise shadows and beams would jump as the camera moves.

**All other lights need a list per region.** Picking a few candidates from thousands of lamps mostly finds lamps that are
far away. Each region of 32³ voxels with something visible in it keeps its 32 strongest lights, updated a few regions per
frame. Candidates come from that list, plus one from the full list, so nothing is lost.

**Falloff.** Today a lamp's light depends on its range and doesn't fall with the square of the distance. Glowing voxels
do. Lamps get a **Falloff** setting: "By range" for older projects, "Physical" for new lamps. The test that compares a lamp
with glowing voxels (§13.2) needs "Physical".

### 5.3 Glowing voxels *(changed)*

Emission becomes real light. Waiting for random paths to hit a small lamp would be very noisy, so
glowing voxels are also entered in the light list:

- Each 8³ brick with exposed glowing voxels becomes one entry with its total strength.
- Entries belong to the group definition, so linked copies share them. They are updated together with
  changed chunks.
- The list holds up to 65,536 entries. Bricks beyond that aren't dropped: they are marked, and rays that hit them collect
  their light. That is grainier, but no light is lost.
- **No light is counted twice.** Where both ways can find a glowing voxel, the two results are weighted by how likely each
  one was (multiple importance sampling). A fixed limit between "rough" and "smooth" would show as an edge on materials
  with a roughness image.
- **Materials gain "Lights its surroundings".** It is on for new glowing materials and off in older projects. Users had to
  put a lamp beside glowing voxels until now, so those rooms would otherwise become too bright.

### 5.4 Very bright dots *(changed)*

Occasionally a random path finds extremely bright light and leaves a white dot. Real time limits the
brightness of bounced light to prevent this, which loses a little energy. Capture has no such limit.

**Limits follow the exposure.** The tracer skips light below a fixed brightness (`kUnseen`), because the present tone
mapping shows it as black. With automatic exposure, a dark room is brightened and the missing light becomes visible. In
real time, this limit and the one above are divided by the exposure of the previous frame. Capture doesn't skip any light.

---

## 6. Glass, water and reflections

### 6.1 Material settings *(changed)*

| Setting | Change |
|---|---|
| **Bending** | New. 1.0 means none, water is about 1.33 and glass about 1.5. The editor offers these as presets |
| **Casts caustics** | New, on by default. Only matters when caustics are switched on (§6.4) |
| **Frosting** | New, for transparent materials. 0 is clear, higher values are frosted. Roughness keeps its meaning: how blurry the reflection on the surface is |
| **Lights its surroundings** | New, for glowing materials (§5.3) |

Transparent materials always reflect a little, even without bending, so plain window panes still look
like glass.

**Upgrading old projects:** Frosting is 0 in older projects, and roughness isn't touched. Setting roughness to 0 instead
would change old windows even in Fast mode, because roughness already controls their highlight and sky reflection.

### 6.2 Refraction *(changed)*

v2 prepared a single function that decides where a ray goes after a transparent surface. It now bends
the ray, using the bending values on both sides of the surface. Tint by distance stays as it is.

**Leaving a material becomes a surface, too.** Today a ray that goes from glass or water into the air continues without
an event, so it could bend on the way in but never on the way out. The way out now bends the ray, and reflects it back
inside where the angle is too flat (total reflection). That is also what a diver sees when looking up.

- **Each pixel follows one way in Path traced mode:** the reflection or the view through, chosen by how much each one
  contributes, in a pattern that changes every frame. The denoiser joins them. Following both would trace and denoise two
  pictures in every water pixel, which are already the slowest ones. Capture follows both, and users can choose to do so in
  real time (§3.1).
- The surface of water and glass receives only reflected sunlight and lamplight. It gets no shadow ray of its own for each
  main light: one of them is chosen.
- **Fast mode always shows the view through,** as today. It doesn't reuse earlier light, so choosing one way at random would
  add grain. Its water becomes cheaper through more coarse levels and by leaving out the shadow rays for light on the
  surface itself.
- **The first surface images describe what is seen,** which is the ground under the water or the reflected object, together
  with the water surface in front of it. The denoiser can then use the flat faces of the ground.
- **Shadow rays pass straight through** while caustics are off. A window lights a room and coloured glass
  casts coloured light, but light isn't focused into patterns.
- Water keeps its blocky surface, so waves look like moving blocks of glass.

### 6.3 Reflections *(changed)*

In Path traced mode, reflections are on by default, and roughness controls how blurry they are. The
"Reflections" setting exists in both modes (§3.1). As in v3, particles don't appear in reflections.

### 6.4 Caustics *(changed)*

Caustics are the bright patterns that appear where water, glass or polished metal bends or reflects light
onto another surface. Path traced mode has a switch for them, **off by default**, because they cost extra
time. Capture has its own switch, on by default.

**Blocky water needs ripples.** Flat surfaces bend all light by the same angle, so they shift it without
focusing it. The top of every water column is flat, so caustics alone would give shifted rectangles instead
of the familiar dancing lines. Water therefore gains a **Ripples** setting with strength, size and speed.
Ripples only change the direction in which light is bent and reflected. The surface itself stays blocky.
They work in Path traced mode and Capture, with or without caustics. In the same way, glass shows clear
patterns only with a bump image (§11.1).

**Caustics work in Path traced mode and in Capture.** Only the way they are calculated differs, because Path traced mode has
a few milliseconds for each frame and Capture has as long as it needs.

**Path traced mode: a caustics map.** Ripples are a sum of small waves. If each of them fits a whole number of times
into 64 voxels, their sum repeats every 64 voxels. The pattern of light that they make is then calculated once per frame, for
one tile and 6 depths:

1. A grid of 256 × 256 points per depth follows the sunlight through the ripples to the ground.
2. Where the points move together, light is brighter; where they spread, it is darker. The average is exactly 1.
3. A shadow ray from the ground passes the water as before. Its light is multiplied by the map at the place and depth
   where it crossed the surface.

The map has no grain, needs no history, and its cost doesn't depend on the size of the sea. It covers the sun and water.
For main lamps, each lamp uses the map of the nearest of a few directions. That is approximate.

**Capture: photons.** Paths from the camera almost never find focused light. In Capture, the main lights send out light
paths, called photons, towards bending or mirror-like materials and water. They are stored in small cells on the voxel
faces, over many passes, with cells that become smaller. This covers water, glass and metal.

**Why Path traced mode doesn't use photons for water.** On a sea of 1024 × 1024 voxels with cells of 1/8 voxel, one million photons per frame
are 0.015 per cell. A recognisable pattern needs about one. Capture reaches that by collecting photons over many passes, but
in real time the pattern has already moved on.

**No light is counted twice.** The map only redistributes the light of the straight shadow rays. In Capture, photons
replace the straight shadow rays of the main lights for materials that bend light and cast caustics. The "Window" preset
switches "Casts caustics" off, so its light stays clean and straight.

**Experimental: glass and metal in Path traced mode.** A separate setting, **off by default**, brings photons to glass and
metal near the camera. That can work where the sea can't, because the objects are small. In a small simulation, a pane of
32 × 32 voxels needed about 250,000 photons per frame for a clear pattern. It has only been tried there, not in the renderer.

- **What gets photons:** groups and chunks with materials that cast caustics and have bending, or are metal with a roughness
  of at most 0.3. Blurrier metal spreads its light too far to show a pattern. The nearest ones within a chosen distance
  share the photons, depending on how large they appear to the light.
- **Where they land:** in cells of 1/8 voxel on the voxel faces near those objects, kept in a hash table of fixed size. The
  cells keep a few earlier frames, and drop them when the object or the light moves.
- **No light is counted twice.** Photons from glass replace its straight shadow rays. At the edge of the chosen distance,
  both are blended, so nothing jumps. Metal only adds light. Other paths must then not find the sun or a main lamp in a
  reflection after a rough surface, as this would add the same light again.
- **Water** is passed in a straight line by these photons, with its tint. Its own pattern still comes from the map.
- **What to expect:** flat metal throws plain bright patches, and flat glass shows no pattern at all. Dancing or curved lines
  need a bump image (§11.1), so this comes after them in step F.
- **Cost:** 250,000 photons need roughly 750,000 ray searches, about 10 to 25 % more than path tracing alone. The number of
  photons and the distance are settings (§3.1).

If it turns out too grainy or slow, it is removed without affecting anything else.

Only main lights create caustics. The map should cost little, about 1 ms per frame as a guide value.

---

## 7. Real time *(changed)*

With one path per pixel, the raw image is very grainy. Each frame therefore goes through these steps. Steps 1
to 6 run at the reduced resolution from §7.5. Fast mode uses the same list without step 3, and step 4 only for ambient
occlusion:

```
 1. first hit     what each pixel shows: surface, material, position, movement
 2. light         main lights, other lights, bounces, caustics if switched on
 3. reuse         combine with earlier frames
 4. smooth        blend neighbouring pixels on the same surface
 5. combine       multiply by surface colour, add glass layers and particles
 6. haze          add air and beams
 7. upscale       to the output resolution
 8. effects       blur, exposure, glow, tone mapping
```

### 7.1 Reusing earlier frames *(changed)*

For every pixel we know the object, the voxel and the exact position on its face. With the object's
transform from the previous frame, we can calculate exactly where that point was, even on a turning
door.

- Earlier light is used only if it came from the same object, the same face direction and the same
  plane. Otherwise it is discarded.
- **Diffuse light, reflections and the shadow of each main light have separate histories**, because they move differently
  on screen. The caustics map needs none, and the experimental photons keep theirs in their cells.
- Surface colour is removed before denoising and added back afterwards, so textures stay sharp.
- Reflections and views through glass use the distance along the bent path to estimate movement. This is
  approximate, so fast movement can blur them for a moment. While water has ripples, its views use at most 4 earlier frames.
- The shadows of all main lights share one or two images with 8 bits per light, and one filter pass handles four at a time.
  The cost then doesn't rise with every lamp.

### 7.2 Waves *(changed)*

v3's waves move in whole voxels: one block of water disappears and another appears. In the lighthouse, this affects about
15 % of the water pixels from one frame to the next at 30 fps. The others keep their history without a special rule.

- **Sides of steps are the main problem.** They are about a quarter of all water pixels, and more than 40 % of them are new
  in each frame. They have no history, so they use §7.3 and take their light from the neighbouring tops if there is none.
- The top of a water column may reuse the light from the same column in the previous frame, even if its height changed by
  one voxel. The previous height map is kept for this. It helps in few pixels, so build it last.
- **What is seen through water keeps the history of the ground,** not of the water surface. Water lets most light pass,
  so little of what a pixel shows belongs to the surface.

### 7.3 New surfaces

When something comes into view or a voxel changes, there is no history. These pixels get up to 4 paths
instead of 1 and are smoothed more strongly for the first frames.

### 7.4 Smoothing *(changed)*

Neighbouring pixels are blended in several passes with growing distance, but only on faces with the same direction, in the
same plane or at most 2 voxels in front of or behind it, with less weight. Slopes and round shapes consist of steps only one
voxel deep, so the strict rule would leave them grainy.
Voxels make this reliable: faces are perfectly flat, and their direction is known exactly. Light stays
smooth across neighbouring voxels, as decided, and doesn't leak around corners, except across steps of 2 voxels.

When nothing changes, more frames are collected and the smoothing fades out. A still picture in the
editor keeps improving, as it does in v1. Its average uses the 32-bit image of §12.1.

### 7.5 Resolution and upscaling *(changed)*

| Render scale | Rendered for 1080p output |
|---|---|
| Native | 1920 × 1080 |
| Quality | 1280 × 720 |
| Performance | 960 × 540 |
| Any fixed value | 33 to 100 % per axis |
| **Automatic (default)** | Whatever comes closest to the chosen frame rate, within the user's limits (§3.1) |

**Automatic** helps to keep the frame rate steady in scenes we don't know. It only ever changes the render scale, never
another setting, and it doesn't promise the frame rate: at the lowest scale, a heavy scene still runs slower. It measures the GPU time of
the last frames and changes the render scale in steps of about 5 %. It lowers it at once after two slow frames and raises
it slowly. The user chooses the frame rate to aim for: 30, 60, 120 fps, any other value, or the refresh rate of the screen.

Images are created once at full size, and each frame uses only a part of them. Today a change of resolution waits for the
GPU and creates new images, which would cause a hitch.

The upscaler also needs a mask for water, particles and glass, where movement can't be known exactly, and small shifts of
the camera rays in every frame. The names match those of FSR, where 1.5 times per axis is called "Quality".

v1's resolution setting now means the output size. Editor panels, icons and gizmos are always drawn at
full resolution.

### 7.6 Libraries *(changed)*

| Library | Decision |
|---|---|
| **NVIDIA NRD** (denoiser) | Not used. Its [licence](https://github.com/NVIDIA-RTX/NRD/blob/master/LICENSE.txt) isn't permissive and rules out combining it with open-source licences, which breaks our library rule. We write our own |
| **Arm ASR** (upscaler) | Test first. It is [based on FSR 2.2.2 and MIT-licensed](https://github.com/arm/accuracy-super-resolution), and has a [Vulkan version for own engines](https://learn.arm.com/learning-paths/mobile-graphics-and-gaming/get-started-with-arm-asr/04-generic_library/). Native Linux use isn't confirmed |
| **AMD FSR 3.1** (upscaler) | Test second, from [FidelityFX SDK 1.1.4](https://gpuopen.com/amd-fidelityfx-sdk-1/), whose source is MIT-licensed and supports Vulkan. That version is a dead end: SDK 2.3 had no Vulkan, and [SDK 2.4 brings it back only as DLLs](https://www.gamingonlinux.com/2026/10/amd-fsr-sdk-2-4-is-out-with-fsr-upscaling-4-1-2-for-older-hardware-and-vulkan-support/), which a native Linux program can't load |
| **Own upscaler** | The fallback if neither works on Linux. It uses the same inputs |

Both tests happen in step 0 with a fixed time limit, because Fast mode needs the result.

Check versions and licences again when step 0 starts.

---

## 8. Haze and beams

### 8.1 For the user

A beam can only be seen when there is something in the air to light up. Haze and beams are therefore one
feature, set in the scene settings:

| Setting | Meaning |
|---|---|
| **Visibility** | How far you can see through the haze, in voxels. "Clear" turns it off |
| **Colour** | Colour of the haze |
| **Glare** | How much brighter haze looks when facing the light |
| **Ground fog** | Extra density near the ground, with a height and a strength |

Beams come from the **main lights** (§5.2): the sun and the lamps marked "Important", up to the number set in
the graphics tab. Other lamps light surfaces but don't show beams.

### 8.2 How it works *(changed)*

1. The visible space is divided into a coarse grid of 160 × 90 × 64 cells. Each cell stores whether each
   main light reaches it. One ray for every cell and light would be 3.7 million rays per frame with the sun and 3
   lamps, about as many as all of path tracing in a simple view. Each frame therefore updates one eighth of the cells,
   and only those in front of the first surface and inside the lamp's range and beam. A cell that the beam newly reaches
   is updated at once. A lamp that turns in place doesn't invalidate cells, because only its position counts. The size of
   the grid and the share of cells are settings (§3.1). The defaults should stay near 500,000 rays per frame.
2. For every pixel, the exact stretch of the view ray inside each beam is calculated and sampled. The
   shape and direction of the beam come from the lamp's current position, and only the shadowing comes
   from the grid.

The beam therefore has a clean edge and turns without a trail, although the grid is coarse.

- **Fast mode** uses a grid of 80 × 45 × 32 cells. Walls still block beams, but less precisely.
- **Capture** skips the grid and traces shadow rays directly.
- In reflections and through glass, haze only fades distant objects. Beams don't appear there.

---

## 9. Sky

The scene settings offer three kinds of sky:

| Kind | Meaning |
|---|---|
| **Simple** | The existing two-colour sky |
| **Image** | A 360° picture around the scene |
| **Realistic** | Colours calculated from the time of day, with an image at night |

### 9.1 Sky images

- Users can choose their own panorama as PNG, JPEG or `.hdr`, and set its brightness and rotation.
- **The engine ships with a default night sky with stars.** The lighthouse scene uses it. It must be made by
  the team or come from a source with a free licence.
- The image also lights the scene: directly in Path traced mode, and through the ambient light in Fast mode.
- With an image, the sun stays under the user's control. Moonlight, for example, is a dim, bluish sun placed
  where the image shows the moon.

### 9.2 Realistic sky

| Setting | Meaning |
|---|---|
| Time of day | 0 to 24 hours; scripts can change it during play |
| Sun path | How high the sun climbs, and which way is north |
| Air | From clear to dusty, which affects the colour of sunsets |
| Night image | Fades in after sunset. The default night sky, unless the user picks another one or none |

- The direction and colour of the scene's sun are calculated from the time. Its inspector shows these
  fields greyed out, with an explanation.
- After sunset there is no sunlight. Only the night image and the scene's own lamps give light.
- Fast mode calculates its ambient light from the sky, so it also gets darker at night.
- **Method:** Hillaire's 2020 model, *A Scalable and Production Ready Sky and Atmosphere Rendering
  Technique*. It handles sunsets and stores its results in small lookup images that are recalculated only
  when the sun or air changes.

### 9.3 Prepared for custom shaders

All passes ask one shader function for the sky colour in a direction. When users can write their own shaders
in a later version, a custom sky only has to replace that function.

---

## 10. Camera effects

A new `CameraEffects` component on cameras. It is saved with the project and can be undone, because it
belongs to the look of the scene.

| Effect | Settings |
|---|---|
| **Exposure** | Fixed or automatic. Automatic has a speed and a darkest and brightest limit, so night still looks like night |
| **Glow** | Strength and size |
| **Background blur** | Focus distance or automatic focus on the centre, and strength |

- Users can turn off glow, background blur and automatic exposure in their graphics settings. Without automatic exposure,
  a fixed value is used, which the user can adjust. Exposure itself is always active, because a scene could otherwise be
  unreadable.
- The editor's fly camera uses the active camera's effects, with a switch to preview without them.
- In real time, background blur is applied to the finished image. Capture simulates a real lens, which is
  more accurate around edges.
- New projects start with automatic exposure. Older ones keep a fixed exposure that matches v3.

---

## 11. Surface detail and faster rays *(changed)*

### 11.1 Surface detail

In v3, a material can have one colour image for each side. Each side can now have three more:

| Image | Effect |
|---|---|
| **Bumps** (normal map) | Fine relief that reacts to light |
| **Roughness** | Shiny and dull areas on the same surface |
| **Glow** | Parts that emit light, such as windows at night |

- They share the layout, size and filter of the colour image.
- Bump images exist in two conventions, so the import has a "Flip" option.
- For lighting, a glow image counts with its average brightness (§5.3).
- The limit rises from 256 to 1024 images on cards that support it. A 1024 × 1024 image takes about 5.3 MiB
  of GPU memory, so the Stats panel shows the total and the editor warns before memory runs out.

### 11.2 Ray tracing hardware

Many cards can find objects faster with dedicated hardware, through `VK_KHR_ray_query`. It replaces only
the search for objects and chunks. Inside a chunk, our own voxel traversal stays.

- It is a switch in the graphics tab, off by default and greyed out on cards without support. The Stats panel
  shows the time per pass, so users can see whether it helps.
- It is never required, and both ways must produce the same image. Tests compare them on real hardware.
- Water and particles keep their own methods.

### 11.3 Empty distances

Most steps of a ray cross empty space: 59 to 76 % in views on land. Each empty chunk and brick can store how far the space is
empty in each of the six directions, so rays cross it in one step. [NAADF](https://diglib.eg.org/bitstream/handle/10.1111/cgf70413/cgf70413.pdf)
does this in an editable voxel world and reports camera rays 3.1 to 4.4 times as fast. We already skip empty blocks, so
expect less.

It helps every ray, in every scene, on every card, without a second way to trace. It should therefore be tried **before**
ray tracing hardware. The unused bits of empty table entries can hold the distances.

---

## 12. Technical design

### 12.1 From one shader to many passes *(changed)*

v1 does everything in one compute shader. v4 needs about a dozen. The design stays simple:

- **A pass list** in C++ runs the passes in a fixed order. Each pass states which images and buffers it
  reads and writes, and a small helper adds the right barriers. This avoids hand-written barriers without
  building a complete render graph.
- **Descriptors:** one shared set for scene data, used by every tracing pass, plus one small set per pass.
  Passes with history have two prepared sets and alternate between them each frame.
- **Per-frame data** moves from push constants to a small uniform buffer per frame in flight. The previous
  camera and other new values no longer fit into 128 bytes.
- **Brightness stays unlimited until the end.** Passes use 16-bit floating-point images, **except for long averages:**
  Capture and the still picture in the editor keep 32-bit ones, as today. A 16-bit average stops improving after about
  1000 samples and then drifts. Tone mapping moves out of the trace shader into the last pass, in both modes.
- One queue and two frames in flight stay as they are.

**Making everything adjustable without slowing it down**

- **A switched-off pass doesn't run** and its images are freed. Its result is replaced by a neutral value, such as "no
  occlusion", so later passes need no special case.
- **Numbers go into the uniform buffer,** so changing them is immediate and needs no new shader.
- **Only a few switches become shader variants,** where a permanent check inside the ray loop would cost time. Every such
  switch doubles the number of variants. The single shader already has 16, and ten more switches would make 16,384. Splitting
  it into passes keeps the number per pass small.
- **New variants are compiled in the background** while the old picture stays. Today the frame waits for the compiler, which
  users notice as a pause.
- **Settings stay in `visit()` lists** with a range, a help text, a group, what they need, and whether a change causes a
  hitch. The tab, the settings file, the command line and the script reference are generated from them.

### 12.2 Changes to existing data *(changed)*

| Structure | Change |
|---|---|
| `MaterialAsset` | Bending, frosting, casts caustics, lights its surroundings; bump, roughness and glow images |
| `SunLight`, `PointLight`, `SpotLight` | Size; falloff for lamps |
| `Water` | Ripples |
| `Environment` | Haze, ground fog, kind of sky, sky images, time of day |
| `CameraEffects` | New component |
| `VolumeInstance` | Transform from the previous frame and a permanent ID |
| `RenderSettings` | Mode, and one set of the values in §3.1 for each mode |

All of these have `visit()` lists, so the inspector, saving, undo and the script API support them
automatically. File versions increase, and older projects are upgraded as described in §3 and §6.1.

### 12.3 Details that need care

- **Picking** gets its own single ray. The image is now rendered at a lower resolution, so the pixel under
  the cursor is no longer precise enough.
- **Selection highlights and dimming** are added after lighting. Otherwise a highlighted object would cast
  coloured light on its surroundings.
- **Particles** are lit by the main lights only and skip the denoiser, so they stay sharp.
- **The player's own group** in first person stays invisible to the camera, but appears in shadows and
  reflections.
- **Editing** clears history only where voxels changed.

No new modules are needed. `vx_render` gains a folder with one file per pass.

---

## 13. Performance, testing and risks

### 13.1 Guide values for the frame time *(changed)*

These tables show how the time **could** be divided. They aren't measurements or limits. They help to see which pass is
unusually expensive.

Path traced mode at 30 fps, at 1280 × 720, 33.3 ms:

| Part | Guide |
|---|---|
| First hit and main lights | 8 ms |
| Other lights and 2 bounces | 10 ms |
| Reuse and smoothing | 5 ms |
| Haze and beams | 2 ms |
| Upscaling | 2 ms |
| Camera effects | 1.5 ms |
| Uploads and interface | 1 ms |
| Reserve | 3.8 ms |

Caustics are not included.

Fast mode at 60 fps, 16.7 ms:

| Part | Guide |
|---|---|
| Tracing, all rays | 9 ms |
| Ambient occlusion filter | 0.7 ms |
| Haze and beams | 1 ms |
| Upscaling | 1.5 ms |
| Camera effects | 1.5 ms |
| Uploads and interface | 1 ms |
| Reserve | 2 ms |

With the sun and 3 main lamps, a pixel without glass or water needs up to 10 rays, or about 9 million rays per frame at
1280 × 720. Water and glass need more: a prototype that follows both ways averaged 9.4 searches of the scene per pixel low
over the sea, with 38 in the worst 1 % of pixels. With one way per pixel and no light rays at the water surface it averaged
4.0, so the rules of §6.2 should end between 4 and 5.

**Measure early.** At the start of step A, before Capture is finished, run the eight views of §2 at 1280 × 720 with one
path per pixel and no denoiser. A loop without soft shadows or glowing voxels is enough for this. If
tracing alone takes much more than the 18 ms in the table, look for savings before building the denoiser, because every
later pass comes on top.

**Ways to save time.** All of these are settings, except empty distances. A good order for the "Low" preset is: a lower
render scale, coarser haze, bounced light for every second
pixel, empty distances (§11.3), one bounce, ray tracing hardware. One bounce saves only 2 to 7 % of the steps outdoors,
but about a third inside the tower.

### 13.2 Tests *(changed)*

| Test | Shows that |
|---|---|
| Fast mode images for v3 scenes, before and after splitting the shader | Older scenes look the same |
| A white object in evenly white light becomes invisible | No light is lost or invented |
| A lamp made of voxels compared with a normal lamp of the same strength | Glowing voxels are counted once |
| Real time compared with Capture ("Match real time"), still and along a recorded walk | Denoising stays close to the truth |
| The eight views of §2, 600 frames each | Nothing: median and slowest 1 % are recorded in `perf.md`, not judged |
| Each setting of §3.1 changed alone, lowest and highest value, in both modes | No crash, no validation message, and the picture changes only where it should |
| Random combinations of settings, 200 per run, changed while playing | Settings work together, and memory is freed again |
| The four presets in both modes | Reference images for what most users see |
| Fast mode with waves and a still camera: grain against 64 samples | The filter works while accumulation can't |
| Two frames with a still camera have different random choices | The sequence doesn't restart |
| A dark room at high exposure compared with Capture | No light is cut off too early |
| A diver looks up through flat water | Total reflection outside of the bright circle |
| Switch off a lamp and measure how long its light remains | No visible trails; gone within 0.25 s |
| Waves for 300 frames, measuring brightness changes | The sea doesn't flicker |
| Caustics on and off: a flat glass block, water with and without ripples, the "Window" preset | Total light stays the same; ripples focus it |
| Experimental caustics: a bumped pane and a metal mirror compared with Capture, also while walking past the distance limit | Same pattern, same total light, no jump |
| Mark more lamps as Important than the setting allows | The strongest are used, and all still give light |
| Turn the beam quickly past a wall | Clean edge, no trail, blocked by the wall |
| Open old projects with glass, sky and fixed exposure | Upgrades keep their look |
| The same image with and without ray tracing hardware | Both methods agree |

CI renders small Path traced images on lavapipe with fixed random numbers. Speed and hardware tests run on
the team's machines.

### 13.3 Risks

| Risk | Response |
|---|---|
| Real time is slower than hoped | Early measurement at the start of step A; presets and the savings above; Capture and Fast still work |
| So many settings that users get lost | Presets first, details in groups, cost shown at each switch |
| Combinations that nobody tested | Random combinations in CI; a setting says what it needs |
| Denoising looks smeared or leaves trails | Exact main lights, strict reuse rules, comparison with Capture |
| Glass and water stay noisy in motion, because each pixel follows only one way | Accept more smoothing there. If that isn't enough, follow both only where the reflection is strong |
| Repeating caustics become visible on a large sea | Two maps of different size, blended |
| Experimental caustics from glass and metal are grainy or slow | Off by default and marked as experimental; removed if they don't work |
| Neither Arm ASR nor FSR 3.1 works on Linux | Own upscaler with the same inputs |
| Many passes cause synchronisation errors | Barriers from the pass list, synchronisation validation in CI |
| Fast and Path traced drift apart | Every feature is tested in both modes |
| **If screen-based denoising isn't good enough** | Store light on the voxel faces themselves, where it survives camera movement. This needs more memory but suits voxels well |

---

## 14. What this changes in earlier documents *(changed)*

| Earlier | v4 |
|---|---|
| v1: no random noise, no denoiser | v1 already had one random ambient occlusion ray. Fast mode filters it, Path traced mode has a denoiser |
| v3 §6.3: the sample pattern restarts after every change | It moves on in every frame (§5.1) |
| v3 §12.1: speed targets | Guide values, and measurements in eight views (§2) |
| v2 §3.1: one place for every option | Still true, extended to every pass, with presets and values for each mode (§3.1) |
| v1 §6.1, §6.7: one shader and one descriptor set | Several passes (§12.1) |
| v1 §6.5: tone mapping in the trace shader | Separate last pass |
| v1 §6.6: hardware ray query deferred | Optional (§11.2) |
| v1 F8: render resolution | Now the output size, plus a render scale (§7.5) |
| v2 §6.3: picking inside the trace shader | Its own ray (§12.3) |
| v2 §7: rays pass straight through glass | Still true for Fast mode, and for shadows while caustics are off (§6.2) |
| v2: glass is always clear | Frosting (§6.1) |
| v3 §5.2: beams aren't visible; limit of 8 lights | Beams added; the limit applies to Fast mode only |
| v3 §6.2: up to 256 images | Up to 1024 (§11.1) |
| v3 §8: water settings | Ripples added (§6.4) |

---

## 15. Steps *(changed)*

Milestone numbers follow once v3.5 and v3.6 have theirs.

| Step | Contents | Done when |
|---|---|---|
| **0** Steady and clean Fast mode | Pass list, first surface images, filter for ambient occlusion, sequence that moves on, automatic resolution, upscaler test, more coarse levels and no shadow rays on the surface for water, presets and settings for each mode, camera option for `--headless` | Fast mode shows no visible grain in the eight views, and each of these parts can be switched off |
| **A** Path tracer and Capture | Unlimited brightness, bounced light, soft shadows, glowing voxels, Capture, first speed measurement | A clean Capture of the stairwell, lit by one window |
| **B** Real time | Reuse, one way per pixel for water and glass, smoothing, water rule, upscaling | A walk through the lighthouse scene with waves shows no visible grain, and its speed is recorded |
| **C** Glass, reflections, caustics | Refraction, blurry reflections, frosted glass, ripples, caustics map, then photons in Capture | The sea floor shifts under water with light dancing on it, and railings reflect softly |
| **D** Haze and beams | Haze, beams, ground fog, both modes | The beam sweeps through the night with a clean edge |
| **E** Sky and camera effects | Glow, exposure, sky images, default night sky, realistic sky | A full day and night pass in one minute and look right throughout |
| **F** Remaining items | Empty distances, surface detail, background blur, experimental caustics from glass and metal, ray tracing hardware | Each one works or has been cut on purpose |

**In every step,** a feature is done only when its settings from §3.1 work, too.

**Step 0 can be released on its own.** It improves every existing project, and steps A to F build on all of it.

Steps D and E need the pass list from step 0, but not the denoiser. They can be built alongside B and C.

---

## 16. Decisions

### 16.1 Agreed by the team *(changed)*

The text of the decisions is that of draft 0.3. The last column says what this revision asks the team to change.

| # | Decision | Proposed change |
|---|---|---|
| D49 | Graphics come before shareable games: v4 is graphics, v5 is games | None |
| D50 | Windows support is a separate step, v3.6 | None |
| D51 | Three ways to render: Fast, Path traced and Capture. Real time has priority over Capture | None |
| D52 | Light is smooth across voxels, not one brightness per face | None |
| D53 | Light beams and refraction are must-haves. There is no "could have" list | None |
| D54 | We write our own denoiser. FSR 3.1 is used only if it works on Linux | FSR 3.1 is one of two candidates (§7.6) |
| D55 | One haze setting drives beams and fog | None |
| D56 | Camera effects are saved with the project; users can turn them off | Keep; also applies to automatic exposure |
| D57 | Ray tracing hardware is optional, never required | None |
| D58 | Fast mode gets the cheap features: sky, camera effects, surface detail, simpler haze and beams | Fast mode also gets the filter, automatic resolution and upscaling |
| D59 | The target is 30 fps at 1080p in Path traced mode on the RTX 4080 Max-Q laptop | Replaced by D68 |
| D60 | Fast is the default mode. There is no speed test at first start | None |
| D61 | Older projects keep their look until the user turns on new features | Keep, but through Frosting, Falloff and "Lights its surroundings" |
| D62 | Caustics are a switch for path tracing (§6.4) | Keep the switch; a map for water in real time, photons in Capture, and D71 |
| D63 | The number of main lamps is a setting, 3 by default (§5.2) | Keep; lamps fade in and out (§5.2) |
| D64 | No calculated moon or stars. Night skies are images, and a default one is included (§9) | None |
| D65 | Frosted glass looks partly opaque in Fast mode | None |
| D66 | User-written shaders are planned for a later version | None |
| D67 | Water has a Ripples setting that bends light while the surface stays blocky (§6.4) | None |
| **D68** | **New, decided on 2026-12-26:** no hard performance targets for now. 60 fps in Fast and 30 fps in Path traced mode are guide values. Improvements are decided after implementation | |
| **D69** | **New, decided on 2026-12-26:** the renderer is fully customisable. Users can switch most settings on or off or change them (§3.1) | |
| **D70** | **New, decided on 2026-12-26:** step 0 comes before the path tracer (§15) | |
| **D71** | **New, decided on 2026-12-26:** caustics from glass and metal in Path traced mode are an experimental setting (§6.4) | |

### 16.2 ADRs to write *(changed)*

0045 and 0046 already exist (platforms, saving after damage), so numbers start at 0047.

| ADR | Title |
|---|---|
| 0047 | Two real-time modes that share scene data; Capture as the reference |
| 0048 | Pass list with automatic barriers |
| 0049 | Main lights are calculated exactly, all others are sampled |
| 0050 | Glowing voxels as lights, grouped by brick |
| 0051 | Own denoiser based on voxel faces, used in both real-time modes |
| 0052 | Automatic resolution, upscaler choice and library licences |
| 0053 | Beams calculated per pixel, shadowed by a coarse grid |
| 0054 | Ray tracing hardware as an optional speed-up (amends ADR-0010) |
| 0055 | Caustics: a repeating map for water in real time, photons in Capture, experimental photons for glass and metal |
| 0056 | Water: cheaper light on the surface; one way per pixel in Path traced mode |
| 0057 | Empty distances for chunks and bricks |
| 0058 | Settings for every pass: presets, values for each mode, few shader variants |

---

## 17. Changes against draft 0.3

| Section | Change | Reason |
|---|---|---|
| §2, §13.1 | Guide values instead of targets, measured in eight views | D68; one median hides the slow views |
| §3.1, §12.1 | Every pass can be adjusted; presets, values for each mode, cost shown at each switch | D69 |
| §3, §7 | Fast mode gets the ambient occlusion filter, render scale and upscaler | Fast mode is the default and has grain today |
| §4 | "Match real time" preset, expected time, denoise switch, full memory need | The comparison with real time wasn't like for like |
| §5.1 | Random sequence never restarts; average light after the last bounce; exhausted rays are dark | Reuse can't remove grain that repeats |
| §5.2 | Lamps fade, light list per region, falloff setting | Lamps and glowing voxels couldn't match |
| §5.3 | No bricks dropped, weighted sampling, "Lights its surroundings" | Lost light, visible limit, old rooms too bright |
| §5.4 | Dark limit follows the exposure | Dark rooms would lose light |
| §6.1 | Frosting instead of a second meaning for roughness | The upgrade would change old glass |
| §6.2 | Leaving a material is a surface; one way per pixel in Path traced mode, cheaper water in Fast mode | The code never sees the way out; water cost |
| §6.4 | Caustics map for water in real time, photons in Capture; experimental photons for glass and metal | Far too few photons per cell on a sea; D71 |
| §7.1, §7.2, §7.4 | One filter pass for four lamp shadows; rule for sides and ground of water; filter across small steps | The rule for tops helps few pixels |
| §7.5, §7.6 | Automatic resolution; Arm ASR as a candidate | Nothing limited the frame time; FSR's Vulkan source is no longer developed |
| §8.2 | One eighth of the cells per frame, limit of 500,000 rays | The grid alone would need 3.7 million |
| §11.3 | Empty distances before ray tracing hardware | Helps every card |
| §12.1 | 32-bit images for long averages | 16-bit averages drift |
| §15 | New step 0 | The largest gains for users come first |
| §16.2 | ADR numbers moved by two | 0045 and 0046 are taken |
