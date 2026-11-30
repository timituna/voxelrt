#!/usr/bin/env bash
# Fedora 45: build + platform dependencies. SDL3 and Vulkan headers are pinned by
# the project (FetchContent / vkdev shell); run this only for the rest.
set -euo pipefail
SUDO=${SUDO-sudo}
[ "$(id -u)" -eq 0 ] && SUDO=""
$SUDO dnf install -y \
    cmake ninja-build gcc gcc-c++ git pkgconf-pkg-config \
    wayland-devel wayland-protocols-devel libdecor-devel libxkbcommon-devel \
    libX11-devel libXext-devel libXrandr-devel libXi-devel libXcursor-devel libXfixes-devel \
    libusb1-devel \
    vulkan-loader vulkan-tools vulkan-validation-layers glslang \
    ccache clang-format
echo "done. Reminder: CUDA toolkit 13.0+ comes from NVIDIA's repo; driver from RPM Fusion."
