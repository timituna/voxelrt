#include "present/vk/present_vk.h"

#include <cstdio>

namespace present::vk {
namespace {

class VulkanPresenter final : public vrt::IPresenter {
public:
    const char* name() const override { return "vulkan (M2 stub)"; }
    bool init(vrt::IPlatform&, uint32_t, uint32_t) override {
        std::fprintf(stderr,
                     "[warn] Vulkan presenter is not implemented yet (M2). Use --presenter sdl.\n");
        return false;
    }
    void resize(uint32_t, uint32_t) override {}
    void present(const uint8_t*, uint32_t, uint32_t, uint32_t) override {}
    void shutdown() override {}
};

}  // namespace

std::unique_ptr<vrt::IPresenter> makeVulkanPresenter() {
    return std::make_unique<VulkanPresenter>();
}

}  // namespace present::vk
