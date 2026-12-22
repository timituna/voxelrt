#include "app/paths.h"

#if VX_HAS_PRESENT
#include "present/window.h"
#endif

namespace vx::app {

std::filesystem::path baseDir() {
#if VX_HAS_PRESENT
    return present::basePath();
#else
    // Headless-only builds have no SDL. Platform-specific code is allowed in src/app only (design 7.2).
    return std::filesystem::read_symlink("/proc/self/exe").parent_path();
#endif
}

} // namespace vx::app
