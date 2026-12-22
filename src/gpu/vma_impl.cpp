// The one translation unit that compiles VMA.
#include <vulkan/vulkan.h>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#endif
#define VMA_IMPLEMENTATION
#include "gpu/vma.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
