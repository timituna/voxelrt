// What the engine needs from a script language (design v3 4.1). A new language implements these three classes and
// turns the entries of api() and components() into functions of its own; nothing else changes.
#pragma once

#include "script/api.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vx::script {

enum class Event { Start, Update, Stop, Touch, Shore, Message, Timer };
inline constexpr std::size_t kEventCount = 7;

struct EventInfo { // a function that a script may have. The first argument is always self
    std::string_view name;
    std::vector<ApiParam> params;
    std::string_view description;
};
const EventInfo& eventInfo(Event event);

struct ScriptLimits { // design v3 4.6
    double seconds = 0.1;                       // for one call; it is ended with an error
    std::size_t memory = std::size_t(256) << 20; // of all scripts together
    std::size_t values = std::size_t(64) << 20;  // given to the engine in one call; also all messages that wait for the next frame
};

// The text of a file below scripts/; nullopt: there is no such file.
using ScriptSource = std::function<std::optional<std::string>(const std::string& path)>;

// One script of one object. All functions throw ScriptError for what goes wrong in the script.
class ScriptInstance {
public:
    virtual ~ScriptInstance() = default;
    virtual void call(Event event, std::span<const ScriptValue> arguments) = 0; // `self` is added by the adapter
    virtual std::optional<PropertyValue> property(const PropertyInfo& info) = 0; // now; nullopt: it has become something else
    virtual void setProperty(const std::string& name, const PropertyValue& value) = 0;
};

// One script file.
class ScriptProgram {
public:
    virtual ~ScriptProgram() = default;
    virtual const std::vector<PropertyInfo>& properties() const = 0;
    virtual bool handles(Event event) const = 0;
    virtual std::unique_ptr<ScriptInstance> create(play::ObjectId self, std::span<const ScriptProperty> properties) = 0;
};

// The adapter. It lives as long as one play session and all of its programs and instances.
class ScriptLanguage {
public:
    virtual ~ScriptLanguage() = default;
    virtual std::unique_ptr<ScriptProgram> load(const std::string& path, const std::string& text) = 0;
};

struct LanguageInfo {
    std::string_view extension; // ".lua"
    // Without a context, scripts can only be loaded, to see which properties they have.
    std::unique_ptr<ScriptLanguage> (*start)(ApiContext* context, ScriptSource source, const ScriptLimits& limits, uint64_t seed);
};
const LanguageInfo* languageFor(std::span<const LanguageInfo> languages, std::string_view path);

// For the inspector: the properties of a script, without running the scene.
ScriptInfo inspectScript(std::span<const LanguageInfo> languages, const std::string& path, const ScriptSource& source);

} // namespace vx::script
