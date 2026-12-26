# Notes on light and atmosphere

How [design v4](design-v4.md) is built: where the program differs from it, what was chosen where it leaves room, and what was
checked. The decisions are in the records [0047 to 0058](adr/README.md). Step 0 of the design is version 0.6.0, and steps A to F together are 0.7.0, because they
share one new version of the project files.

## 0.6.0: a steady and clean picture (step 0)

**What is new**

- The renderer is a list of [passes](adr/0048-pass-list.md) instead of one shader.
- A filter takes the grain out of ambient occlusion while something moves. It looks only at places on the same kind of
  face, and gets out of the way while the picture stands still.
- Every frame has new random numbers. Before, they began again with each change, so that a scene with waves showed the same
  grain all the time.
- [Automatic scale and two upscalers](adr/0052-resolution-and-upscaler.md).
- [Cheaper water](adr/0056-water.md).
- [Settings for every pass](adr/0058-settings-for-every-pass.md), presets, and presets of the user.
- `--preset`, `--set` and `--camera`, and `scripts/measure-views.sh`, which renders the eight views of the design.

**Differences from the design**

| Topic | What is built | Why |
|---|---|---|
| Upscaler (§7.5, §7.6) | Neither Arm ASR nor FSR 3.1, but our own | Both failed the test on Linux: [ADR-0052](adr/0052-resolution-and-upscaler.md) |
| Coarser levels of water (§6.2) | Built, but they are no measurable gain on the CPU renderer | The sea of the example is only 1024 columns wide |

**Choices**

- Resolution, scale, target and vertical sync are not part of a preset, apart from the limits of the scale.
- `--headless` always renders all pixels, unless `--set automatic_scale=on` or `render_scale` says something else. So its result does
  not depend on how fast the computer is.
- One ray for ambient occlusion serves both a transparent surface and what is seen through it. With many samples, the
  picture differs from 0.5.2 there by up to 7 of 255 in small areas.
- The night of the eight views is the example with the sun switched off, until it has a night of its own.

**Checked**

- With 64 samples and all new features off, the mean difference to 0.5.2 is below 0.1 of 255 in the scenes `test`,
  `default`, `glass` and `village`.
- Grain: `quality.the_filter_takes_the_grain_away` compares one sample with and without the filter with 256 samples. The seven
  views by day were looked at after 20 played frames at 640 × 360 on the CPU renderer. No grain was visible.
- Nothing leaves a trail: 15 frames after a lamp goes out, what is left is less than a tenth of the difference plus 0.7 of 255
  (`quality.nothing_leaves_a_trail`).
- Every setting alone at both ends of its range, and random combinations that change from frame to frame, without a
  message of the validation layer.

## 0.7.0: light, air and sky (steps A to F)

**What is new**

- The mode *Path traced*: light that bounces, soft shadows, voxels that light their surroundings, blurry reflections
  ([ADR-0049](adr/0049-main-lights.md), [0050](adr/0050-glowing-voxels.md), [0051](adr/0051-denoiser.md)).
- *Capture*: still pictures up to 8K with as many samples as wanted, as PNG or with the full range of brightness.
- Glass and water bend light. Glass can be frosted, and water has ripples. [Caustics](adr/0055-caustics.md) of water, glass and metal.
- [Haze, ground fog and beams](adr/0053-haze-and-beams.md), in both modes.
- A sky from an image or calculated from the time of day, with stars. Automatic exposure, glow and background blur on cameras.
- Bump, roughness and glow images on materials, and up to 1024 images.
- Rays cross [empty space](adr/0057-empty-distances.md) at once and find [groups](adr/0054-ray-tracing-hardware.md) faster, in both modes.
- Project files of version 5. Older projects keep their look: haze, ripples, bending and all other new things are off in them, and voxels
  that glow do not light their surroundings.

**Cut on purpose**

| What | Why |
|---|---|
| Ray tracing hardware (§11.2, J14) | Measured: with 500 groups it could save 10 to 20 %, and nothing in the lighthouse. A better search for every card came instead: [ADR-0054](adr/0054-ray-tracing-hardware.md) |

**Differences from the design**

