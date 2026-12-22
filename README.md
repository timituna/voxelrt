# voxel-app

A voxel ray tracer and editor for Linux. A Vulkan 1.3 compute shader traces a voxel volume of up to
1024³ cells, an entity–component world (EnTT) describes the scene, and a docked Dear ImGui interface
edits it live.

![The editor with the default 512³ scene](docs/screenshot.jpg)

This is **v1** of [the design document](docs/design.md): the renderer and editing by fields. Saving
scenes, undo and mouse picking come in v2. Choices the design left open, and known limits, are in
[docs/v1-notes.md](docs/v1-notes.md).

- [Install and build](#install-and-build): [Fedora 45](#fedora-45), [Ubuntu 24.04](#ubuntu-2404)
- [Using it](#using-it)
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

**1. Get the source.** The code is on the branch `dev-tuna-claude`. The repository is private, so git asks
you to sign in to GitHub.

```bash
git clone --branch dev-tuna-claude https://github.com/timituna/voxelrt.git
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
program loads its shader from the `shaders` folder next to it. To uninstall, delete the clone.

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

| Do this | How |
|---|---|
| Look around | Hold the right mouse button on the image and drag |
| Move | `W` `A` `S` `D`, `Q` / `E` for down / up, `Shift` for four times the speed |
| Change the speed | Drag the *speed* field above the image, or double-click it to type |
| Select an entity | Click it in the **Scene** panel |
| Add an entity | **Add** in the Scene panel, or right-click an entity to add a child |
| Rename, delete | `F2`, `Delete`, or the right-click menu |
| Change the parent | Drag an entity onto another one |
| Hide an entity | Clear its checkbox |
| Edit components | **Inspector**: drag a number, or double-click it to type |
| Edit voxels | **Voxel Editor**: enter x, y, z, choose a material, then **Place** or **Delete** |
| Resize the voxel model | **Voxel Editor**, *Model size* |
| Change the render resolution | The list above the image: 720p, 1080p or *Match viewport* |
| Restore the panels | **View → Reset layout** |
| Quit | `Esc`, or close the window |

The image refines while nothing changes: each frame adds one sample per pixel.

Without a window, for example on a server:

```bash
./build/release/bin/voxel-app --headless image.png --size 1080p --samples 64
```

`--help` lists all options. The most useful are `--size 720p|1080p|WxH|viewport`,
`--device <number or name>`, `--vsync off` and `--reflections`.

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
| `src/core` | World, components, commands, voxel models, systems. No Vulkan, no GUI |
| `src/gpu` | Vulkan device, memory, frames in flight, swapchain, timers |
| `src/render` | Extracts the scene from the world, uploads it and dispatches the tracer |
| `src/present` | Window and drawing the GUI to it (SDL3, ImGui backends) |
| `src/editor` | Panels. They read the world and return commands, and never change it themselves |
| `src/io` | PNG files |
| `src/app` | `main.cpp` with the frame loop, options, headless mode, built-in scenes |
| `shaders` | `trace.comp` and what it includes |
| `tests` | Test program and golden images |

More: [design document](docs/design.md), [v1 notes](docs/v1-notes.md), [performance](docs/perf.md).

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

**`no display available`.** There is no desktop session, for example over SSH. Use `--headless`.
