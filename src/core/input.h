// What the user does with the keyboard and the mouse, and what that means in a game (design v3 7.1). Scripts ask for
// actions, not keys; the project says which keys belong to which action. Plain data, so tests can play back input.
#pragma once

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

namespace vx {

// Keys are named by their place on a US keyboard, so that W A S D lie together on every one. Escape and the function
// keys belong to the program. Projects store the names, so the numbers may change.
enum class Key : uint8_t {
    None,
    A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Digit0, Digit1, Digit2, Digit3, Digit4, Digit5, Digit6, Digit7, Digit8, Digit9,
    Space, Enter, Tab, Backspace, Insert, Delete, Home, End, PageUp, PageDown, Left, Right, Up, Down,
    LeftShift, RightShift, LeftCtrl, RightCtrl, LeftAlt, RightAlt,
    Minus, Equal, LeftBracket, RightBracket, Backslash, Semicolon, Apostrophe, Grave, Comma, Period, Slash,
    Keypad0, Keypad1, Keypad2, Keypad3, Keypad4, Keypad5, Keypad6, Keypad7, Keypad8, Keypad9,
    KeypadPlus, KeypadMinus, KeypadMultiply, KeypadDivide, KeypadPeriod, KeypadEnter,
    MouseLeft, MouseMiddle, MouseRight,
};
inline constexpr std::size_t kKeyCount = std::size_t(Key::MouseRight) + 1;
const char* keyName(Key key);                         // "W", "Left Shift", "Left mouse button"
std::optional<Key> keyNamed(std::string_view name);   // nullopt: there is none
constexpr bool isMouseButton(Key key) { return key >= Key::MouseLeft; }

// ---- one frame -------------------------------------------------------------------------------------
struct InputState {
    std::bitset<kKeyCount> held;               // at the end of the frame
    std::bitset<kKeyCount> pressed, released;  // in this frame; both if a key was only touched
    glm::vec2 mouse{0.0f};                     // how far it was moved, in pixels: x to the right, y down

    bool is(Key key) const { return held.test(std::size_t(key)); }
    void press(Key key);
    void release(Key key);
    void nextFrame(); // what is held stays held
    bool operator==(const InputState&) const = default;
};

// Decides what the game gets to see: only what happens while it has the keyboard and the mouse. What was held before
// does not count until it is pressed again, and afterwards everything is released.
class InputGate {
public:
    InputState pass(const InputState& user, bool isOpen);

private:
    std::bitset<kKeyCount> held_; // that the game knows of
    bool wasOpen_ = false;
};

// ---- what it means ----------------------------------------------------------------------------------
enum class ActionType : uint8_t {
    Button,        // pressed, held, released
    TwoDirections, // to the right and forward, or up
};

struct InputAction {
    std::string name; // as in scripts
    ActionType type = ActionType::Button;
    std::vector<Key> keys;    // of a button: any of them. Of two directions: forward, left, back, right, and maybe four more
    bool usesMouse = false;   // two directions: its movement
    bool operator==(const InputAction&) const = default;
};
using InputMap = std::vector<InputAction>;

inline constexpr std::size_t kMaxActions = 100;
inline constexpr std::size_t kMaxKeys = 8; // of one action
inline constexpr std::array<const char*, 4> kDirectionNames{"Forward", "Left", "Back", "Right"};

InputMap defaultInput();
std::string checkInput(const InputMap& map); // empty: it is possible; otherwise why not
const InputAction* findAction(const InputMap& map, std::string_view name);

bool isHeld(const InputAction& action, const InputState& state);
bool isPressed(const InputAction& action, const InputState& state);
bool isReleased(const InputAction& action, const InputState& state);
// x to the right, y forward or up. Keys give a length of 1. The mouse gives its speed, and 1 is 500 pixels per second:
// so with both, a number of degrees per second times this times the seconds of the frame is how far something turns.
glm::vec2 directions(const InputAction& action, const InputState& state, float seconds);

} // namespace vx
