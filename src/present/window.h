// SDL3 window and events. SDL types do not leave this module's .cpp files.
#pragma once

#include "gpu/vk.h"

#include <filesystem>
#include <string>
#include <vector>

struct SDL_Window;

namespace vx::present {

std::filesystem::path basePath();        // directory of the executable
std::filesystem::path preferencesPath(); // the user's folder for this program, created if needed; empty = none
// Shows a file with the program that the user has chosen for that kind of file. Returns why that failed, or nothing.
std::string openInDefaultProgram(const std::filesystem::path& file);

class Window {
public:
    Window(const char* title, int width, int height); // size in window units, not pixels
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    struct Events {
        bool quit = false;    // the window's close button, or the desktop is shutting down
        bool escape = false;  // pressed, and the GUI has no use for it
    };
    Events pollEvents();   // phase 1: forwards everything to ImGui
    void waitForEvent(int milliseconds); // sleeps until something happens, but not longer than this

    // Minimized, on another workspace or completely covered: nobody would see a new frame.
    bool isHidden() const;
    bool hasFocus() const;
    void setVisible(bool visible);

    VkExtent2D pixelSize() const; // {0, 0} while minimized
    float displayScale() const;   // 1.0 = 96 dpi
    void resize(int width, int height);
    void setTitle(const char* title);

    std::vector<const char*> vulkanExtensions() const; // instance extensions the surface needs
    SDL_Window* handle() const { return window_; }

private:
    void updateMouseCapture();

    SDL_Window* window_ = nullptr;
    bool mouseCaptured_ = false;
    float mouseX_ = 0.0f, mouseY_ = 0.0f; // unbounded position reported to ImGui while captured
};

// The window's Vulkan surface. Must be destroyed before the instance and after the Display.
class Surface {
public:
    Surface(const Window& window, VkInstance instance);
    ~Surface();
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;
    VkSurfaceKHR handle() const { return surface_; }

private:
    VkInstance instance_;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
};

} // namespace vx::present
