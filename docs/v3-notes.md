# Notes on play mode, scripts, textures, water and particles

How [design v3](design-v3.md) is built: where the program differs from it, what was chosen where it leaves room, and what
was checked. The decisions are in the records [0038 to 0045](adr/README.md). It is version 0.5.0.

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
- They have one plain colour, no glow and no transparency. At most 16,384 exist at once, and further ones are left out.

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
