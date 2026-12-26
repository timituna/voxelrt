#include "present/window.h"

#include "core/log.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include <cfloat>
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

// Where W A S D are on a US keyboard; other keyboards have other letters there.
Key keyAt(SDL_Scancode code) {
    const auto among = [&](SDL_Scancode first, SDL_Scancode last, Key key) { return code >= first && code <= last ? Key(int(key) + int(code) - int(first)) : Key::None; };
    if (const Key key = among(SDL_SCANCODE_A, SDL_SCANCODE_Z, Key::A); key != Key::None) return key;
    if (const Key key = among(SDL_SCANCODE_1, SDL_SCANCODE_9, Key::Digit1); key != Key::None) return key;
    if (const Key key = among(SDL_SCANCODE_KP_1, SDL_SCANCODE_KP_9, Key::Keypad1); key != Key::None) return key;
    switch (code) {
    case SDL_SCANCODE_0: return Key::Digit0;
    case SDL_SCANCODE_SPACE: return Key::Space;
    case SDL_SCANCODE_RETURN: return Key::Enter;
    case SDL_SCANCODE_TAB: return Key::Tab;
    case SDL_SCANCODE_BACKSPACE: return Key::Backspace;
    case SDL_SCANCODE_INSERT: return Key::Insert;
    case SDL_SCANCODE_DELETE: return Key::Delete;
    case SDL_SCANCODE_HOME: return Key::Home;
    case SDL_SCANCODE_END: return Key::End;
    case SDL_SCANCODE_PAGEUP: return Key::PageUp;
    case SDL_SCANCODE_PAGEDOWN: return Key::PageDown;
    case SDL_SCANCODE_LEFT: return Key::Left;
    case SDL_SCANCODE_RIGHT: return Key::Right;
    case SDL_SCANCODE_UP: return Key::Up;
    case SDL_SCANCODE_DOWN: return Key::Down;
    case SDL_SCANCODE_LSHIFT: return Key::LeftShift;
    case SDL_SCANCODE_RSHIFT: return Key::RightShift;
    case SDL_SCANCODE_LCTRL: return Key::LeftCtrl;
    case SDL_SCANCODE_RCTRL: return Key::RightCtrl;
    case SDL_SCANCODE_LALT: return Key::LeftAlt;
    case SDL_SCANCODE_RALT: return Key::RightAlt;
    case SDL_SCANCODE_MINUS: return Key::Minus;
    case SDL_SCANCODE_EQUALS: return Key::Equal;
    case SDL_SCANCODE_LEFTBRACKET: return Key::LeftBracket;
    case SDL_SCANCODE_RIGHTBRACKET: return Key::RightBracket;
    case SDL_SCANCODE_BACKSLASH:
    case SDL_SCANCODE_NONUSBACKSLASH: return Key::Backslash;
    case SDL_SCANCODE_SEMICOLON: return Key::Semicolon;
    case SDL_SCANCODE_APOSTROPHE: return Key::Apostrophe;
    case SDL_SCANCODE_GRAVE: return Key::Grave;
    case SDL_SCANCODE_COMMA: return Key::Comma;
    case SDL_SCANCODE_PERIOD: return Key::Period;
    case SDL_SCANCODE_SLASH: return Key::Slash;
    case SDL_SCANCODE_KP_0: return Key::Keypad0;
    case SDL_SCANCODE_KP_PLUS: return Key::KeypadPlus;
    case SDL_SCANCODE_KP_MINUS: return Key::KeypadMinus;
    case SDL_SCANCODE_KP_MULTIPLY: return Key::KeypadMultiply;
    case SDL_SCANCODE_KP_DIVIDE: return Key::KeypadDivide;
    case SDL_SCANCODE_KP_PERIOD: return Key::KeypadPeriod;
    case SDL_SCANCODE_KP_ENTER: return Key::KeypadEnter;
    default: return Key::None;
    }
}
Key keyAt(Uint8 button) {
    return button == SDL_BUTTON_LEFT ? Key::MouseLeft : button == SDL_BUTTON_MIDDLE ? Key::MouseMiddle : button == SDL_BUTTON_RIGHT ? Key::MouseRight : Key::None;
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

void Window::giveInputToGame(bool wanted) {
    if (wanted == gameHasInput_) return;
    if (!SDL_SetWindowRelativeMouseMode(window_, wanted)) log::warn("the mouse cannot be kept in the window: {}", SDL_GetError());
    gameHasInput_ = wanted;
    mouseCaptured_ = false;
    if (wanted && ImGui::GetCurrentContext()) ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX); // it is nowhere over the GUI
}

void Window::readInput(const SDL_Event& event) {
    if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) {
        if (const Key key = keyAt(event.key.scancode); key != Key::None) event.key.down ? input_.press(key) : input_.release(key);
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        if (const Key key = keyAt(event.button.button); key != Key::None) event.button.down ? input_.press(key) : input_.release(key);
    } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
        input_.mouse += glm::vec2(event.motion.xrel, event.motion.yrel);
    } else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) { // the other window gets to know what is released
        for (std::size_t key = 1; key < kKeyCount; ++key) input_.release(Key(key));
    }
}

bool Window::isForGame(const SDL_Event& event) const {
    if (!gameHasInput_) return false;
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN: return event.key.scancode < SDL_SCANCODE_F1 || event.key.scancode > SDL_SCANCODE_F12;
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_TEXT_INPUT: return true;
    default: return false; // the GUI may have seen how a key was pressed, so it has to see how it is released
    }
}

Window::Events Window::pollEvents() {
    Events events;
    const bool hasGui = ImGui::GetCurrentContext() != nullptr;
    if (hasGui && !gameHasInput_) updateMouseCapture();
    input_.nextFrame();
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        readInput(event);
        if (gameHasInput_ && ((event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE) || event.type == SDL_EVENT_WINDOW_FOCUS_LOST)) {
            giveInputToGame(false);
            if (event.type == SDL_EVENT_KEY_DOWN) continue; // that is all it means here
        }
        if (isForGame(event)) continue;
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

float Window::refreshRate() const {
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window_));
    return mode ? mode->refresh_rate : 0.0f;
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
