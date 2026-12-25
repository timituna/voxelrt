#include "core/input.h"

#include <algorithm>
#include <format>

namespace vx {
namespace {

constexpr const char* kKeyNames[] = {
    "",
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z",
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
    "Space", "Enter", "Tab", "Backspace", "Insert", "Delete", "Home", "End", "Page Up", "Page Down", "Left", "Right", "Up", "Down",
    "Left Shift", "Right Shift", "Left Ctrl", "Right Ctrl", "Left Alt", "Right Alt",
    "-", "=", "[", "]", "\\", ";", "'", "`", ",", ".", "/",
    "Keypad 0", "Keypad 1", "Keypad 2", "Keypad 3", "Keypad 4", "Keypad 5", "Keypad 6", "Keypad 7", "Keypad 8", "Keypad 9",
    "Keypad +", "Keypad -", "Keypad *", "Keypad /", "Keypad .", "Keypad Enter",
    "Left mouse button", "Middle mouse button", "Right mouse button",
};
static_assert(std::size(kKeyNames) == kKeyCount);

template <class F> bool anyKey(const InputAction& action, F&& f) {
    return std::any_of(action.keys.begin(), action.keys.end(), [&](Key key) { return f(std::size_t(key)); });
}

} // namespace

const char* keyName(Key key) {
    return kKeyNames[std::size_t(key)];
}

std::optional<Key> keyNamed(std::string_view name) {
    for (std::size_t i = 1; i < kKeyCount; ++i)
        if (name == kKeyNames[i]) return Key(i);
    return std::nullopt;
}

// ---- one frame -------------------------------------------------------------------------------------

void InputState::press(Key key) {
    if (held.test(std::size_t(key))) return; // keys repeat while they are held
    held.set(std::size_t(key));
    pressed.set(std::size_t(key));
}
void InputState::release(Key key) {
    if (!held.test(std::size_t(key))) return;
    held.reset(std::size_t(key));
    released.set(std::size_t(key));
}
void InputState::nextFrame() {
    pressed.reset();
    released.reset();
    mouse = glm::vec2(0.0f);
}

InputState InputGate::pass(const InputState& user, bool isOpen) {
    InputState seen;
    if (isOpen && wasOpen_) { // in the first frame, the click that opened it is still going on
        seen.pressed = user.pressed;
        seen.held = user.held & (held_ | user.pressed);
        seen.released = user.released & (held_ | user.pressed);
        seen.mouse = user.mouse;
    } else {
        seen.released = held_;
    }
    held_ = seen.held;
    wasOpen_ = isOpen;
    return seen;
}

// ---- what it means ----------------------------------------------------------------------------------

InputMap defaultInput() {
    return {{"move", ActionType::TwoDirections, {Key::W, Key::A, Key::S, Key::D}},
            {"look", ActionType::TwoDirections, {}, true},
            {"jump", ActionType::Button, {Key::Space}},
            {"run", ActionType::Button, {Key::LeftShift}},
            {"use", ActionType::Button, {Key::E}}};
}

std::string checkInput(const InputMap& map) {
    if (map.size() > kMaxActions) return std::format("there can be at most {} actions", kMaxActions);
    for (std::size_t i = 0; i < map.size(); ++i) {
        const InputAction& action = map[i];
        if (action.name.empty()) return "an action needs a name";
        if (action.name.size() > 100) return "the name of an action is too long";
        for (std::size_t j = 0; j < i; ++j)
            if (map[j].name == action.name) return std::format("there is already an action \"{}\"", action.name);
        if (action.keys.size() > kMaxKeys) return std::format("an action can have at most {} keys", kMaxKeys);
        const bool isButton = action.type == ActionType::Button;
        if (isButton && action.usesMouse) return "the movement of the mouse cannot be a button";
        if (!isButton && action.keys.size() % kDirectionNames.size() != 0) return "two directions need four keys each";
        for (const Key key : action.keys)
            if (std::size_t(key) >= kKeyCount || (isButton && key == Key::None)) return "there is no such key";
    }
    return {};
}

const InputAction* findAction(const InputMap& map, std::string_view name) {
    const auto found = std::find_if(map.begin(), map.end(), [&](const InputAction& action) { return action.name == name; });
    return found == map.end() ? nullptr : &*found;
}

bool isHeld(const InputAction& action, const InputState& state) {
    return anyKey(action, [&](std::size_t key) { return state.held.test(key); });
}
bool isPressed(const InputAction& action, const InputState& state) { // not if another key of the action was held before
    const std::bitset<kKeyCount> before = (state.held | state.released) & ~state.pressed;
    return anyKey(action, [&](std::size_t key) { return state.pressed.test(key); }) && !anyKey(action, [&](std::size_t key) { return before.test(key); });
}
bool isReleased(const InputAction& action, const InputState& state) {
    return anyKey(action, [&](std::size_t key) { return state.released.test(key); }) && !isHeld(action, state);
}

glm::vec2 directions(const InputAction& action, const InputState& state, float seconds) {
    constexpr glm::vec2 kWays[] = {{0, 1}, {-1, 0}, {0, -1}, {1, 0}}; // as kDirectionNames
    glm::vec2 keys(0.0f);
    for (std::size_t i = 0; i < action.keys.size(); ++i)
        if (action.keys[i] != Key::None && state.is(action.keys[i])) keys += kWays[i % std::size(kWays)];
    keys = glm::clamp(keys, -1.0f, 1.0f);
    if (const float length = glm::length(keys); length > 1.0f) keys /= length; // not faster diagonally
    constexpr float kPixels = 500.0f;
    if (action.usesMouse && seconds > 0.0f) keys += glm::vec2(state.mouse.x, -state.mouse.y) / (kPixels * seconds);
    return keys;
}

} // namespace vx
