// The fields of components and of the graphics settings, as scripts see them: they come from the visit() lists, so a
// new field needs no code here (design v3 4.1). "innerAngle" is inner_angle, and angles are in degrees.
#pragma once

#include "core/components.h"
#include "core/settings.h"
#include "core/world.h"
#include "script/api.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vx::script {

struct FieldInfo {
    std::string name;
    ApiType type = ApiType::Any;
    std::string limits; // "0 to 100"; or the possible texts
    ScriptValue value;  // at first
};

struct ComponentInfo { // self.object.<name>.<field>
    std::string_view name;
    std::size_t type; // AnyComponent index
    std::string_view description;
    std::vector<FieldInfo> fields;
};
const std::vector<ComponentInfo>& components(); // those that scripts can use
const ComponentInfo* findComponent(std::string_view name);
std::string_view fieldDescription(std::string_view component, std::string_view field); // for the reference

ScriptValue readField(const World& world, Entity entity, const ComponentInfo& component, std::string_view field);
void writeField(World& world, Entity entity, const ComponentInfo& component, std::string_view field, const ScriptValue& value);

// Materials have names in scripts. `what` is for the message if there is none.
MaterialNumber materialFrom(const World& world, std::string_view what, const ScriptValue& value);

std::vector<FieldInfo> graphicsFields();
ScriptValue readGraphics(const RenderSettings& settings, std::string_view field);
void writeGraphics(RenderSettings& settings, std::string_view field, const ScriptValue& value);

} // namespace vx::script
