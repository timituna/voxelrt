// SDL3 window and events. SDL types do not leave this module's .cpp files.
#pragma once

#include "core/input.h"
#include "gpu/vk.h"

#include <filesystem>
#include <string>
#include <vector>

struct SDL_Window;
union SDL_Event;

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
    Events pollEvents();   // phase 1: forwards everything to ImGui, unless the game has the input

    // What the user does with the keyboard and the mouse since the last pollEvents(), whoever it is for.
    const InputState& input() const { return input_; }
    // While the game has the input (design v3 7.1), the cursor is hidden and cannot leave the window, and the GUI gets
    // only Escape and the function keys. Escape ends this, and so does another window that comes to the front.
    void giveInputToGame(bool wanted);
    bool gameHasInput() const { return gameHasInput_; }
    void waitForEvent(int milliseconds); // sleeps until something happens, but not longer than this

    // Minimized, on another workspace or completely covered: nobody would see a new frame.
    bool isHidden() const;
    bool hasFocus() const;
    void setVisible(bool visible);

    VkExtent2D pixelSize() const; // {0, 0} while minimized
    float displayScale() const;   // 1.0 = 96 dpi
    float refreshRate() const;    // of the display that shows most of the window, per second; 0: unknown
    void resize(int width, int height);
    void setTitle(const char* title);

    std::vector<const char*> vulkanExtensions() const; // instance extensions the surface needs
    SDL_Window* handle() const { return window_; }

private:
    void updateMouseCapture();
    void readInput(const SDL_Event& event);
    bool isForGame(const SDL_Event& event) const;

    SDL_Window* window_ = nullptr;
    InputState input_;
    bool gameHasInput_ = false;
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
