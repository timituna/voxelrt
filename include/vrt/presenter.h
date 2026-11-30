#pragma once
#include <cstdint>

namespace vrt {

class IPlatform;

// Presenter seam. M0/M1: software presenters consume a host RGBA8 buffer.
// M2 adds a device-buffer path fed by the interop frame ring; that interface
// change goes through a 3-way contract review.
class IPresenter {
public:
    virtual ~IPresenter() = default;
    virtual const char* name() const = 0;
    virtual bool init(IPlatform& platform, uint32_t width, uint32_t height) = 0;
    virtual void resize(uint32_t width, uint32_t height) = 0;
    virtual void present(const uint8_t* rgba8, uint32_t width, uint32_t height, uint32_t pitch) = 0;
    virtual void shutdown() = 0;
};

}  // namespace vrt
