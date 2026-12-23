// Values of script properties, as they are saved with a project (design v3 4.2). No script language is involved.
#pragma once

#include "core/uuid.h"

#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include <glm/glm.hpp>

namespace vx {

// Raised when the functions for scripts change so that existing scripts may stop working. Projects store it.
inline constexpr int kScriptApiVersion = 1;

// A Uuid names an object of the scene; null = none.
using PropertyValue = std::variant<bool, double, std::string, glm::vec2, glm::vec3, Uuid>;

struct ScriptProperty {
    std::string name;
    PropertyValue value;
    bool operator==(const ScriptProperty&) const = default;
};

struct ScriptUse { // one script of an object
    Uuid script;   // a ScriptFile
    std::vector<ScriptProperty> properties; // only those that differ from what the script says
    bool operator==(const ScriptUse&) const = default;
};

// ---- what is known about a script file, for the inspector ----------------------------------------
struct PropertyInfo {
    std::string name;
    PropertyValue value;              // the default
    std::optional<double> min, max;   // numbers only
    bool isColor = false;             // vectors only
};
struct ScriptInfo {
    std::vector<PropertyInfo> properties; // in the order in which they are shown
    std::string error;                    // non-empty: why the script cannot be used
};
using ScriptFiles = std::map<std::string, ScriptInfo, std::less<>>; // those in the project's folder, by path below scripts/

} // namespace vx
