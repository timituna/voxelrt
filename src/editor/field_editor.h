// One widget per visit() field: used by the inspector, the settings tab and the material editor.
#pragma once

#include "core/attributes.h"
#include "core/world.h"
#include "editor/widgets.h"

#include <map>
#include <string>
#include <string_view>

namespace vx::editor {

struct EulerCache { // Euler angles are ambiguous: keep what the user typed while it matches the entity
    Uuid entity;
    glm::quat rotation{1, 0, 0, 0};
    glm::vec3 degrees{0.0f};
};

// "maxSteps" -> "Max steps"
std::string displayName(std::string_view field);

class FieldEditor {
public:
    // Fields that cannot be used here, with the reason: they are greyed out.
    using Unavailable = std::map<std::string, std::string, std::less<>>;

    FieldEditor() = default;
    FieldEditor(const World& world, Uuid entity, EulerCache& euler) : world_(&world), entity_(entity), euler_(&euler) {}

    bool changed = false; // the visited copy differs from the original
    const Unavailable* unavailable = nullptr;
    const std::map<std::string, std::string, std::less<>>* help = nullptr; // tooltips by field name
    std::string choicePreview;    // non-empty: shown instead of the current choice
    bool choicePicked = false;    // a drop-down entry was clicked, even the current one

    void operator()(const char* name, bool& value);
    void operator()(const char* name, std::string& value);
    void operator()(const char* name, glm::vec3& value);
    void operator()(const char* name, glm::vec3& value, Color);
    void operator()(const char* name, glm::quat& value);
    void operator()(const char* name, float& value, Range range);
    void operator()(const char* name, float& value, Angle range);
    void operator()(const char* name, uint32_t& value);
    void operator()(const char* name, uint32_t& value, Range range);
    void operator()(const char* name, Uuid& value, EntityRef);
    void operator()(const char* name, Uuid& value, AssetRef);
    template <class E> void operator()(const char* name, E& value, Choices choices) {
        int index = static_cast<int>(value);
        choice(name, index, choices);
        value = static_cast<E>(index);
    }

private:
    void choice(const char* name, int& index, Choices choices);
    const char* begin(const char* name); // label, id and greying out; every begin() needs an end()
    void end(bool edited);

    const World* world_ = nullptr; // only needed for references
    Uuid entity_;
    EulerCache* euler_ = nullptr;
    std::string id_;
    const char* name_ = nullptr;
    const std::string* reason_ = nullptr;
};

} // namespace vx::editor
