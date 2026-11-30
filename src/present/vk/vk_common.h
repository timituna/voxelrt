#pragma once
#include <vulkan/vulkan.h>

// Compile-time floor: the oldest headers we support (Ubuntu 24.04 distro =
// 1.3.275). Team baseline is the pinned LunarG SDK 1.4.363.1; newer headers are
// fine. Runtime target is lower (see VRT_VULKAN_TARGET_API).
#if !defined(VK_HEADER_VERSION) || VK_HEADER_VERSION < 275
#  error "Vulkan headers too old: need VK_HEADER_VERSION >= 275 (Vulkan 1.3.275)."
#endif

// Runtime contract: request this (clamped to what the loader offers). Everything
// this project uses is core 1.3 or older.
#define VRT_VULKAN_TARGET_API VK_API_VERSION_1_3
