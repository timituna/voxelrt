// Which keys do what during play (design v3 7.1). Part of the project, so changes can be undone.
#include "editor/panels.h"
#include "editor/widgets.h"

#include <imgui_stdlib.h>

#include <algorithm>
#include <format>
#include <optional>

namespace vx::editor {
namespace {

constexpr const char* kTypeNames[] = {"Button", "Two directions"}; // as ActionType

void setInput(const PanelContext& c, InputMap map, const char* what = "Change keys") {
    c.act(what, {SetInputMap{std::move(map)}});
}

// A key of an action, or a free place for one. A click asks for another key, a right-click takes it away.
void keyButton(const PanelContext& c, const InputMap& map, std::size_t index, std::size_t place, const char* label) {
    const std::vector<Key>& keys = map[index].keys;
    const Key key = place < keys.size() ? keys[place] : Key::None;
    ImGui::PushID(int(place));
    const std::string text = std::format("{}{}###key", label, key != Key::None ? keyName(key) : place < keys.size() ? "(none)" : "+");
    if (ImGui::Button(text.c_str())) c.state.wantedKey = {.action = map[index].name, .place = place, .open = true};
    if (key == Key::None) ImGui::SetItemTooltip("Click, then press the key.");
    else ImGui::SetItemTooltip("Click, then press another key. Right-click: remove it.");
    if (key != Key::None && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        InputMap next = map;
        if (map[index].type == ActionType::Button) next[index].keys.erase(next[index].keys.begin() + std::ptrdiff_t(place));
        else next[index].keys[place] = Key::None;
        setInput(c, std::move(next));
    }
    ImGui::PopID();
}
void nextToEachOther(const char* text) { // if there is room for something like this
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < ImGui::CalcTextSize(text).x + ImGui::GetStyle().FramePadding.x * 2.0f) ImGui::NewLine();
}

void drawAction(const PanelContext& c, const InputMap& map, std::size_t index) {
    const InputAction& action = map[index];
    const ImGuiStyle& style = ImGui::GetStyle();
    ImGui::PushID(int(index));
    const float remove = ImGui::GetFrameHeight(), type = ImGui::GetFontSize() * 10.0f;
    ImGui::SetNextItemWidth(std::max(50.0f, ImGui::GetContentRegionAvail().x - remove - type - style.ItemSpacing.x * 2.0f));
    EditedText& name = c.state.actionName;
    const bool isEdited = name.index == index;
    std::string text = isEdited ? name.text : action.name;
    if (ImGui::InputText("##name", &text)) name = {index, text};
    ImGui::SetItemTooltip("Scripts use this name: input.%s(\"%s\")", action.type == ActionType::Button ? "pressed" : "axis2", action.name.c_str());
    if (isEdited && ImGui::IsItemDeactivated()) {
        InputMap next = map;
        next[index].name = text;
        if (const std::string problem = checkInput(next); !problem.empty()) c.notify("Not possible: " + problem + ".");
        else if (text != action.name) setInput(c, std::move(next), "Rename action");
        name = {};
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(type);
    int kind = int(action.type);
    if (ImGui::Combo("##type", &kind, kTypeNames, int(std::size(kTypeNames))) && kind != int(action.type)) {
        InputMap next = map;
        next[index] = {action.name, ActionType(kind), {}};
        if (next[index].type == ActionType::TwoDirections) next[index].keys.assign(kDirectionNames.size(), Key::None);
        setInput(c, std::move(next), "Change action");
    }
    ImGui::SameLine();
    if (ImGui::Button("x", {remove, 0})) {
        InputMap next = map;
        next.erase(next.begin() + std::ptrdiff_t(index));
        setInput(c, std::move(next), "Remove action");
    }
    ImGui::SetItemTooltip("Remove this action. Scripts that use it stop with an error.");

    ImGui::Indent();
    if (action.type == ActionType::Button) {
        for (std::size_t place = 0; place <= std::min(action.keys.size(), kMaxKeys - 1); ++place) {
            if (place > 0) nextToEachOther(place < action.keys.size() ? keyName(action.keys[place]) : "+");
            keyButton(c, map, index, place, "");
        }
    } else {
        constexpr std::size_t kWays = kDirectionNames.size();
        for (std::size_t place = 0; place < action.keys.size(); ++place) {
            const std::string label = std::format("{}: ", kDirectionNames[place % kWays]);
            if (place % kWays != 0) nextToEachOther((label + keyName(action.keys[place])).c_str());
            keyButton(c, map, index, place, label.c_str());
        }
        bool usesMouse = action.usesMouse;
        if (ImGui::Checkbox("Movement of the mouse", &usesMouse)) {
            InputMap next = map;
            next[index].usesMouse = usesMouse;
            setInput(c, std::move(next));
        }
        if (action.keys.size() + kWays <= kMaxKeys) {
            nextToEachOther("Add keys");
            if (ImGui::Button("Add keys")) {
                InputMap next = map;
                next[index].keys.insert(next[index].keys.end(), kWays, Key::None);
                setInput(c, std::move(next));
            }
            ImGui::SetItemTooltip("Four more, for example the arrow keys");
        }
    }
    ImGui::Unindent();
    ImGui::Separator();
    ImGui::PopID();
}

} // namespace

void drawInputPanel(const PanelContext& c) {
    if (!ImGui::Begin(kInputWindow)) return ImGui::End();
    const InputMap& map = c.world.input();
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled(c.isPlaying() ? "Stop the game to change the keys." : "Scripts ask for these actions, not for keys. While the game runs, a click on the image gives it the keyboard and the mouse; Esc takes them back.");
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    ImGui::BeginDisabled(c.isPlaying());
    for (std::size_t i = 0; i < map.size(); ++i) drawAction(c, map, i);
    ImGui::BeginDisabled(map.size() >= kMaxActions);
    if (ImGui::Button("Add action")) {
        InputMap next = map;
        std::string name = "action";
        for (int i = 2; findAction(map, name); ++i) name = std::format("action {}", i);
        next.push_back({name, ActionType::Button, {}});
        setInput(c, std::move(next), "Add action");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(map == defaultInput());
    if (ImGui::Button("Back to the first ones")) setInput(c, defaultInput(), "Reset actions");
    ImGui::SetItemTooltip("The five actions of a new project, with their keys");
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::End();
}

void drawKeyDialog(const PanelContext& c) {
    WantedKey& wanted = c.state.wantedKey;
    if (!beginDialog("Press a key", wanted.open)) return;
    ImGui::Text("Press the key or the mouse button for \"%s\".", wanted.action.c_str());
    ImGui::TextDisabled("Esc: leave it as it is");
    std::optional<Key> pressed;
    for (std::size_t i = 1; c.frame.input && !ImGui::IsWindowAppearing() && i < kKeyCount; ++i)
        if (c.frame.input->pressed.test(i)) pressed = Key(i);
    if (pressed) {
        InputMap next = c.world.input();
        const auto action = std::find_if(next.begin(), next.end(), [&](const InputAction& one) { return one.name == wanted.action; });
        if (action != next.end()) {
            if (wanted.place >= action->keys.size()) action->keys.resize(wanted.place + 1, Key::None);
            action->keys[wanted.place] = *pressed;
            setInput(c, std::move(next));
        }
    }
    if (pressed || escapePressed()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

} // namespace vx::editor
