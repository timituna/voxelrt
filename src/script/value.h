// The values that scripts and the engine exchange (design v3 4.1). Every script language converts its own to these.
#pragma once

#include "core/script_value.h"
#include "play/play_world.h"

#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <glm/glm.hpp>

namespace vx::script {

struct ScriptValue;
using ScriptList = std::vector<ScriptValue>;
struct ScriptRecord { // several values with names
    std::vector<std::string> names; // in order
    ScriptList values;              // as many
    bool operator==(const ScriptRecord&) const;
};

struct ScriptValue {
    std::variant<std::monostate, bool, double, std::string, glm::vec2, glm::vec3, play::ObjectId, ScriptList, ScriptRecord> data;

    ScriptValue() = default;
    template <class T> requires(!std::is_same_v<std::remove_cvref_t<T>, ScriptValue>) ScriptValue(T&& value) { *this = from(std::forward<T>(value)); }
    static ScriptValue of(PropertyValue value) {
        return std::visit([](auto&& v) { return ScriptValue(std::forward<decltype(v)>(v)); }, std::move(value));
    }

    bool isNothing() const { return data.index() == 0; }
    template <class T> const T* as() const { return std::get_if<T>(&data); }
    bool operator==(const ScriptValue&) const;

private:
    template <class T> static ScriptValue from(T&& value) {
        using V = std::remove_cvref_t<T>;
        ScriptValue result;
        if constexpr (std::is_same_v<V, bool>) result.data = value;
        else if constexpr (std::is_arithmetic_v<V>) result.data = double(value);
        else if constexpr (std::is_convertible_v<T, std::string_view>) result.data = std::string(std::string_view(value));
        else result.data = std::forward<T>(value);
        return result;
    }
};
inline bool ScriptValue::operator==(const ScriptValue& other) const { return data == other.data; }
inline bool ScriptRecord::operator==(const ScriptRecord& other) const { return names == other.names && values == other.values; }

// What went wrong, in words for whoever writes the script. The adapter of a language adds where it was.
struct ScriptError : std::runtime_error {
    explicit ScriptError(const std::string& text, std::string inFile = {}, int inLine = 0) : std::runtime_error(text), file(std::move(inFile)), line(inLine) {}
    std::string file; // below scripts/; empty: not known
    int line = 0;
};

} // namespace vx::script
