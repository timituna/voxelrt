#pragma once
#include <memory>
#include <string>
#include <vector>

#include "vrt/platform.h"

namespace platform {

struct SdlInfo {
    int major = 0;
    int minor = 0;
    int patch = 0;
    std::vector<std::string> videoDrivers;
};

// Safe to call before SDL_Init (version + compiled-in backends only).
SdlInfo querySdlInfo();

std::unique_ptr<vrt::IPlatform> makeSdlPlatform();

}  // namespace platform
