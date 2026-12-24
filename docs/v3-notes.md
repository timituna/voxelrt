# Notes on play mode, scripts, textures, water and particles

How [design v3](design-v3.md) is built: where the program differs from it, what was chosen where it leaves room, and what
was checked. The decisions are in the records [0038 to 0045](adr/README.md). It is version 0.5.0; what
[0.5.1](#corrections-in-051) and [0.5.2](#corrections-in-052) correct is at the end.

## Differences from the design

| Topic | What is built | Why |
|---|---|---|
| Numbers of the decision records (§15.2) | 0038 to 0045 instead of 0037 to 0044 | 0037 is about versions already |
| Heights of the water (§8.2) | In a storage buffer, not in an image | The voxels are in one, too, and it needs no copy to an image |
| Where the water is calculated (§11) | In `vx_core`, not in `vx_play` | The editor and `--headless` show water without a game |
| Waves (§8.2) | They follow from how far each one has gone, not from the elapsed time | Otherwise the sea would jump when a script changes the speed of a wave |
| Names of the fields (§4.4) | `object.particles`, although the component is called `ParticleEmitter` | Shorter: `self.object.particles:emit(40)` |

## Choices the design left open

**Play**

- Clicking the image while the game runs gives it the keyboard and the mouse. Select things in the Scene panel then, or
  pause: while time stands still, a click selects as usual.
- While paused, you fly with a camera of your own. The game does not notice.
- Saving, imports and project settings wait until you stop. The Settings tab changes a copy.
- What a script removes is gone when all scripts of the frame have run. The active camera cannot be removed.

**Scripts**

- `position` and `rotation` are those in the world, `local_position` that in the group. Vectors cannot be changed.
- An object without a part gives nothing, so `if other.character then` works. Setting something on a missing part is an
  error.
- Scripts of hidden objects go on running, so that something hidden can show itself again.
- A new file belongs to the project as soon as it is on an object.
- `scene.create` places blueprints: groups with *Keep as a blueprint*.

**Images**

- North is -z and east is +x. The upper edge of the images for top and bottom is in the north.
- A new image covers 16 voxels. *Pixelated* is sharp from near and still smooth from far away, because it would flicker
  otherwise.
- Light that passes through glass takes the colour of the material without the image.
- The same image is stored once, however often it is imported. Unused ones disappear from the project.

**Input and characters**

- Keys are named by their place on a US keyboard, so `W` `A` `S` `D` are next to each other on every keyboard. `Esc` and
  the function keys belong to the program.
- `walk` goes on until it is called again. Any change of the position by a script is a jump there, and only turning is
  not.
- Hidden groups are not solid. `Collision` with *Solid* off lets characters through a group and everything in it, and
  they still touch it.
- Rays hit everything that is visible, also what is not solid, but no water.
- The third-person camera comes closer at once when something is in the way, and goes back slowly. If there is no room at
  all, the character is not shown.

**Water**

- Its position is the middle of the calm surface. The height of a wave goes from its lowest to its highest point.
- In the editor the waves stand still. *Preview waves* moves them.
- Drawing tools pass through water, and *Select* selects it. It cannot be in a group.
- There is no water inside of glass, so a glass tunnel through the sea stays dry to look at.
- A character sinks. `character.in_water` is true when its feet are below the surface.

**Particles**

- `rate` counts per second, and for the shore per contact. Their own speed is added to that of the rising water.
- `gravity` is a multiple of the scene's. Below 0 they rise.
- Their colour runs from the first to the last one, without glow or transparency. At most 16,384 exist at once, and further ones are left out.

## The example

`examples/lighthouse` is the acceptance test of the design (§1.1). `tests/lighthouse.cpp` makes it with the same commands
that the editor uses. After a change there, write it again:

```bash
VX_WRITE_EXAMPLES=1 ./build/dev/tests/vx_tests example.lighthouse_is_what_was_built
```

The tests of the group `example` play through it with the keys `W` `A` `S` `D` and `E`: along the path, through the door,
up the stairs, around the balcony, up with the lift, and digging. Afterwards the project has to be unchanged.

## What was checked, and what was not

- All tests with GCC and Clang, on the software renderer, with Vulkan's synchronization validation.
- Images of older scenes are the same as those of 0.4.1, bit by bit.
- The [guide](scripting.md) was followed step by step in the real window, up to a walking character, starting with a new
  project. A test runs all scripts in it. Whether somebody who does not know the program gets there, too, only such a
  person can say.
- The targets for speed (§12.1) are met. On the RTX 4080 laptop, the lighthouse takes 6.5 ms per picture at 1080p:
  [performance](perf.md).

## Known limits

- A character is a box that stays upright, also on ground that tilts.
- Water fills everything hollow below its level, such as a boat (§8.5). Groups that are made or moved during play have no
  shore, so waves make no spray at them (§8.4).
- A ray of a script takes longer with more groups in the scene: about 0.1 ms with 1000, and 0.9 ms with 8000.
- Voxels are stored in chunks of 32³. One that is all one material takes no memory, and any other one takes 64 KiB, however
  little is in it. So a floor of 2048 × 2048 × 1 voxels needs 256 MiB, and one that is 32 thick, with its upper side at a
  multiple of 32, nothing at all.
- A ray visits at most *Max steps* cells or empty blocks (512). Flat ground is no problem any more, but over rough ground
  that reaches very far, a flat ray can still run out of them and see the sky.

## Corrections in 0.5.1

These problems were found in 0.4.1 and were still there in 0.5.0:

| Problem | Now | Test |
|---|---|---|
| Duplicating or ungrouping several things ended the program | What an action makes is selected as soon as it exists | `editor.actions_on_several_things_at_once` |
| Saving made it permanent when a material was missing in `materials.json` | The voxels keep the number of the material | `project.a_material_that_disappears_can_come_back` |
| Saving deleted a blueprint that `project.vxproj` no longer listed | It is found, with a warning | `project.a_group_that_is_not_listed_is_found` |
| Loose voxels that were too many only together with the groups were overwritten | Their file is kept with `.damaged` | `project.too_many_voxels_together` |
| `Shift`+click did nothing in the Scene panel | It selects several, and `Ctrl` or `Alt` removes from the selection | `editor.the_scene_panel_selects_several` |
| Selecting many groups made the editor slow: 253 ms per frame with 1000 | It asks once for all of them: 1.3 ms | `editor.linked_and_independent_copies` |
| Solid voxels were seen inside of glass in the same place, until they were ungrouped | Only the glass is seen, as in the rule for overlapping groups | `render.of_all_voxels_in_a_cell_one_is_seen_also_through_glass`, `render.grouping_glass_does_not_change_the_image` |
| A strip of sky below walls far away, seen from close above flat ground | Rays cross the empty part of a brick at once | `render.a_wall_far_away_over_flat_ground` |
| Thousands of groups in each other ended the program while loading | At most 256 levels, the rest is left out with a warning | `project.groups_that_are_very_deep_in_each_other` |
| Ungrouping a group far outside of the world moved its voxels into it | It is refused, with the reason | `editor.groups_outside_of_the_world` |

Two more were found on the way. The images of a missing material were deleted, too. And very rarely, a ray passed exactly
between two voxels that touch at an edge: `render.how_voxels_are_divided_does_not_change_the_image`.

## Corrections in 0.5.2

These problems were found in 0.5.1:

| Problem | Now | Test |
|---|---|---|
| Opening a project ended the program if a group had a script that `project.vxproj` did not list, for example after a merge | The script is kept, with a warning. Whatever else goes wrong while a project is opened is a message | `project.a_script_that_is_not_listed_is_kept` |
| A script that changed the `kind` of a `property.number()` ended the program, also when the project was opened | It is an error of the script | `script.errors_stop_only_the_script_that_made_them` |
| Many `voxels.fill` or large messages in one frame used up all memory | Chunks count while they are being changed, messages and values have a limit, and the time is checked after every function of the engine | `script.the_engine_does_not_take_too_much_either`, `script.voxels_of_one_frame_are_limited` |
| A very long axis for `turn` or `rotate_around` gave an object no position, and a character on it froze the program | The length of a direction does not matter | `script.very_long_directions` |
| Play with more than 200,000 objects ended the program, and so did `scene.create` with a very large blueprint | Both are refused, with the reason | `play.too_many_objects_are_refused` |
| Continuing from the automatic copy and saving deleted groups that neither the copy nor the project listed | Their files stay, with a warning | `project.recovery_keeps_groups_that_are_not_listed` |
| Undoing *Add script* on a group left a new script in the list of the project | It is gone, too | `undo.adding_a_new_script_to_a_group` |

A script that did a lot with few calls could go on for seconds before. Now it ends with the message about the 0.1 seconds
that the [guide](scripting.md#when-something-goes-wrong) names. Spread such work over several frames.

**Views across the sea** took two to three times as long as other views of the lighthouse. On the CPU renderer they take
14 to 49 % less time now ([measurements](perf.md#version-052-views-across-the-sea)):

- A ray in water or glass looks for other things only up to the place where it leaves the material, not beyond it. Water is
  looked at before everything else, so this place is known early (`traceScene` in `dda.glsl`, `buildTree` in `bvh.cpp`).
- A ray deep in the water does not look for the surface below the lowest wave (`traceWater` in `water.glsl`).
- While something transparent is in the scene, light that would add less than 0.00002 to a pixel is not looked for
  (`kUnseen` in `common.glsl`). The tone mapping shows everything below 0.00018 as black.

The first two change nothing in the picture. The third one changes up to 0.15 % of the pixels by 1 of 255. Tests:
`render.water_and_blocks_of_the_same_material_are_one`, `render.touching_glass` and
`render.glass_colours_the_light_behind_it`.
