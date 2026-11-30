# Environment report — lead / Fedora 45 Workstation

Date: 2026-11-30
Machine: Fedora Linux 45, RTX 4080 Laptop (AD104) + Intel Raptor Lake iGPU, GNOME/Wayland
Driver: 620.70.06 (team floor 580.178.04) | Toolkit: 13.4.92 (team baseline 13.0.88)
Vulkan SDK: 1.4.363.1 at ~/vulkan-sdk/1.4.363.1 (activated with `vkdev`)

> Note: this report was generated in a restricted shell where `/dev/nvidia*` device nodes are
> hidden, so GPU checks below report "no device" even though the driver module is loaded.
> On a normal desktop session these two commands are the machine's proof.

## check_env.sh (with `vkdev` active)

```

== system ==
  distro                       Fedora Linux 45 (Workstation Edition) (7.3.4-300.fc45.x86_64)
  session                      wayland / GNOME
  cpus                         24

== nvidia driver (team floor: 580.178.04) ==
  ok    driver                     620.70.06
  warn  gpu device nodes           no /dev/nvidia0 (container/sandbox?)

== cuda toolkit (team floor: 13.0 / baseline 13.0.88) ==
  ok    nvcc                       13.4
  warn  toolkit baseline           13.4 != 13.0.88 (allowed, CI pins floor)

== vulkan (team SDK: 1.4.363.1, API target 1.3, header floor 1.3.275) ==
  ok    VULKAN_SDK                 /home/tunamert/vulkan-sdk/1.4.363.1/x86_64 (header 363)
  ok    vulkan headers             VK_HEADER_VERSION 363
  ok    vulkan loader              1.4.363
  ok    nvidia ICD                 nvidia_icd.json present
  ok    validation layers          khronos validation present

== sdl3 (vendored pin: 3.4.20) ==
  ok    system SDL3                not installed (expected: project builds its pin)

== platform dev packages (needed to build vendored SDL3) ==
  ok    pkg-config wayland-client  1.26.0
  ok    pkg-config x11             1.8.13
  ok    pkg-config libdecor-0      0.2.5
  ok    pkg-config xkbcommon       1.13.1

== build tools ==
  ok    cmake                      4.3.0
  ok    ninja                      1.13.2
  ok    git                        2.56.1
  warn  ccache                     not installed (optional)
  warn  clang-format               not installed (optional for now)

0 failure(s), 4 warning(s)
RESULT: PASS
```

## --self-test --skip-gpu (CI-style; must pass everywhere)

```

VOXELRT SELF-TEST
==============================================================
build        : voxelrt 0.1.0 (RelWithDebInfo, GNU 16.2.1)
git          : 7cd1f67
team floors  : driver >= 580.178.04 | CUDA 13.0.88 | Vulkan SDK 1.4.363.1 | SDL 3.4.20
compiled with: CUDA toolkit 13.4.92 | Vulkan headers 363 (target API 1.3)
--------------------------------------------------------------
[ ok ] NVIDIA driver 620.70.06 (floor 580.178.04)
[ ok ] SDL 3.4.20 (pin) video backends: wayland, x11, offscreen, dummy, evdev
[ ok ] cpu-dda deterministic: 338 colors, luminance 30..227 (mean 177), contrast 413
[skip] GPU checks (--skip-gpu)
--------------------------------------------------------------
0 failure(s), 0 warning(s)
RESULT: PASS

```

## --self-test (full)

```

VOXELRT SELF-TEST
==============================================================
build        : voxelrt 0.1.0 (RelWithDebInfo, GNU 16.2.1)
git          : 1c09e83
team floors  : driver >= 580.178.04 | CUDA 13.0.88 | Vulkan SDK 1.4.363.1 | SDL 3.4.20
compiled with: CUDA toolkit 13.4.92 | Vulkan headers 363 (target API 1.3)
--------------------------------------------------------------
[ ok ] NVIDIA driver 620.70.06 (floor 580.178.04)
[ ok ] SDL 3.4.20 (pin) video backends: wayland, x11, offscreen, dummy, evdev
[ ok ] cpu-dda deterministic: 338 colors, luminance 30..227 (mean 177), contrast 413
[ ok ] Vulkan loader 1.4.363
[ ok ] Vulkan instance created (requested API 1.3.0)
[----] vk device: Intel(R) Graphics (RPL-S) | vendor 0x8086 | API 1.4.354 | extmem yes | ext sem yes | timeline yes
[----] vk device: NVIDIA GeForce RTX 4080 Laptop GPU | vendor 0x10de | API 1.4.357 | extmem yes | ext sem yes | timeline yes
[----] vk device: llvmpipe (LLVM 23.1.5, 256 bits) | vendor 0x10005 | API 1.4.354 | extmem yes | ext sem no | timeline yes
[ ok ] NVIDIA Vulkan device has the interop capabilities we need
[ ok ] CUDA driver API 13.5, runtime 13.4
[----] cuda device: NVIDIA GeForce RTX 4080 Laptop GPU | sm_89 | 11.6 GiB
[ ok ] CUDA/Vulkan device match: NVIDIA GeForce RTX 4080 Laptop GPU (83b680ff-8163-ab83-7863-022a096f2df2)
--------------------------------------------------------------
0 failure(s), 0 warning(s)
RESULT: PASS

```

## Deviations from docs/baseline.md

* Driver 620.70.06 and toolkit 13.4.92 are newer than the team baseline (allowed by floor policy).
* Vulkan SDK 1.4.363.1 matches; distro fallback is 1.4.350 when `vkdev` is not active.
* `ccache` and `clang-format` are not installed (optional).
