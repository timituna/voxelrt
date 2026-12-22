# voxel-app

A voxel scene editor for Linux with a ray-traced view. You build scenes from voxel models with the mouse,
give them materials such as metal, light or glass, and save them as projects. The image is traced by a
Vulkan 1.3 compute shader while you work.

![A village in the editor: two houses, trees and a pool](docs/screenshot.jpg)

- **Projects** in ordinary folders, with undo for every change, automatic copies, and recovery after a crash
- **Tools** to place, erase and paint voxels, to fill boxes, and to move models on the voxel grid
- **Materials** shared by all models: colour, roughness, metal, emission and tinted glass that casts
  coloured shadows
- **Up to 32 visible models** of up to 512³ voxels each, and import of MagicaVoxel `.vox` files

- [Install and build](#install-and-build): [Fedora 45](#fedora-45), [Ubuntu 24.04](#ubuntu-2404)
- [Using it](#using-it): [first steps](#first-steps), [tools](#tools-in-the-viewport), [projects](#projects), [command line](#command-line)
- [Developing](#developing)
- [Troubleshooting](#troubleshooting)

## Install and build

You need a GPU with a **Vulkan 1.3** driver. Without one, the app still runs on the CPU through Mesa's
lavapipe, very slowly. You do **not** need CUDA or the Vulkan SDK. Libraries such as SDL3 and Dear ImGui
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

**Updating later.** In the `voxelrt` folder, get the new source and compile it again:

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

### First steps

1. Start the app. The launcher opens. Enter a name under **New project** and choose **Create project**.
   You get a piece of ground, a sun, a camera and some materials.
2. **Look around:** hold the right mouse button on the image and move the mouse. **Fly** with `W` `A` `S`
   `D`, and `Q` / `E` for down / up.
3. **Draw:** click the ground to select it. Choose **Erase** above the image and drag over the ground.
4. **Add a model:** in the **Models** panel choose **New model...**. It appears on the ground, selected and
   empty. Choose a material in the **Materials** panel, then **Place**, and click inside its box.
5. **Move it:** choose **Select** and drag the arrows.
6. Save with `Ctrl+S`.

### Tools in the viewport

Buttons above the image, or the number keys. Except for Select and Pick, they change **only the selected
model**, so nothing is edited by accident.

| Key | Tool | What it does |
|---|---|---|
| `1` | Select | Click an entity to select it. Drag the arrows to move it; models move by whole voxels. Lights and cameras have icons to click |
| `2` | Place | Adds voxels of the active material. A drag stays in one layer |
| `3` | Erase | Removes voxels, also one layer per drag |
| `4` | Paint | Changes the material of voxels and follows the surface |
| `5` | Pick | Makes the material of the clicked voxel the active one |
| `6` | Box fill | Drag out a box. Hold `Shift` during the drag to set its height |
| `7` | Box erase | The same, but removes everything in the box |

### Shortcuts

| Keys | Action |
|---|---|
| Right mouse button | Look around; `W` `A` `S` `D` `Q` `E` to fly, `Shift` for four times the speed |
| `Ctrl+Z`, `Ctrl+Shift+Z` or `Ctrl+Y` | Undo, redo |
| `Ctrl+S` | Save |
| `Ctrl+D`, `Delete`, `F2` | Duplicate, delete, rename the selected entity |
| `Esc` | Give up a box, go back to Select, then deselect |
| `Ctrl+Q` | Quit |

### Panels

- **Scene:** all entities. Drag one onto another to make it a child; clear the checkbox to hide it.
- **Inspector:** the components of the selected entity. Drag a number, or double-click it to type.
- **Models:** the voxel models of the project. Several entities can show the same model, and an edit
  changes all of them. *Make model unique* in the **Voxel Editor** panel gives an entity a copy of its own.
- **Materials:** shared too. Editing one changes every voxel that uses it. *Make unique* copies it for this
  model, or for the clicked voxel only. For glass, raise *Transmission*; *Tint distance* is the thickness,
  in voxels, at which the glass has its full colour.
- **Settings:** render resolution, reflections and other graphics options. They belong to you, not to the
  project, and are remembered.
- **Stats:** frame rate, GPU times and memory.

**View → Reset layout** puts the panels back.

Everything is measured in voxels. How large one voxel is in metres is a single number per project, in
**File → Project settings...**; it can be changed at any time without changing the scene.

### Projects

A project is a folder. Copy, rename or move the folder as a whole; use **Locate...** in the launcher if a
project in the list has moved.

- **Unsaved work is safe.** Every three minutes the app writes a copy to `.recovery/` inside the project. If
  the program or the computer stops, the launcher offers that copy the next time you open the project. If a
  save fails, for example because the disk is full, the previous save is untouched.
- **MagicaVoxel:** **File → Import .vox...** adds a scene to the open project, as one undo step. Each object
  becomes an entity. There is no export.
- **At most 32 models are drawn**, the nearest ones. The Stats panel tells you when some are left out.
- With git, put `.recovery/` into the project's `.gitignore`.

### Command line

```bash
./build/release/bin/voxel-app --project ~/voxels/village
```

| Option | Effect |
|---|---|
| `--project FOLDER` | Opens this project instead of the launcher |
| `--scene NAME` | A built-in scene to try things: `default` (a 512³ landscape), `test`, `models` (20 models) or `glass` |
| `--headless FILE.png` | Renders an image without a window, for example on a server |
| `--size 720p`, `1080p`, `WxH` or `viewport` | Render resolution, for this run only |
| `--samples N` | Headless: how many samples per pixel |
| `--reflections` | Glossy reflections, for this run only |
| `--device N` or `NAME` | Chooses a GPU. `--self-test` lists them |

`--help` lists the rest. For example, a finished picture of a project:

```bash
./build/release/bin/voxel-app --project ~/voxels/village --headless village.png --size 1080p --samples 64 --reflections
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
| `src/gpu` | Vulkan device, memory, frames in flight, swapchain, timers |
| `src/render` | Extracts the scene from the world, uploads it, dispatches the tracer and answers what is under a pixel |
| `src/present` | Window, file dialogs and drawing the GUI (SDL3, ImGui backends) |
| `src/editor` | Launcher, panels and tools. They read the world and return commands, and never change it themselves |
| `src/io` | Project, settings and image files, `.vox` import |
| `src/app` | The frame loop, the open project, options, headless mode, built-in scenes |
| `shaders` | `trace.comp` and what it includes |
| `tests` | Test program, golden images, and a sample project of every file version |

More: the design in two parts, [the renderer](docs/design.md) and [the scene editor](docs/design-v2.md), which
wins where they differ; the choices they left open, [v1 notes](docs/v1-notes.md) and
[v2 notes](docs/v2-notes.md); [decision records](docs/adr); [performance](docs/perf.md).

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

**A project opens with a list of problems.** Files were missing or damaged. The rest of the project is there,
and saving leaves the damaged files as they are. Restore them from a backup and open the project again.

**The picture is slow with glass or reflections.** Both cost extra rays. In the **Settings** panel, choose
720p, turn reflections off, or lower *Max transparent surfaces*.

**`no display available`.** There is no desktop session, for example over SSH. Use `--headless`.
