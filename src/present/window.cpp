#include "present/window.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include <format>
#include <stdexcept>
#include <string_view>

namespace vx::present {
namespace {

std::runtime_error sdlError(const char* what) {
    return std::runtime_error(std::format("{}: {}", what, SDL_GetError()));
}

// Does the GUI have a use for Escape (cancel an edit, close a popup)?
bool guiWantsEscape() {
    if (!ImGui::GetCurrentContext()) return false;
    return ImGui::GetIO().WantTextInput || ImGui::IsAnyItemActive() ||
           ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
}

} // namespace

std::filesystem::path basePath() {
    const char* path = SDL_GetBasePath();
    if (!path) throw sdlError("cannot locate the executable");
    return path;
}

std::filesystem::path preferencesPath() {
    char* path = SDL_GetPrefPath("", "voxel-app");
    if (!path) return {};
    const std::filesystem::path result(path);
    SDL_free(path);
    return result;
}

std::string openInDefaultProgram(const std::filesystem::path& file) {
    std::string url = "file://"; // with the characters that mean something in a URL written as numbers
    const std::u8string path = file.generic_u8string();
    if (!path.starts_with(u8'/')) url += '/'; // "C:/..."
    for (const char8_t c : path) {
        const bool isPlain = (c >= u8'a' && c <= u8'z') || (c >= u8'A' && c <= u8'Z') || (c >= u8'0' && c <= u8'9') || std::u8string_view(u8"/-_.~:").find(c) != std::u8string_view::npos;
        if (isPlain) url += static_cast<char>(c);
        else url += std::format("%{:02X}", static_cast<unsigned>(c));
    }
    return SDL_OpenURL(url.c_str()) ? std::string() : std::string(SDL_GetError());
}

Window::Window(const char* title, int width, int height) {
    if (!SDL_Init(SDL_INIT_VIDEO))
        throw std::runtime_error(std::format("no display available ({}). Use --headless FILE.png to render without a window.",
                                             SDL_GetError()));
    constexpr SDL_WindowFlags kFlags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    window_ = SDL_CreateWindow(title, width, height, kFlags);
    if (!window_) {
        const std::runtime_error error = sdlError("cannot create a Vulkan window");
        SDL_Quit();
        throw error;
    }
    SDL_SetWindowMinimumSize(window_, 320, 240);
}

Window::~Window() {
    SDL_DestroyWindow(window_);
    SDL_Quit();
}

// While the GUI hides the cursor during a drag (looking around), the mouse is captured, so that the
// screen edge does not end the movement. The GUI still reads everything from ImGui's IO.
void Window::updateMouseCapture() {
    ImGuiIO& io = ImGui::GetIO();
    const bool wanted = ImGui::GetMouseCursor() == ImGuiMouseCursor_None && io.MouseDown[ImGuiMouseButton_Right];
    if (wanted == mouseCaptured_) return;
    if (!SDL_SetWindowRelativeMouseMode(window_, wanted)) return; // not supported: the cursor stays free
    mouseCaptured_ = wanted;
    mouseX_ = io.MousePos.x;
    mouseY_ = io.MousePos.y;
}

Window::Events Window::pollEvents() {
    Events events;
    const bool hasGui = ImGui::GetCurrentContext() != nullptr;
    if (hasGui) updateMouseCapture();
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (mouseCaptured_ && event.type == SDL_EVENT_MOUSE_MOTION) {
            mouseX_ += event.motion.xrel;
            mouseY_ += event.motion.yrel;
            ImGui::GetIO().AddMousePosEvent(mouseX_, mouseY_);
            continue;
        }
        if (hasGui) ImGui_ImplSDL3_ProcessEvent(&event);
        if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) events.quit = true;
        if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE && !guiWantsEscape()) events.escape = true;
    }
    return events;
}

void Window::waitForEvent(int milliseconds) {
    SDL_WaitEventTimeout(nullptr, milliseconds); // the event stays in the queue
}

bool Window::isHidden() const {
    // Wayland does not tell a program that its window is minimized. It says that the window is not
    // visible at the moment, which SDL reports as occluded.
    return (SDL_GetWindowFlags(window_) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN)) != 0;
}

bool Window::hasFocus() const {
    return (SDL_GetWindowFlags(window_) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

void Window::setVisible(bool visible) {
    if (visible) SDL_ShowWindow(window_);
    else SDL_HideWindow(window_);
}

VkExtent2D Window::pixelSize() const {
    if (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) return {0, 0};
    int width = 0, height = 0;
    SDL_GetWindowSizeInPixels(window_, &width, &height);
    return {static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
}

float Window::displayScale() const {
    const float scale = SDL_GetWindowDisplayScale(window_);
    return scale > 0.0f ? scale : 1.0f;
}

void Window::resize(int width, int height) {
    SDL_SetWindowSize(window_, width, height);
}

void Window::setTitle(const char* title) {
    SDL_SetWindowTitle(window_, title);
}

std::vector<const char*> Window::vulkanExtensions() const {
    uint32_t count = 0;
    const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
    if (!names) throw sdlError("SDL cannot use Vulkan here");
    return {names, names + count};
}

Surface::Surface(const Window& window, VkInstance instance) : instance_(instance) {
    if (!SDL_Vulkan_CreateSurface(window.handle(), instance, nullptr, &surface_))
        throw sdlError("cannot create the window surface");
}

Surface::~Surface() {
    SDL_Vulkan_DestroySurface(instance_, surface_, nullptr);
}

} // namespace vx::present
