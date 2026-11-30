#!/usr/bin/env bash
# Arch: rolling versions are allowed (floor policy), record what you get.
set -euo pipefail
SUDO=${SUDO-sudo}
[ "$(id -u)" -eq 0 ] && SUDO=""
$SUDO pacman -S --needed \
    cmake ninja base-devel git pkgconf \
    wayland wayland-protocols libdecor libxkbcommon \
    libx11 libxext libxrandr libxi libxcursor libxfixes \
    libusb \
    vulkan-icd-loader vulkan-tools vulkan-validation-layers glslang \
    ccache clang
echo "done. Reminder: CUDA from NVIDIA's repo or extra/cuda; record the version."
