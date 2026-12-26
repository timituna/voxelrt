// One widget per visit() field: used by the inspector, the settings tab and the material editor.
#pragma once

#include "core/attributes.h"
#include "core/world.h"
#include "editor/widgets.h"

#include <any>
#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace vx::editor {

struct EulerCache { // Euler angles are ambiguous: keep what the user typed while it matches the entity
    Uuid entity;
    glm::quat rotation{1, 0, 0, 0};
    glm::vec3 degrees{0.0f};
};

// While something else changes the values, too: the field that the user has in hand keeps what they made of it (design v3 3.4).
struct HeldValue {
    ImGuiID widget = 0;
    std::any value;
    bool isEdited = false;
};

// "maxSteps" -> "Max steps"
std::string displayName(std::string_view field);

class FieldEditor {
public:
    // Fields that cannot be used here, with the reason: they are greyed out.
    using Unavailable = std::map<std::string, std::string, std::less<>>;

    FieldEditor() = default;
    FieldEditor(Uuid entity, EulerCache& euler) : entity_(entity), euler_(&euler) {}

    bool changed = false; // the visited copy differs from the original
    const Unavailable* unavailable = nullptr;
    const std::map<std::string, std::string, std::less<>>* help = nullptr; // tooltips by field name
    const char* label = nullptr;  // instead of the name of the field
    std::optional<ImVec4> labelColor;
    float roomRight = 0.0f;       // of the widget, for something behind it
    std::string choicePreview;    // non-empty: shown instead of the current choice
    bool choicePicked = false;    // a drop-down entry was clicked, even the current one
    HeldValue* held = nullptr;    // during play
    std::function<bool(const char* name, Uuid& value)> object; // draws the choice of an object

    void operator()(const char* name, bool& value);
    void operator()(const char* name, std::string& value);
    void operator()(const char* name, glm::vec3& value);
    void operator()(const char* name, glm::vec3& value, Color);
    void operator()(const char* name, glm::quat& value);
    void operator()(const char* name, float& value, Range range);
    void operator()(const char* name, float& value, Angle range);
    void operator()(const char* name, uint32_t& value);
    void operator()(const char* name, uint32_t& value, Range range);
    void operator()(const char* name, Uuid& value, AssetRef);
    void operator()(const char* name, Uuid& value, ObjectRef);
    void operator()(const char*, Uuid&, ImageRef) {} // the materials panel draws these
    void operator()(const char*, Uuid&, MaterialRef) {} // the inspector draws these
    void operator()(const char* name, uint32_t& value, OneOf choices);
    void operator()(const char*, std::vector<ScriptUse>&) {} // the inspector draws these, see script_editor.cpp

    // For fields that no visit() list describes.
    void number(const char* name, double& value, std::optional<double> min, std::optional<double> max);
    void operator()(const char* name, glm::vec2& value);
    template <class E> void operator()(const char* name, E& value, Choices choices) {
        int index = static_cast<int>(value);
        choice(name, index, choices);
        value = static_cast<E>(index);
    }

private:
    void choice(const char* name, int& index, Choices choices);
    const char* begin(const char* name); // label, id and greying out; every begin() needs an end()
    template <class T> const char* begin(const char* name, T& value) {
        const char* id = begin(name);
        if (held && held->widget == ImGui::GetID(id))
            if (const T* mine = std::any_cast<T>(&held->value)) value = *mine;
        return id;
    }
    void end(bool edited);
    template <class T> void end(bool edited, const T& value) {
        const ImGuiID widget = ImGui::GetID(id_.c_str());
        if (held && ImGui::IsItemActive()) {
            const bool before = held->widget == widget && held->isEdited;
            *held = {widget, value, before || edited};
            edited = held->isEdited; // set again in each frame, in case a script sets it as well
        } else if (held && held->widget == widget) {
            *held = {};
        }
        end(edited);
    }

    Uuid entity_;
    EulerCache* euler_ = nullptr;
    std::string id_;
    const char* name_ = nullptr;
    const std::string* reason_ = nullptr;
};

} // namespace vx::editor
