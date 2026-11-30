// M1 software presenter: SDL_Renderer streaming texture, scaled to the window.
#include "present/sdl/sdl_presenter.h"

#include <SDL3/SDL.h>

#include "vrt/platform.h"

#include <cstdio>
#include <stdexcept>

namespace present::sdl {
namespace {

class SdlPresenter final : public vrt::IPresenter {
public:
    const char* name() const override { return "sdl-renderer"; }

    bool init(vrt::IPlatform& platform, uint32_t width, uint32_t height) override {
        window_ = static_cast<SDL_Window*>(platform.nativeWindowHandle());
        if (window_ == nullptr) {
            std::fprintf(stderr, "sdl presenter: platform has no window\n");
            return false;
        }
        renderer_ = SDL_CreateRenderer(window_, nullptr);
        if (renderer_ == nullptr) {
            std::fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
            return false;
        }
        SDL_SetRenderVSync(renderer_, 1);
        return createTexture(width, height);
    }

    void resize(uint32_t width, uint32_t height) override {
        if (width == width_ && height == height_) return;
        destroyTexture();
        createTexture(width, height);
    }

    void present(const uint8_t* rgba8, uint32_t width, uint32_t height, uint32_t pitch) override {
        if (renderer_ == nullptr) return;
        if (width != width_ || height != height_) resize(width, height);
        if (texture_ == nullptr) return;
        if (!SDL_UpdateTexture(texture_, nullptr, rgba8, static_cast<int>(pitch))) {
            std::fprintf(stderr, "SDL_UpdateTexture failed: %s\n", SDL_GetError());
            return;
        }
        SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
        SDL_RenderClear(renderer_);
        SDL_RenderTexture(renderer_, texture_, nullptr, nullptr);
        SDL_RenderPresent(renderer_);
    }

    void shutdown() override {
        destroyTexture();
        if (renderer_ != nullptr) SDL_DestroyRenderer(renderer_);
        renderer_ = nullptr;
    }

private:
    bool createTexture(uint32_t width, uint32_t height) {
        if (width == 0 || height == 0) return false;
        texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
                                     static_cast<int>(width), static_cast<int>(height));
        if (texture_ == nullptr) {
            std::fprintf(stderr, "SDL_CreateTexture failed: %s\n", SDL_GetError());
            return false;
        }
        SDL_SetTextureScaleMode(texture_, SDL_SCALEMODE_LINEAR);
        width_ = width;
        height_ = height;
        return true;
    }

    void destroyTexture() {
        if (texture_ != nullptr) SDL_DestroyTexture(texture_);
        texture_ = nullptr;
    }

    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* texture_ = nullptr;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
};

}  // namespace

std::unique_ptr<vrt::IPresenter> makeSdlPresenter() {
    return std::make_unique<SdlPresenter>();
}

}  // namespace present::sdl
