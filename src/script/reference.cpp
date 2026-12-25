#include "script/reference.h"

#include "script/fields.h"
#include "script/language.h"

#include <format>

namespace vx::script {
namespace {

std::string shortName(ApiType type) {
    switch (type) {
    case ApiType::Nothing: return "nothing";
    case ApiType::Any: return "anything";
    case ApiType::YesNo: return "true/false";
    case ApiType::Number: return "number";
    case ApiType::Text: return "text";
    case ApiType::Vec2: return "vec2";
    case ApiType::Vec3: return "vec3";
    case ApiType::Object: return "object";
    case ApiType::List: return "list";
    case ApiType::Record: return "table";
    }
    return "?";
}

std::string valueText(const ScriptValue& value) {
    if (const bool* v = value.as<bool>()) return *v ? "true" : "false";
    if (const double* v = value.as<double>()) return std::format("{:.5g}", *v);
    if (const std::string* v = value.as<std::string>()) return std::format("\"{}\"", *v);
    if (const glm::vec2* v = value.as<glm::vec2>()) return std::format("vec2({:.4g}, {:.4g})", v->x, v->y);
    if (const glm::vec3* v = value.as<glm::vec3>()) return std::format("vec3({:.4g}, {:.4g}, {:.4g})", v->x, v->y, v->z);
    return "nothing";
}

std::string parameters(const std::vector<ApiParam>& params) {
    std::string text;
    for (const ApiParam& param : params) text += std::format("{}{}{}", text.empty() ? "" : ", ", param.name, param.optional ? "?" : "");
    return text;
}

void addEntry(std::string& text, const ApiEntry& entry) {
    const char* const separator = entry.kind == ApiKind::Method ? ":" : ".";
    const bool isValue = entry.kind == ApiKind::Value || entry.kind == ApiKind::Property;
    text += std::format("#### `{}{}{}{}`\n\n", entry.area, separator, entry.name, isValue ? "" : "(" + parameters(entry.params) + ")");
    if (isValue) text += std::format("*{}{}* – {}\n\n", shortName(entry.returns), entry.set ? "" : ", can only be read", entry.description);
    else if (entry.returns == ApiType::Nothing) text += std::format("{}\n\n", entry.description);
    else text += std::format("{} Gives: *{}*.\n\n", entry.description, shortName(entry.returns));
    for (const ApiParam& param : entry.params) text += std::format("- `{}` (*{}{}*): {}\n", param.name, shortName(param.type), param.optional ? ", optional" : "", param.description);
    if (!entry.params.empty()) text += "\n";
}

void addFields(std::string& text, std::string_view owner, const std::vector<FieldInfo>& fields) {
    text += "| Field | Type | At first | |\n|---|---|---|---|\n";
    for (const FieldInfo& field : fields) {
        const std::string_view description = fieldDescription(owner, field.name);
        text += std::format("| `{}` | {} | {} | {}{}{} |\n", field.name, shortName(field.type), valueText(field.value), description,
                            description.empty() || field.limits.empty() ? "" : "; ", field.limits);
    }
    text += "\n";
}

} // namespace

std::string referenceMarkdown() {
    std::string text = std::format(
        "# Script reference\n\n"
        "Everything that the engine offers to scripts. Made by the engine from its own list (API version {}).\n\n"
        "Positions and distances are in voxels, angles in degrees and times in seconds. A `?` marks values that can be left out.\n\n"
        "## Events\n\nFunctions that a script can have. The engine calls them.\n\n",
        kScriptApiVersion);
    for (std::size_t i = 0; i < kEventCount; ++i) {
        const EventInfo& event = eventInfo(Event(i));
        text += std::format("#### `{}(self{}{})`\n\n{}\n\n", event.name, event.params.empty() ? "" : ", ", parameters(event.params), event.description);
        for (const ApiParam& param : event.params) text += std::format("- `{}` (*{}*): {}\n", param.name, shortName(param.type), param.description);
        if (!event.params.empty()) text += "\n";
    }
    for (const ApiArea& area : apiAreas()) {
        text += std::format("## {}\n\n{}\n\n", area.name, area.description);
        for (const ApiEntry& entry : api())
            if (entry.area == area.name && entry.isOfObject() == (area.name == "object")) addEntry(text, entry);
        if (area.name == "graphics") addFields(text, "graphics", graphicsFields());
        if (area.name != "object") continue;
        text += "## Parts of objects\n\nWhat an object is made of, as in the inspector: `self.object.spotlight.intensity = 5`. An object without that part gives\nnothing: `if other.character then ... end`.\n\n";
        for (const ComponentInfo& component : components()) {
            text += std::format("### object.{}\n\n{}\n\n", component.name, component.description);
            if (!component.fields.empty()) addFields(text, component.name, component.fields);
            for (const ApiEntry& entry : api())
                if (entry.area == component.name && entry.isOfObject()) addEntry(text, entry);
        }
    }
    return text;
}

} // namespace vx::script
