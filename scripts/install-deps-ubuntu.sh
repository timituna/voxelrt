#!/usr/bin/env bash
# Ubuntu 24.04: build + platform dependencies. SDL3 is vendored by the project
# (no SDL3 package exists on 24.04); Vulkan headers/loader come from the pinned
# LunarG SDK 1.4.363.1, with distro packages as fallback.
set -euo pipefail
SUDO=${SUDO-sudo}
[ "$(id -u)" -eq 0 ] && SUDO=""
$SUDO apt-get update
$SUDO apt-get install -y \
    cmake ninja-build build-essential git pkg-config \
    libwayland-dev wayland-protocols libdecor-0-dev libxkbcommon-dev \
    libx11-dev libxext-dev libxrandr-dev libxi-dev libxcursor-dev libxfixes-dev \
    libusb-1.0-0-dev \
    libvulkan1 vulkan-tools vulkan-validationlayers glslang-tools \
    ccache clang-format
echo "done. Reminder: CUDA toolkit 13.0+ from NVIDIA's repo; driver via ubuntu-drivers/NVIDIA repo."
