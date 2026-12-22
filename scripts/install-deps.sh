#!/usr/bin/env bash
# Installs everything needed to build, run and test on Fedora or Ubuntu. CI uses this script too, so
# the lists are known to work. The README explains what the packages are for: keep both in sync.
set -euo pipefail

sudo=""
if [ "$(id -u)" -ne 0 ]; then sudo="sudo"; fi

. /etc/os-release
case "$ID" in
fedora)
    $sudo dnf install -y \
        gcc-c++ clang cmake ninja-build git pkgconf-pkg-config \
        glslc spirv-tools vulkan-loader-devel vulkan-validation-layers vulkan-tools mesa-vulkan-drivers \
        libX11-devel libXext-devel libXrandr-devel libXcursor-devel libXi-devel libXfixes-devel \
        libxkbcommon-devel wayland-devel wayland-protocols-devel libdecor-devel mesa-libEGL-devel dbus-devel \
        xorg-x11-server-Xvfb
    ;;
ubuntu)
    $sudo apt-get update
    $sudo apt-get install -y \
        g++ clang cmake ninja-build git pkg-config \
        glslc spirv-tools libvulkan-dev vulkan-validationlayers vulkan-tools mesa-vulkan-drivers \
        libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev \
        libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libdbus-1-dev \
        xvfb
    ;;
*)
    echo "No package list for '$ID'. See the README for the Fedora and Ubuntu packages." >&2
    exit 1
    ;;
esac
