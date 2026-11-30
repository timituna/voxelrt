#!/usr/bin/env bash
# Per-machine environment report. Exit 0 unless a hard failure is found.
# Paste the output into docs/env/<name>.md and attach it to your PR.
set -uo pipefail
fail=0
warn=0
ok()   { printf '  ok    %-26s %s\n' "$1" "$2"; }
bad()  { printf '  FAIL  %-26s %s\n' "$1" "$2"; fail=$((fail + 1)); }
wrn()  { printf '  warn  %-26s %s\n' "$1" "$2"; warn=$((warn + 1)); }
section() { printf '\n== %s ==\n' "$1"; }
ver_ge() { [ "$(printf '%s\n%s\n' "$2" "$1" | sort -V | head -1)" = "$2" ]; }

section "system"
if [ -r /etc/os-release ]; then . /etc/os-release; fi
printf '  %-28s %s\n' "distro" "${PRETTY_NAME:-unknown} ($(uname -r))"
printf '  %-28s %s\n' "session" "${XDG_SESSION_TYPE:-unknown} / ${XDG_CURRENT_DESKTOP:-unknown}"
printf '  %-28s %s\n' "cpus" "$(nproc)"

section "nvidia driver (team floor: 580.178.04)"
DRIVER_FLOOR=580.178.04
if [ -r /proc/driver/nvidia/version ]; then
    driver=$(grep -oE '[0-9]{3}\.[0-9]+\.[0-9]+' /proc/driver/nvidia/version | head -1)
    if ver_ge "$driver" "$DRIVER_FLOOR"; then ok "driver" "$driver"; else bad "driver" "$driver < $DRIVER_FLOOR"; fi
    if [ -e /dev/nvidia0 ]; then ok "gpu device nodes" "/dev/nvidia0 present"; else wrn "gpu device nodes" "no /dev/nvidia0 (container/sandbox?)"; fi
else
    wrn "driver" "/proc/driver/nvidia/version missing (container/CI?)"
fi

section "cuda toolkit (team floor: 13.0 / baseline 13.0.88)"
if command -v nvcc >/dev/null 2>&1; then
    cuda_ver=$(nvcc --version | sed -n 's/.*release \([0-9.]*\).*/\1/p')
    if ver_ge "$cuda_ver" "13.0"; then ok "nvcc" "$cuda_ver"; else bad "nvcc" "$cuda_ver < 13.0"; fi
    if [ "$cuda_ver" != "13.0.88" ]; then wrn "toolkit baseline" "$cuda_ver != 13.0.88 (allowed, CI pins floor)"; fi
    gcc_major=$(gcc -dumpversion 2>/dev/null | cut -d. -f1)
    if [ -n "${gcc_major:-}" ] && [ "$gcc_major" -ge 16 ] && ! ver_ge "$cuda_ver" "13.4"; then
        wrn "host compiler" "CUDA $cuda_ver + GCC $gcc_major may be unsupported (need NVCC_CCBIN<=g++-15)"
    fi
else
    bad "nvcc" "not found"
fi

section "vulkan (team SDK: 1.4.363.1, API target 1.3, header floor 1.3.275)"
vk_header=""
if [ -n "${VULKAN_SDK:-}" ] && [ -r "$VULKAN_SDK/include/vulkan/vulkan_core.h" ]; then
    vk_header=$(sed -n 's/^#define VK_HEADER_VERSION //p' "$VULKAN_SDK/include/vulkan/vulkan_core.h")
    ok "VULKAN_SDK" "$VULKAN_SDK (header ${vk_header})"
elif [ -r /usr/include/vulkan/vulkan_core.h ]; then
    vk_header=$(sed -n 's/^#define VK_HEADER_VERSION //p' /usr/include/vulkan/vulkan_core.h)
    wrn "VULKAN_SDK" "unset; using distro headers ${vk_header} (run 'vkdev' for the pinned SDK)"
fi
if [ -n "$vk_header" ]; then
    if [ "$vk_header" -ge 275 ] 2>/dev/null; then ok "vulkan headers" "VK_HEADER_VERSION $vk_header"; else bad "vulkan headers" "$vk_header < 275"; fi
    if [ "$vk_header" != 363 ]; then wrn "sdk baseline" "headers $vk_header != 363 (team SDK 1.4.363.1)"; fi
fi
if command -v vulkaninfo >/dev/null 2>&1; then
    vk_inst=$(vulkaninfo --summary 2>/dev/null | sed -n 's/^Vulkan Instance Version: //p' | head -1)
    [ -n "$vk_inst" ] && ok "vulkan loader" "$vk_inst" || wrn "vulkan loader" "vulkaninfo produced no version"
else
    wrn "vulkaninfo" "not installed"
fi
if ls /usr/share/vulkan/icd.d/nvidia_icd*.json >/dev/null 2>&1; then ok "nvidia ICD" "nvidia_icd.json present"; else wrn "nvidia ICD" "no nvidia_icd.json (wrong driver or container)"; fi
if ls /usr/share/vulkan/explicit_layer.d/VkLayer_khronos_validation.json >/dev/null 2>&1 ||
   { [ -n "${VULKAN_SDK:-}" ] && [ -e "$VULKAN_SDK/share/vulkan/explicit_layer.d/VkLayer_khronos_validation.json" ]; }; then
    ok "validation layers" "khronos validation present"
else
    wrn "validation layers" "VK_LAYER_KHRONOS_validation not found (debug only)"
fi

section "sdl3 (vendored pin: 3.4.20)"
if pkg-config --exists sdl3 2>/dev/null; then
    wrn "system SDL3" "$(pkg-config --modversion sdl3) installed (project vendors its own; do not link it)"
else
    ok "system SDL3" "not installed (expected: project builds its pin)"
fi

section "platform dev packages (needed to build vendored SDL3)"
for m in wayland-client x11 libdecor-0 xkbcommon; do
    v=$(pkg-config --modversion "$m" 2>/dev/null || true)
    [ -n "$v" ] && ok "pkg-config $m" "$v" || bad "pkg-config $m" "missing"
done

section "build tools"
if command -v cmake >/dev/null 2>&1; then
    cmake_ver=$(cmake --version | head -1 | awk '{print $3}')
    if ver_ge "$cmake_ver" "3.28"; then ok "cmake" "$cmake_ver"; else bad "cmake" "$cmake_ver < 3.28"; fi
else
    bad "cmake" "not found"
fi
command -v ninja >/dev/null 2>&1 && ok "ninja" "$(ninja --version)" || bad "ninja" "not found"
command -v git >/dev/null 2>&1 && ok "git" "$(git --version | awk '{print $3}')" || bad "git" "not found"
command -v ccache >/dev/null 2>&1 && ok "ccache" "$(ccache --version | head -1 | awk '{print $3}')" || wrn "ccache" "not installed (optional)"
command -v clang-format >/dev/null 2>&1 && ok "clang-format" "$(clang-format --version | awk '{print $3}')" || wrn "clang-format" "not installed (optional for now)"

printf '\n%d failure(s), %d warning(s)\n' "$fail" "$warn"
[ "$fail" -eq 0 ] && printf 'RESULT: PASS\n' || printf 'RESULT: FAIL\n'
exit "$fail"
