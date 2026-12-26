# voxel-app

A voxel scene editor for Linux with a ray-traced view. You draw voxels with the mouse, group them into
objects, give them materials such as metal, light or glass, and bring them to life with small scripts: press
**Play** and walk around in your scene. The image is traced by Vulkan 1.3 compute shaders while you work.

![The example project while it is played: a lighthouse by the sea, and the script that turns its lamp](docs/screenshot.jpg)

- **Projects** in ordinary folders, with undo for every change, automatic copies, and recovery after a crash
- **Drawing anywhere** in one large voxel grid: place, erase, paint, fill boxes
- **Groups** made from any voxels you select, to move, copy, nest, open and take apart again. Linked copies change
  together
- **Materials** shared by the whole project: colour, relief and other images for each side, roughness, metal, light, and glass
  that is clear, tinted or frosted and bends what is behind it
- **Light like in the real world**, if you want it: the *Path traced* mode follows light from surface to surface, with soft
  shadows, blurry reflections and voxels that light a room. **Capture** makes still pictures up to 8K
- **Air and sky:** haze, fog and beams of light, the time of day with sunset and stars, or a panorama of your own
- **Play** at any time: scripts in Lua, characters that walk and climb stairs, doors and lifts, water with waves,
  particles. **Stop** brings the scene back exactly as it was
- **Import** of MagicaVoxel `.vox` files