| Topic | What is built | Why |
|---|---|---|
| Lights of each region (§5.2) | 16 candidates that are drawn at random, not the 32 strongest | Nothing is lost, and nothing has to be sorted |
| Light after the last bounce (§5.1) | A guess from the colour of the surface and the light that it gets, instead of the mean light of the sky | It works in closed rooms, too. The setting *Guess further bounces* switches it off, and Capture does without |
| Strength of the filter (§3.1) | One for all kinds of light, and a switch for each | With three strengths, nobody could tell which one to change |
| Glass and water in real time (§6.2) | What is behind and what is mirrored are both there in every frame, and are smoothed apart. *One* means that every second pixel looks for the mirrored light | One picture that shows both in turns could not be smoothed: they move in different ways |
| A second transparent surface behind the first | Mirrors only the sky in real time | It is seen through another one, so the difference is small |
| Where light leaves glass (§11.1) | No bumps there, only where it enters | It is the same relief, and it would count twice |
| Water in Capture (§6.4) | The same map as in real time, not photons | The map has no grain, and photons would need thousands of samples for a sea |
| Highlights behind bumped glass | With *Caustics of glass and metal*, smooth surfaces do not mirror a lamp that is behind such glass | Photons bring only light that spreads |
| Haze grid (§8.2) | A cell stores how much of the light gets through, not yes or no | Shadows in beams are smoother |
| Realistic sky (§9.2) | Below the horizon there is a band in the colour of the horizon, no ground. A day always has 12 hours of light | A scene brings its own ground. *Sun path* is how high the sun gets, and the times of sunrise and sunset stay at 6 and 18 |
| Night image *none* (§9.2) | *Sky brightness* 0 | One setting less |
| Background blur (§10) | In real time up to a tenth of the height of the picture | More would show the places that the lens sees behind an edge, and one picture does not have them |
| Coarser haze in Fast mode (§3) | *High* and *Ultra* use the medium grid | They are for cards with time left |
| Bounced light for every second pixel (§13.1) | Not built, also not for *Low* | One bounce and a lower scale already bring most of it |

**Choices**

- Light that has bounced is cut off at 16, where white paper in the sun is about 1. *Limit bright dots* switches that off.
- A lamp with *Physical* falloff is as bright as *Intensity* says at a fifth of its range.
- The sun with a realistic sky gets its direction and colour from the time, and the Inspector says so.
- The filter goes by faces of voxels and not by bump images.
- Photons: 16 frames are one mean, 3 while something moves, and a jump starts again. What is in the way of their setting is said there.
- Capture: *Denoise* smooths what is left at the end, less the more samples there are. With 32 samples in the stairwell of the lighthouse,
  the difference to 512 samples goes from 3.9 to 2.2 of 255.
- `--capture FILE` does the same without a window, and `--denoise` switches the smoothing on.
- The Stats panel says how much memory images take. There and in the Materials panel, a warning comes when nine tenths of the graphics
  memory are in use.

**The acceptance test: the lighthouse, day and night** (§1.1). Looked at in Path traced mode on the software renderer:

| In the scene | Seen | Checked by a test |
|---|---|---|
| The beam sweeps through the night air | Yes, both beams | `haze.a_beam_that_turns_leaves_no_trail`, `haze.beams_stop_at_walls` |
| Lamp voxels light the room around them | Yes: the roof and the posts of the lantern | `paths.a_glowing_voxel_is_as_bright_as_a_physical_lamp` |
| Daylight from one window fills the stairwell | Yes | `paths.daylight_from_a_window_fills_a_room` |
| Soft shadows that widen with distance | Yes | `realtime.a_picture_in_motion_is_clean` compares them with Capture |
| The sea floor looks shifted | Yes | `paths.under_water_the_surface_is_a_mirror_outside_of_a_bright_circle` |
| Bright ripples of light on the sea floor | Yes, with *Caustics* on. The ripples of the example were made smaller, so that they show in shallow water | `paths.caustics_only_move_light` |
| Metal railings reflect softly | Yes | `realtime.reflections_in_water_and_glass_are_clean` for the filter |
| Sunrise, sunset and a starry night | Yes. A day takes four minutes, `length` in `day.lua` | `sky.a_day_has_its_colours`, `sky.the_sun_follows_the_time` |
| The lamp dazzles, and the eye adjusts indoors | Yes | `sky.bright_things_glow`, `sky.the_exposure_follows_the_light` |
| A large, clean picture for a poster | Yes, *File > Capture...* | `paths.a_capture_does_not_depend_on_its_pieces`, `paths.a_capture_can_be_cleaned` |

**Not checked**

- Nothing of this has run on a real graphics card yet. The [guide values](design-v4.md) of 60 and 30 frames per second have not been
  measured, and neither has how much memory an 8K capture takes there.
- The eye of a person: whether sea and glass are calm enough while the camera moves. Tests compare single frames with Capture.
