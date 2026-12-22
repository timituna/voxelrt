// Internal to vx_io: JSON through visit() (design v2 8.2), so that a new field needs no code here.
#pragma once

#include "core/attributes.h"
#include "core/uuid.h"

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <type_traits>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

namespace vx::io {

using Json = nlohmann::ordered_json; // keeps the field order of visit(), so files read well and diff well

// Writes every visited field into an object.
class JsonWriter {
public:
    explicit JsonWriter(Json& object) : object_(object) {}

    template <class T, class... Attribute> void operator()(const char* name, T& value, Attribute... attribute) {
        object_[name] = toJson(value, attribute...);
    }

private:
    template <class T> static Json toJson(const T& v) { return v; } // bool, numbers, std::string
    static Json toJson(const glm::vec3& v) { return Json::array({v.x, v.y, v.z}); }
    static Json toJson(const glm::quat& q) { return Json::array({q.x, q.y, q.z, q.w}); }
    static Json toJson(const Uuid& id) { return id.isNull() ? Json(nullptr) : Json(toString(id)); }
    template <class T> static Json toJson(const T& v, Range) { return toJson(v); }
    template <class T> static Json toJson(const T& v, Color) { return toJson(v); }
    template <class T> static Json toJson(const T& v, Angle) { return toJson(v); }
    template <class T> static Json toJson(const T& v, EntityRef) { return toJson(v); }
    template <class T> static Json toJson(const T& v, AssetRef) { return toJson(v); }
    template <class E> static Json toJson(const E& v, Choices c) { return c.names[static_cast<std::size_t>(v)]; }

    Json& object_;
};

// Reads every visited field. A missing field keeps its default; one with the wrong type or an impossible
// value does too, and is reported through problem(). Ranges are checked by whoever uses the values.
class JsonReader {
public:
    explicit JsonReader(const Json& object) : object_(object) {
        if (!object.is_object()) throw std::runtime_error("expected an object");
    }

    template <class T, class... Attribute> void operator()(const char* name, T& value, Attribute... attribute) {
        const auto it = object_.find(name);
        if (it == object_.end()) return;
        T read = value;
        if (fromJson(*it, read, attribute...)) value = read;
        else if (problem_.empty()) problem_ = std::string("invalid value for ") + name;
    }
    const std::string& problem() const { return problem_; }

private:
    static bool fromJson(const Json& j, bool& v) {
        if (!j.is_boolean()) return false;
        v = j.get<bool>();
        return true;
    }
    static bool fromJson(const Json& j, float& v) {
        if (!j.is_number()) return false;
        v = j.get<float>();
        return std::isfinite(v);
    }
    static bool fromJson(const Json& j, uint32_t& v) {
        if (!j.is_number_integer() || j.get<double>() < 0.0 || j.get<double>() > 4294967295.0) return false;
        v = j.get<uint32_t>();
        return true;
    }
    static bool fromJson(const Json& j, std::string& v) {
        if (!j.is_string()) return false;
        v = j.get<std::string>();
        return true;
    }
    static bool fromJson(const Json& j, Uuid& v) {
        if (j.is_null()) {
            v = {};
            return true;
        }
        const std::optional<Uuid> id = j.is_string() ? parseUuid(j.get_ref<const std::string&>()) : std::nullopt;
        if (id) v = *id;
        return id.has_value();
    }
    template <int N> static bool numbers(const Json& j, float (&out)[N]) {
        if (!j.is_array() || j.size() != N) return false;
        for (int i = 0; i < N; ++i)
            if (!fromJson(j[static_cast<std::size_t>(i)], out[i])) return false;
        return true;
    }
    static bool fromJson(const Json& j, glm::vec3& v) {
        float f[3];
        if (!numbers(j, f)) return false;
        v = {f[0], f[1], f[2]};
        return true;
    }
    static bool fromJson(const Json& j, glm::quat& q) {
        float f[4];
        if (!numbers(j, f)) return false;
        q = glm::quat(f[3], f[0], f[1], f[2]);
        return true;
    }
    template <class T> static bool fromJson(const Json& j, T& v, Range) { return fromJson(j, v); }
    template <class T> static bool fromJson(const Json& j, T& v, Color) { return fromJson(j, v); }
    template <class T> static bool fromJson(const Json& j, T& v, Angle) { return fromJson(j, v); }
    template <class T> static bool fromJson(const Json& j, T& v, EntityRef) { return fromJson(j, v); }
    template <class T> static bool fromJson(const Json& j, T& v, AssetRef) { return fromJson(j, v); }
    template <class E> static bool fromJson(const Json& j, E& v, Choices c) {
        const auto it = std::find_if(c.names.begin(), c.names.end(), [&](const char* name) { return j == name; });
        if (it == c.names.end()) return false;
        v = static_cast<E>(it - c.names.begin());
        return true;
    }

    const Json& object_;
    std::string problem_;
};

template <class T> Json writeFields(T value) { // by value: visit() takes a mutable reference
    Json object = Json::object();
    JsonWriter writer(object);
    visit(value, writer);
    return object;
}

} // namespace vx::io