- [Install and build](#install-and-build): [Fedora 45](#fedora-45), [Ubuntu 24.04](#ubuntu-2404)
- [Using it](#using-it): [example](#the-example), [first steps](#first-steps), [tools](#tools-in-the-viewport), [play and scripts](#play-and-scripts), [projects](#projects), [command line](#command-line)
- [Developing](#developing)
- [Troubleshooting](#troubleshooting)
- [License](#license)

## Install and build

You need a GPU with a **Vulkan 1.3** driver. Without one, the app still runs on the CPU through Mesa's
lavapipe, very slowly. You do **not** need CUDA or the Vulkan SDK. Libraries such as SDL3, Dear ImGui and Lua
are downloaded and built by CMake at fixed versions, so the first configure needs internet access.

Follow the section for your distribution, then [build](#build-both-distributions).

### Fedora 45

**1. Install the packages.**

```bash
sudo dnf install -y gcc-c++ cmake ninja-build git pkgconf-pkg-config glslc spirv-tools vulkan-loader-devel vulkan-validation-layers vulkan-tools mesa-vulkan-drivers libX11-devel libXext-devel libXrandr-devel libXcursor-devel libXi-devel libXfixes-devel libxkbcommon-devel wayland-devel wayland-protocols-devel libdecor-devel mesa-libEGL-devel dbus-devel
```

**2. Install the GPU driver.** Intel and AMD GPUs are done: their driver is `mesa-vulkan-drivers` from
step 1. For **NVIDIA**, skip this if `nvidia-smi` already works. Otherwise enable
[RPM Fusion](https://rpmfusion.org/Configuration):

```bash
sudo dnf install -y https://mirrors.rpmfusion.org/free/fedora/rpmfusion-free-release-$(rpm -E %fedora).noarch.rpm https://mirrors.rpmfusion.org/nonfree/fedora/rpmfusion-nonfree-release-$(rpm -E %fedora).noarch.rpm
```

Install the driver, wait about five minutes for its kernel module to build, then reboot. With Secure Boot
on, follow RPM Fusion's [Secure Boot guide](https://rpmfusion.org/Howto/Secure%20Boot) first.

```bash
sudo dnf install -y akmod-nvidia
```

Continue with [Build](#build-both-distributions).

### Ubuntu 24.04

**1. Install the packages.**

```bash
sudo apt-get update
```

```bash
sudo apt-get install -y g++ cmake ninja-build git pkg-config glslc spirv-tools libvulkan-dev vulkan-validationlayers vulkan-tools mesa-vulkan-drivers libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libdbus-1-dev
```

**2. Install the GPU driver.** Intel and AMD GPUs are done: their driver is `mesa-vulkan-drivers` from
step 1. For **NVIDIA**, skip this if `nvidia-smi` already works. Otherwise install the recommended driver
and reboot:

```bash
sudo ubuntu-drivers install
```

Continue with [Build](#build-both-distributions).

### Build (both distributions)

**1. Get the source.** The repository is private, so git asks you to sign in to GitHub.

```bash
git clone https://github.com/timituna/voxelrt.git
```

```bash
cd voxelrt
```

**2. Configure.** This downloads the libraries (once, about a minute).

```bash
cmake --preset release
```

**3. Compile.** One to three minutes.

```bash
cmake --build --preset release
```

**4. Check the result.** The self-test lists your GPUs, renders a test image and compares it with the
expected one. The last line should be `Self-test passed`.

```bash
./build/release/bin/voxel-app --self-test
```

**5. Run it.**

```bash
./build/release/bin/voxel-app
```

There is nothing to install system-wide. To move the app, copy the whole `build/release/bin` folder: the
program loads its shader from the `shaders` folder next to it. To uninstall, delete the clone, and
`~/.local/share/voxel-app` with your settings. Your projects are wherever you created them.

**Updating later.** In the `voxelrt` folder, get the new source and compile it again. The second step needs internet
access when a new version uses a new library, as 0.5 does:

```bash
git pull
```

```bash
cmake --preset release
```

```bash
cmake --build --preset release
```

<details>
<summary>What the packages are for</summary>

| Purpose | Fedora | Ubuntu |
|---|---|---|
| Compiler and build tools | `gcc-c++ cmake ninja-build git pkgconf-pkg-config` | `g++ cmake ninja-build git pkg-config` |
| Shader compiler | `glslc` | `glslc` |
| Shader check at build time (optional) | `spirv-tools` | `spirv-tools` |
| Vulkan loader | `vulkan-loader-devel` | `libvulkan-dev` |
| Error checking in development builds | `vulkan-validation-layers` | `vulkan-validationlayers` |
| `vulkaninfo` (optional) | `vulkan-tools` | `vulkan-tools` |
| Drivers for Intel, AMD and the CPU | `mesa-vulkan-drivers` | `mesa-vulkan-drivers` |
| Window system headers for SDL3 | the `libX…`, `wayland…`, `libdecor`, `mesa-libEGL` and `dbus` packages | the `libx…`, `…wayland…`, `libdecor`, `libegl` and `libdbus` packages |

`./scripts/install-deps.sh` installs all of these and two more that only development needs: `clang`, and
Xvfb for the window tests. CI uses the same script on both distributions.

</details>

## Using it

### The example

`examples/lighthouse` shows most of what the program can do. Open a copy, so that you can change everything in it:

```bash
cp -r examples/lighthouse ~/lighthouse
```

```bash
./build/release/bin/voxel-app --project ~/lighthouse
```

Press **Play** and click the image. Walk with `W` `A` `S` `D`, look around with the mouse, run with `Shift` and jump with
`Space`. Follow the path to the door, which opens when you come near. Climb the stairs or stand on the round lift in the
middle. Dig in the sand of the beach with `E`. `Esc` gives the mouse back, and `F5` stops.

A day passes in four minutes, so wait for the night and look at the beams. For the best picture, choose the mode
*Path traced* in the **Settings** panel. For the dancing light under water, switch *Caustics* on there, too.

### First steps

1. Start the app. The launcher opens. Enter a name under **New project** and choose **Create project**.
   You get a piece of ground, a sun, a camera and some materials.
2. **Look around:** hold the right mouse button on the image and move the mouse. **Fly** with `W` `A` `S`
   `D`, and `Q` / `E` for down / up.
3. **Draw:** choose a material in the **Materials** panel, then **Box fill** above the image. Drag a rectangle on
   the ground, release the button, move the mouse up to set the height, and click. Try **Place** and **Erase**, too.
4. **Group it:** choose **Box select** and do the same around what you built. What is in the box turns orange. Press
   `Ctrl+G`: now it is one object.
5. **Move it:** drag the arrows. `Ctrl+D` makes a copy, and `Ctrl+Shift+D` one that is *linked*: a change to one of
   them changes both.
6. Save with `Ctrl+S`.
7. **Make it move:** [a lamp that turns, and a character that walks](docs/scripting.md) takes a quarter of an hour.

### Loose voxels and groups

Voxels that you draw are **loose** at first. They belong to no group, like the ground of a new project. Draw as
much as you like and group things later, or never.

A **group** is an object: it can be moved, copied, hidden, renamed, and put into another group. A closed group is
protected: *Erase* and *Paint* do not change it. A group also does not harm what it touches: move it away, and the
voxels below it are still there. Where groups overlap, you see the one that comes later in the **Scene** panel; drag
entries there to change the order.

| To do this | Do that |
|---|---|
| Make a group | Select something, then `Ctrl+G`. A group can contain voxels, lights, cameras and other groups |
| Change what is in a group | Double-click it with **Select**: it is **open**. What you draw now belongs to it, and everything else is dimmed and protected. `Esc`, or a double-click outside, closes it |
| See where you are | The path above the image, such as `Scene > House > Door`. Click a part of it to go back there |
| Add something to a group | Select it, choose **Add to group...**, then click the group. Or drag it onto the group in the **Scene** panel |
| Take something out of a group | Open the group, select it, `Ctrl+Shift+G` |
| Take a group apart | Select it, `Ctrl+Shift+G` |
| Copy a group | `Ctrl+D` for an independent copy, `Ctrl+Shift+D` for a **linked** one. **Make independent** in the Inspector separates a linked copy from the others |
| Use a group many times | Drag it from the **Blueprints** panel into the image. That panel lists all groups with linked copies, and those that you save there |

**Moving voxels.** Selected voxels *float* while you move them: they do no harm on the way, and you can move them as
often as you like. They replace what is in their place when you deselect them or choose another tool.

### Tools in the viewport

Buttons above the image, or the number keys.

| Key | Tool | What it does |
|---|---|---|
| `1` | Select | Click a group, a loose voxel or the icon of a light or camera. Drag the arrows to move what is selected, by whole voxels |
| `2` | Place | Adds voxels of the active material: on whatever you point at, or on the floor where nothing is. A drag stays in one layer |
| `3` | Erase | Removes voxels, also one layer per drag |
| `4` | Paint | Changes the material of voxels and follows the surface |
| `5` | Pick | Makes the material of the clicked voxel the active one |
| `6` | Box fill | Fills the empty places in a box |
| `7` | Box erase | Removes the voxels in a box |
| `8` | Box select | Selects the voxels in a box, and the groups that are completely inside |
| `9` | Brush select | Selects the voxels that you paint over |
| `0` | Connected | Selects the clicked voxel with everything that touches it, if you like only of the same material |

**Boxes:** drag a rectangle on any surface, release the button, move the mouse to set the height or depth, and click.
The mouse wheel sets the depth, too. `Esc` cancels.

**Selecting:** `Shift` adds to the selection. `Alt` or `Ctrl` removes from it; many desktops keep `Alt`+click for
themselves.

### Shortcuts

| Keys | Action |
|---|---|
| Right mouse button | Look around; `W` `A` `S` `D` `Q` `E` to fly, `Shift` for four times the speed |
| `Ctrl+Z`, `Ctrl+Shift+Z` or `Ctrl+Y` | Undo, redo |
| `Ctrl+S` | Save |
| `Ctrl+G`, `Ctrl+Shift+G` | Group, ungroup (or take out of the open group) |
| `Ctrl+A` | Select all loose voxels, or all of the open group |
| `Ctrl+D`, `Ctrl+Shift+D` | Duplicate, duplicate linked |
| `Delete`, `F2` | Delete, rename |
| `F5` | Play, stop |
| `F6`, `F7` | While playing: pause and resume, and go on by one frame |
| `Esc` | One step back: cancel a box, close the group, deselect, go back to Select |
| `Ctrl+Q` | Quit |

### Play and scripts

**Play** (`F5`) runs the scripts in a copy of the scene. Nothing that happens there can change your project, and **Stop**
goes back to it. While it runs, you can change values in the Inspector and see the effect at once; they are lost on Stop,
too. **Pause** (`F6`) stops the time and lets you fly around.

A script is a text file that belongs to an object. This one turns a lamp:

```lua
properties = {
    speed = 30,                         -- degrees per second; the Inspector shows it
}

function update(self, dt)
    self.object:turn(self.speed * dt)
end
```

**[The guide to scripts](docs/scripting.md)** begins with this lamp and a character that walks, and has recipes for doors,
lifts, digging and more. The [reference](docs/script-reference.md) describes every function.

| To get this | Do that |
|---|---|
| A script on an object | Select it, then **Add component → Script → New script...** in the Inspector |
| Somebody who walks around | Group a figure, then **Add component → Character**. A script tells it where to go |
| A camera that follows | Select the camera, then **Add component → Follow camera** |
| A sea or a pool | **Add → Water** in the Scene panel. Voxels are always in front of it, so it fits any shore |
| Another sky, or another time of day | Select the scene settings and choose the kind of *Sky*: *simple* with two colours, *image* with a panorama (PNG, JPEG or `.hdr`), or *realistic*, where the sun, its colour and the stars follow the *Time of day* |
| Haze, fog and beams | In the scene settings, *Visibility* says how far one can see, and *Fog strength* adds fog near the ground. The sun and spotlights with *Important* show their beams in it |
| A camera with glow and blur | Select the camera, then **Add component → Camera effects**: exposure by itself or fixed, glow, and what is sharp |
| Smoke, sparks or spray | **Add → Particles**. With the source *Shore*, they come from where waves meet the land |
| A light like a torch | **Add → Spotlight**. *Important* keeps it on when there are more lights than the settings allow |
| A group to walk through | **Add component → Collision** and switch *Solid* off |
| Other keys | The **Input** panel. Scripts ask for actions such as "jump", and you choose the keys |

Scripts cannot reach files, the network or other programs, and one that hangs is stopped. Still, treat a project from
somebody you do not know like a program from them: this reduces the risk, but does not exclude it.

### Panels

- **Scene:** everything in the scene. Where groups overlap, the lower one in this list is seen. Drag entries to change
  the order or to put them into a group. The checkbox hides an entry with everything in it.
- **Inspector:** what is selected. Drag a number, or double-click it to type.
- **Materials:** editing one changes every voxel that has it. *Make unique* gives the selected voxels or the
  selected group a copy. Deleting one gives its voxels the *Default* material. For glass, raise *Transmission*;
  *Tint distance* is the thickness, in voxels, at which the glass has its full colour.
  A material can have an *Image* (PNG or JPEG), or with another *Layout* several ones, such as grass above and earth at
  the sides. *Image size* says how many voxels it covers. Below, there is room for images of *Bumps* (a normal map), *Roughness* and
  *Glow*.
  *Bending* is how strongly glass and water bend light: 1.33 for water, 1.5 for glass. *Frosting* makes glass milky. A material that
  glows lights what is around it if *Lights its surroundings* is on. All of this shows in the *Path traced* mode.
- **Blueprints:** groups to use again. Drag one into the image to place a linked copy.
- **Voxels:** what new voxels belong to, which materials are in there, and editing by coordinates.
- **Settings:** how the picture is made, see [below](#picture-quality-and-speed). They belong to you, not to the project,
  and are remembered.
- **Input:** which keys belong to which action of the game.
- **Console:** what scripts write, and what goes wrong in them, with file and line.
- **Stats:** frame rate, GPU times and memory.

**View → Reset layout** puts the panels back.

Everything is measured in voxels. How large one voxel is in metres is a single number per project, in
**File → Project settings...**; it can be changed at any time without changing the scene.

**The sun** has a direction and no position. Select it and turn the rings in the middle of the scene, or set
*Direction* and *Height* in the Inspector. The arrow shows where the light comes from.

**In the background** the app saves power: a minimized window draws nothing at all, and one without the focus
about ten pictures per second.

### Picture quality and speed

The **Settings** panel begins with the mode. **Fast** is the default: hard shadows, and an even light from the sky. **Path traced**
follows light from surface to surface. It looks much better, above all indoors, and needs several times as long. Each mode has its
own settings.

Below are four presets: *Low*, *Medium*, *High* and *Ultra*. Everything that they change is in the
groups below them, where you can also switch each part off. The time next to a setting is what that part needs on your GPU
right now. A setting that has no effect at the moment is grey, and its text says why.

- **The resolution adjusts itself.** With *Automatic scale*, fewer pixels are calculated when the GPU does not reach the
  *Frame rate* that you want, and more again when it does. *Lowest scale* is the limit. The *Temporal* upscaler uses the
  frames before to bring the detail back.
- **Grain** in dark corners is filtered away while something moves. While nothing moves, the picture gets better by itself
  for a few seconds, until it needs no filter.
- *Bounces* and *Reflections* are what costs most in the *Path traced* mode. Inside of buildings, more *Bounces* make the light
  brighter and softer.
- *Caustics* are the patterns of light under rippled water. *Caustics of glass and metal* is an experiment: it needs a good card, and a
  material with a bump image.
- *Samples per pixel* does all the work several times for each frame. It is the most expensive setting.
- **Your presets** keeps your settings under a name. With *Export...* and *Import...* you can share them as a file.

### Capture: large still pictures

![The lighthouse of the example at night, with both beams of its lamp: a capture](docs/lighthouse-night.jpg)

**File → Capture...** makes a picture of what you see, up to 8K, in the quality of *Path traced* and better. You see it getting
clearer, can save it at any time, and continue when it is finished. The scene stays as it is meanwhile. It also works while a game is
paused.

- *Quality* is the number of samples for each pixel. *Good* is enough for most places. Rooms with a small window need more, or
  switch *Denoise* on, which smooths the grain that is left at the end.
- *HDR* keeps the full range of brightness, for programs that edit pictures.
- *Light and materials* has settings of its own. *Match real time* takes those of the *Path traced* mode.

### Projects

A project is a folder. Copy, rename or move the folder as a whole; use **Locate...** in the launcher if a
project in the list has moved.

- **Unsaved work is safe.** Every three minutes the app writes a copy to `.recovery/` inside the project. If
  the program or the computer stops, the launcher offers that copy the next time you open the project. If a
  save fails, for example because the disk is full, the previous save is untouched.
- **MagicaVoxel:** **File → Import .vox...** adds a scene to the open project, as one undo step. Each object
  becomes a group. There is no export.
- **Limits:** the world has 8192 × 8192 voxels and is 2048 high; the editor shows its end when you come near. A project
  can have 4096 materials. The nearest 4096 groups are drawn; the Stats panel tells you when some are left out.
- **Older projects** open as before. The first save converts them, and versions before 0.7 cannot open them afterwards.
  They look as before: haze, ripples and everything else that is new is off in them until you want it.
  The old files are kept in the project's folder, in `backup of version 1`, `2`, `3` or `4`. Delete that when
  you no longer need it. In projects from version 0.2, the ground is a group: select it and press `Ctrl+Shift+G` to draw
  on it freely.
- **Images** are copied into the project when you choose them, and **scripts** are in its folder `scripts`.
- With git, put `.recovery/`, `.api/` and `.luarc.json` into the project's `.gitignore`. The program makes them by itself.

### Command line

```bash
./build/release/bin/voxel-app --project ~/voxels/village
```

| Option | Effect |
|---|---|
| `--project FOLDER` | Opens this project instead of the launcher |
| `--scene NAME` | A built-in scene to try things: `default` (a landscape 512 voxels wide), `test`, `models` (19 groups on some ground), `glass` or `village` (500 groups on 1024 × 1024 voxels) |
| `--headless FILE.png` | Renders an image without a window, for example on a server |
| `--capture FILE.png` or `FILE.hdr` | The same as **File → Capture...** without a window. `--denoise` smooths the grain that is left |
| `--mode fast` or `"path traced"` | One of the modes, for this run only |
| `--play N` | Headless: plays the project for N frames of 1/60 second first |
| `--size 720p`, `1080p`, `WxH` or `viewport` | Render resolution, for this run only |
| `--samples N` | Headless: how many samples per pixel |
| `--preset low`, `medium`, `high` or `ultra` | One of the presets, for this run only |
| `--set NAME=VALUE` | Any graphics setting, for this run only, such as `--set reflections=on`. The names are those in the [reference](docs/script-reference.md) |
| `--camera X,Y,Z,YAW,PITCH` | Headless and capture: looks from there instead of through the camera of the scene. Yaw 0 looks north, 90 west |
| `--device N` or `NAME` | Chooses a GPU. `--self-test` lists them |

`--help` lists the rest. For example, a finished picture of a project:

```bash
./build/release/bin/voxel-app --project ~/voxels/village --capture village.png --size 4k --samples 512
```

## Developing

Use the `dev` preset. It has debug information, treats warnings as errors, reloads the shader when it
changes, and runs with Vulkan's synchronization validation. Any validation message is a bug.

```bash
cmake --preset dev
```

```bash
cmake --build --preset dev
```

```bash
ctest --preset dev
```

**Tests.** Rendering tests run on whichever GPU the app would pick and are skipped if there is none. The
window tests need `xvfb-run` (Fedora: `xorg-x11-server-Xvfb`, Ubuntu: `xvfb`). To run everything on the CPU
as CI does, put `VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.x86_64.json` in front of the command; on
Ubuntu the file is called `lvp_icd.json`. If a golden image differs, the new one is written to
`build/dev/test_output`. After an intended change, regenerate the references on the CPU driver, look at
them, and commit them:

```bash
VX_UPDATE_GOLDEN=1 ./build/dev/tests/vx_tests golden.
```

The script reference and the example project are made by tests, too. After changing what scripts can do, or
`tests/lighthouse.cpp`:

```bash
VX_UPDATE_DOCS=1 ./build/dev/tests/vx_tests script.the_reference
```

```bash
VX_WRITE_EXAMPLES=1 ./build/dev/tests/vx_tests example.lighthouse_is_what_was_built
```

**Shader changes.** Keep the dev build running, edit a file in `shaders/`, and rebuild only the shaders. A
shader that does not compile leaves the running one in place.

```bash
cmake --build --preset dev --target vx_shaders
```

**Options**, passed to the configure step:

| Option | Default | Effect |
|---|---|---|
| `-DVX_ENABLE_PRESENT=OFF` | `ON` | Headless-only app without SDL3 and window system packages |
| `-DVX_ENABLE_EDITOR=OFF` | `ON` | Window without editor panels |
| `-DVX_WARNINGS_AS_ERRORS=ON` | `ON` in `dev`, `OFF` in `release` | Warnings in our code stop the build |
| `-DVX_BUILD_TESTS=OFF` | `ON` | Skip the tests |
| `-DVX_TEST_GPU_ASSISTED=ON` | `OFF` | One more test, which does not work with every driver: see the [v1 notes](docs/v1-notes.md) |

**Where things are.** Each folder in `src/` is one CMake target. Which one may include which is defined in
design 4.2 and checked by the `rules` test.

| Folder | Contents |
|---|---|
| `src/core` | World, components, assets, commands, undo, systems. No Vulkan, no GUI |
| `src/play` | What happens while the scene is played: characters, cameras, particles, shores, rays |
| `src/script` | Everything that scripts can do, as one list, and when they run. Knows no script language |
| `src/script_lua` | Lua |
| `src/gpu` | Vulkan device, memory, frames in flight, swapchain, timers |
| `src/render` | Extracts the scene from the world, uploads it, runs the passes and answers what is under a pixel |
| `src/present` | Window, file dialogs and drawing the GUI (SDL3, ImGui backends) |
| `src/editor` | Launcher, panels and tools. They read the world and return commands, and never change it themselves |
| `src/io` | Project, settings, script and image files, `.vox` import |
| `src/app` | The frame loop, the open project, the running game, options, headless mode, built-in scenes |
| `shaders` | One file for each pass, and what they include |
| `tests` | Test program, golden images, and a sample project of every file version |
| `examples` | The lighthouse |

**Versions** follow [Semantic Versioning](https://semver.org). As long as the first number is 0, a new second number can
also mean an incompatible change, such as a new version of the project files:
[ADR-0037](docs/adr/0037-semantic-versioning.md).

More: the design in five parts, [the renderer](docs/design.md), [the scene editor](docs/design-v2.md),
[free drawing and groups](docs/design-v2.5.md), [play and scripts](docs/design-v3.md) and
[light and atmosphere](docs/design-v4.md). Where they differ, the later one
wins. What was decided on the way is in the notes to each part ([1](docs/v1-notes.md), [2](docs/v2-notes.md),
[3](docs/v2.5-notes.md), [4](docs/v3-notes.md), [5](docs/v4-notes.md)) and in the [decision records](docs/adr). Measurements are in
[performance](docs/perf.md). The [implementation status](docs/implementation-status.md) sums all of this up, mainly for
coding agents: what exists, and where and why it differs from the design.

## Troubleshooting

**`glslc was not found` or `libvulkan was not found` while configuring.** Package step 1 is missing. After
installing, run the configure command again.

**Errors about X11 or Wayland while configuring SDL.** The window system packages from step 1 are missing.
Delete `build/release` before configuring again, because CMake remembers what it did not find.

**It runs at a few frames per second and Stats shows `llvmpipe`.** The app is running on the CPU because it
found no GPU driver. Check that your GPU is listed by:

```bash
vulkaninfo --summary
```

**The wrong GPU is used on a laptop with two.** The app prefers the dedicated GPU. `--self-test` lists all of
them with a number; choose one with `--device 1` or `--device nvidia`.

**`VK_LAYER_KHRONOS_validation is not installed`.** Install `vulkan-validation-layers` (Fedora) or
`vulkan-validationlayers` (Ubuntu). The app works without it but does not check itself.

**"This desktop offers no file dialog" after *Browse...*.** Type the path instead. Usual desktops have a
dialog; in a minimal one, install `zenity`.

**A project opens with a list of problems.** Files were missing or damaged. The rest of the project is there. Groups
that lost their place because of the damage are in the **Blueprints** panel, and voxels whose material is missing have
one called *Missing material* with a number. Restore the files from a backup and open the project again. If you save
before that, nothing is lost: no group is deleted, and a damaged file that has to be replaced is kept with `.damaged`
added to its name.

**The picture is slow.** Choose the preset *Low* in the **Settings** panel, or a lower *Lowest scale*. The times next to the
settings show what is worth switching off.

**The *Path traced* mode is grainy or slow.** Choose its preset *Low*. A lower *Render scale* helps most, then fewer *Bounces* and
*Reflections* switched off. Water and glass cost more than anything else in it.

**Voxels that glow light nothing in an old project.** In projects from before version 0.7, *Lights its surroundings* is off
for all materials, because there is often a lamp beside them. Switch it on in the **Materials** panel, and remove the lamp.

**The picture is blurred while something moves.** The GPU does not reach the *Frame rate*, so fewer pixels are calculated. Raise
*Lowest scale*, or lower the frame rate.

**Nothing happens when I press Play.** Look into the **Console** panel: a script with a mistake stops, and the message
says where. For the keyboard and the mouse, click the image first.

**A script opens in the wrong program, or in none.** The desktop decides which one opens `.lua` files. Change that in your
file manager, or open the file yourself: it is in the folder `scripts` of the project.

**`no display available`.** There is no desktop session, for example over SSH. Use `--headless`.

## License

voxel-app has the [MIT license](LICENSE). CMake downloads these libraries, which keep their own licenses:

| Library | License |
|---|---|
| GLM, EnTT, vk-bootstrap, Vulkan Memory Allocator, Lua, nlohmann/json, Dear ImGui, ImGuizmo, ogt_vox | MIT |
| stb | MIT or public domain |
| Vulkan-Headers | Apache 2.0, some files also MIT |
| SDL3 | zlib, with some parts under similar licenses such as MIT and BSD |

The tone mapping in `shaders/include/tonemap.glsl` is based on code by Benjamin Wrensch, also under the MIT license.
