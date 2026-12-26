#include "script/fields.h"

#include "core/settings_info.h"

#include "core/reflect.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <map>

namespace vx::script {
namespace {

std::string scriptName(std::string_view field) { // "fovY" -> "fov_y"
    std::string name;
    for (const char c : field) {
        if (std::isupper(static_cast<unsigned char>(c))) name += '_';
        name += char(std::tolower(static_cast<unsigned char>(c)));
    }
    return name;
}

bool isNamed(std::string_view field, std::string_view name) { // scriptName(field) == name, without making a text
    std::size_t at = 0;
    for (const char c : field) {
        if (std::isupper(static_cast<unsigned char>(c)) && (at >= name.size() || name[at++] != '_')) return false;
        if (at >= name.size() || name[at++] != std::tolower(static_cast<unsigned char>(c))) return false;
    }
    return at == name.size();
}

std::string lowerCase(std::string_view text) {
    std::string lower(text);
    for (char& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
    return lower;
}

ScriptError wrongType(std::string_view name, ApiType wanted, const ScriptValue& value) {
    return ScriptError(std::format("{} must be {}, not {}", name, typeName(wanted), typeName(typeOf(value))));
}
double numberFrom(std::string_view name, const ScriptValue& value, double min, double max) {
    const double* number = value.as<double>();
    if (!number) throw wrongType(name, ApiType::Number, value);
    if (!(*number >= min && *number <= max)) throw ScriptError(std::format("{} must be between {:.6g} and {:.6g}, not {:.6g}", name, min, max, *number));
    return *number;
}
glm::vec3 vectorFrom(std::string_view name, const ScriptValue& value) {
    const glm::vec3* v = value.as<glm::vec3>();
    if (!v) throw wrongType(name, ApiType::Vec3, value);
    if (!std::isfinite(v->x) || !std::isfinite(v->y) || !std::isfinite(v->z)) throw ScriptError(std::format("{} must be finite", name));
    return *v;
}

} // namespace

MaterialNumber materialFrom(const World& world, std::string_view what, const ScriptValue& value) {
    if (!value.as<std::string>()) throw wrongType(what, ApiType::Text, value);
    const std::string& name = *value.as<std::string>();
    const Uuid id = world.materialNamed(name);
    if (id.isNull()) throw ScriptError(std::format("{} must be a name in the Materials panel, and there is no \"{}\"", what, name));
    return world.materialNumber(id);
}

namespace {

// One conversion in each direction for every kind of field.
struct Converter {
    static ScriptValue get(bool v) { return v; }
    static ScriptValue get(uint32_t v, Range = {}) { return v; }
    static ScriptValue get(int32_t v, Range = {}) { return v; }
    static ScriptValue get(uint32_t v, OneOf) { return v; }
    static ScriptValue get(float v, Range = {}) { return v; }
    static ScriptValue get(float v, Angle) { return double(std::round(glm::degrees(v) * 1e4f)) / 1e4; } // 30, not 30.000002
    static ScriptValue get(const std::string& v) { return v; }
    static ScriptValue get(const glm::vec3& v) { return v; }
    static ScriptValue get(const glm::vec3& v, Color) { return v; }
    static ScriptValue get(const Uuid& v, ObjectRef) { return v.isNull() ? ScriptValue() : ScriptValue(v); }
    template <class E> static ScriptValue get(E v, Choices choices) { return lowerCase(choices.names[std::size_t(v)]); }

    static void set(std::string_view name, bool& v, const ScriptValue& value) {
        if (!value.as<bool>()) throw wrongType(name, ApiType::YesNo, value);
        v = *value.as<bool>();
    }
    template <class Int> requires(std::is_integral_v<Int> && !std::is_same_v<Int, bool>)
    static void set(std::string_view name, Int& v, const ScriptValue& value, Range range = {0.0f, 1e6f}) {
        const double number = numberFrom(name, value, range.min, range.max);
        if (number != std::floor(number)) throw ScriptError(std::format("{} must be a whole number", name));
        v = Int(number);
    }
    static void set(std::string_view name, uint32_t& v, const ScriptValue& value, OneOf choices) {
        if (!value.as<double>()) throw wrongType(name, ApiType::Number, value);
        for (const uint32_t choice : choices.values)
            if (*value.as<double>() == double(choice)) return void(v = choice);
        throw ScriptError(std::format("{} must be {}, not {:.6g}", name, limits(choices), *value.as<double>()));
    }
    static void set(std::string_view name, float& v, const ScriptValue& value, Range range = {-1e9f, 1e9f}) {
        v = std::clamp(float(numberFrom(name, value, range.min, range.max)), range.min, range.max);
    }
    static void set(std::string_view name, float& v, const ScriptValue& value, Angle range) {
        const double min = std::round(glm::degrees(double(range.min)) * 100.0) / 100.0, max = std::round(glm::degrees(double(range.max)) * 100.0) / 100.0;
        v = std::clamp(glm::radians(float(numberFrom(name, value, min, max))), range.min, range.max);
    }
    static void set(std::string_view name, std::string& v, const ScriptValue& value) {
        if (!value.as<std::string>()) throw wrongType(name, ApiType::Text, value);
        v = *value.as<std::string>();
    }
    static void set(std::string_view name, glm::vec3& v, const ScriptValue& value) { v = vectorFrom(name, value); }
    static void set(std::string_view name, glm::vec3& v, const ScriptValue& value, Color) {
        const glm::vec3 color = vectorFrom(name, value);
        if (color.x < 0.0f || color.y < 0.0f || color.z < 0.0f) throw ScriptError(std::format("{} must not be negative", name));
        v = color;
    }
    static void set(std::string_view name, Uuid& v, const ScriptValue& value, ObjectRef) {
        if (!value.isNothing() && !value.as<play::ObjectId>()) throw wrongType(name, ApiType::Object, value);
        v = value.isNothing() ? Uuid{} : *value.as<play::ObjectId>();
    }
    template <class E> static void set(std::string_view name, E& v, const ScriptValue& value, Choices choices) {
        std::string all;
        for (std::size_t i = 0; i < choices.names.size(); ++i) {
            const std::string choice = lowerCase(choices.names[i]);
            if (value.as<std::string>() && *value.as<std::string>() == choice) return void(v = E(i));
            all += std::format("{}\"{}\"", i == 0 ? "" : i + 1 == choices.names.size() ? " or " : ", ", choice);
        }
        throw ScriptError(std::format("{} must be {}", name, all));
    }

    static std::string limits() { return {}; }
    static std::string limits(Range range) { return std::format("{:.6g} to {:.6g}", range.min, range.max); }
    static std::string limits(Angle range) { return std::format("{:.4g} to {:.4g} degrees", glm::degrees(range.min), glm::degrees(range.max)); }
    static std::string limits(OneOf choices) {
        std::string all;
        for (std::size_t i = 0; i < choices.values.size(); ++i)
            all += std::format("{}{}", i == 0 ? "" : i + 1 == choices.values.size() ? " or " : ", ", choices.values[i]);
        return all;
    }
    static std::string limits(Color) { return "red, green and blue, 0 to 1 each"; }
    static std::string limits(ObjectRef) { return {}; }
    static std::string limits(Choices choices) {
        std::string all;
        for (const char* const name : choices.names) all += std::format("{}\"{}\"", all.empty() ? "" : ", ", lowerCase(name));
        return all;
    }
};

struct Lister {
    std::vector<FieldInfo> fields;
    template <class T, class... A> void operator()(const char* name, T& field, A... attribute) {
        FieldInfo info{scriptName(name), ApiType::Any, Converter::limits(attribute...), Converter::get(field, attribute...)};
        info.type = info.value.isNothing() ? ApiType::Object : typeOf(info.value);
        fields.push_back(std::move(info));
    }
    void operator()(const char*, std::vector<ScriptUse>&) {}
    void operator()(const char*, Uuid&, AssetRef) {}
    void operator()(const char*, Uuid&, ImageRef) {}
    void operator()(const char* name, Uuid&, MaterialRef) { fields.push_back({scriptName(name), ApiType::Text, "a name in the Materials panel", "Default"}); }
    void operator()(const char*, glm::quat&) {}
};
struct Reader {
    std::string_view name;
    std::optional<ScriptValue> value;
    const World* world = nullptr; // for fields that name something in it
    void operator()(const char* field, Uuid& v, MaterialRef) {
        if (value || !isNamed(field, name)) return;
        const auto& materials = world->assets().materials;
        value = materials.info(materials.find(world->materialId(world->materialNumber(v))))->name;
    }
    template <class T, class... A> void operator()(const char* field, T& v, A... attribute) {
        if constexpr (requires { Converter::get(v, attribute...); })
            if (!value && isNamed(field, name)) value = Converter::get(v, attribute...);
    }
};
struct Writer {
    std::string_view name;
    const ScriptValue& value;
    const World* world = nullptr;
    bool found = false;
    void operator()(const char* field, Uuid& v, MaterialRef) {
        if (found || !isNamed(field, name)) return;
        found = true;
        v = world->materialId(materialFrom(*world, name, value));
    }
    template <class T, class... A> void operator()(const char* field, T& v, A... attribute) {
        if constexpr (requires { Converter::set(name, v, value, attribute...); }) {
            if (found || !isNamed(field, name)) return;
            found = true;
            Converter::set(name, v, value, attribute...);
        }
    }
};

[[noreturn]] void unknownField(std::string_view where, std::string_view field, const std::vector<FieldInfo>& fields) {
    std::string all;
    for (const FieldInfo& info : fields) all += (all.empty() ? "" : ", ") + info.name;
    throw ScriptError(std::format("{} has no \"{}\". It has: {}", where, field, all));
}

struct Known {
    std::size_t type;
    std::string_view name, description;
};
constexpr Known kKnown[] = {
    {componentIndex<Camera>(), "camera", "On cameras."},
    {componentIndex<CameraEffects>(), "cameraeffects", "On cameras: what an eye or a lens adds to the picture. The graphics settings can turn it off."},
    {componentIndex<SunLight>(), "sunlight", "On the sun. It shines along the direction in which the object looks."},
    {componentIndex<PointLight>(), "pointlight", "On lights that shine in all directions."},
    {componentIndex<SpotLight>(), "spotlight", "On lights that shine as a cone, in the direction in which the object looks."},
    {componentIndex<Environment>(), "environment", "The sky, on the scene settings."},
    {componentIndex<Collision>(), "collision", "Whether characters collide with a group."},
    {componentIndex<Character>(), "character", "On groups that walk around. The engine handles gravity, walls, steps and moving platforms."},
    {componentIndex<FollowCamera>(), "followcamera", "On cameras that stay with an object. The action \"look\" turns them while they are the active camera."},
    {componentIndex<Water>(), "water", "On water. Every setting can change while the scene runs, for example to begin a storm."},
    {componentIndex<ParticleEmitter>(), "particles", "On whatever makes particles: small coloured cubes for smoke, sparks or spray. At most 16384 of them exist at once."},
};

} // namespace

const std::vector<ComponentInfo>& components() {
    static const std::vector<ComponentInfo> kAll = [] {
        std::vector<ComponentInfo> all;
        for (const Known& known : kKnown) {
            Lister lister;
            AnyComponent component = Name{};
            forEachComponentType([&]<class T>(std::type_identity<T>) {
                if (componentIndex<T>() == known.type) component = T{};
            });
            std::visit([&](auto& value) { visit(value, lister); }, component);
            all.push_back({known.name, known.type, known.description, std::move(lister.fields)});
        }
        return all;
    }();
    return kAll;
}

const ComponentInfo* findComponent(std::string_view name) {
    for (const ComponentInfo& component : components())
        if (component.name == name) return &component;
    return nullptr;
}

ScriptValue readField(const World& world, Entity entity, const ComponentInfo& component, std::string_view field) {
    const entt::registry& registry = world.registry();
    Reader reader{field, {}, &world};
    bool exists = false;
    forEachComponentType([&]<class T>(std::type_identity<T>) {
        if constexpr (!std::is_empty_v<T>) {
            if (componentIndex<T>() != component.type) return;
            const T* value = registry.try_get<T>(entity);
            exists = value != nullptr;
            if (value) visit(const_cast<T&>(*value), reader); // the reader changes nothing
        }
    });
    if (!exists) throw ScriptError(std::format("\"{}\" has no {}", nameOf(registry, entity), component.name));
    if (!reader.value) unknownField(component.name, field, component.fields);
    return *std::move(reader.value);
}

void writeField(World& world, Entity entity, const ComponentInfo& component, std::string_view field, const ScriptValue& value) {
    entt::registry& registry = world.registryForSystems();
    Writer writer{field, value, &world};
    bool exists = false;
    forEachComponentType([&]<class T>(std::type_identity<T>) {
        if constexpr (!std::is_empty_v<T>) {
            if (componentIndex<T>() != component.type) return;
            const T* now = registry.try_get<T>(entity);
            exists = now != nullptr;
            if (!now) return;
            T next = *now;
            visit(next, writer);
            if (writer.found) registry.replace<T>(entity, std::move(next));
        }
    });
    if (!exists) throw ScriptError(std::format("\"{}\" has no {}", nameOf(registry, entity), component.name));
    if (!writer.found) unknownField(component.name, field, component.fields);
}

std::vector<FieldInfo> graphicsFields() {
    Lister lister;
    RenderSettings defaults;
    visit(defaults, lister);
    return std::move(lister.fields);
}

ScriptValue readGraphics(const RenderSettings& settings, std::string_view field) {
    Reader reader{field, {}, nullptr};
    RenderSettings copy = settings;
    visit(copy, reader);
    if (!reader.value) unknownField("graphics", field, graphicsFields());
    return *std::move(reader.value);
}

void writeGraphics(RenderSettings& settings, std::string_view field, const ScriptValue& value) {
    Writer writer{field, value, nullptr};
    RenderSettings next = settings;
    visit(next, writer);
    if (!writer.found) unknownField("graphics", field, graphicsFields());
    settings = next;
}

std::string_view fieldDescription(std::string_view component, std::string_view field) {
    using Texts = std::map<std::string_view, std::string_view>;
    static const std::map<std::string_view, Texts> kTexts{
        {"camera", {{"fov_y", "how much it sees from top to bottom"}, {"max_distance", "how far it sees, in voxels"}}},
        {"sunlight", {{"color", ""}, {"intensity", "how bright it is"}, {"size", "how large it looks in the sky, in degrees; the larger, the softer the shadows"}}},
        {"pointlight", {{"color", ""}, {"intensity", "how bright it is"}, {"range", "how far it reaches, in voxels"},
                        {"important", "used before all others when there are more lights than the graphics settings allow"},
                        {"size", "its radius, in voxels; the larger, the softer its shadows"},
                        {"falloff", "whether its light ends at the range, or gets weaker as real light does"}}},
        {"spotlight", {{"color", ""}, {"intensity", "how bright it is"}, {"range", "how far it reaches, in voxels"},
                       {"inner_angle", "from the middle up to this angle the light is even"},
                       {"outer_angle", "from this angle on there is no light"},
                       {"important", "used before all others when there are more lights than the graphics settings allow"},
                       {"size", "its radius, in voxels; the larger, the softer its shadows"},
                       {"falloff", "whether its light ends at the range, or gets weaker as real light does"}}},
        {"cameraeffects", {{"exposure", "how many times brighter the picture is"}, {"automatic_exposure", "whether it follows the light, as an eye does"},
                           {"exposure_speed", "of the automatic one"}, {"lowest_exposure", "of the automatic one"}, {"highest_exposure", "of the automatic one, so that a night stays dark"},
                           {"glow", "how much light spreads around what is bright"}, {"glow_size", "how far it spreads"},
                           {"blur", "of what is nearer or farther than the focus"}, {"focus_distance", "in voxels; 0: the middle of the picture is sharp"}}},
        {"environment", {{"sky", "simple: two colours; image: a picture or stars; realistic: from the time of day"}, {"sky_top", "colour of the simple sky"}, {"sky_bottom", "its colour at the horizon"}, {"ambient", "light that comes from everywhere"},
                         {"visibility", "how far one can see through the haze, in voxels; 0: there is none"}, {"haze_color", "colour of haze and fog"},
                         {"glare", "how much brighter haze is towards a light"}, {"fog_strength", "of fog near the ground; 0: there is none"}, {"fog_height", "how high it reaches, in the world"},
                         {"sky_brightness", "of the picture or the stars"}, {"sky_rotation", "of the picture or the stars, around the vertical axis"},
                         {"time_of_day", "of the realistic sky, in hours. After 24 comes 0: use time % 24"},
                         {"sun_height", "how high the sun of the realistic sky is at noon"}, {"north", "where that is, clockwise from -z"},
                         {"air", "of the realistic sky; 0: clear, 1: full of dust"}}},
        {"collision", {{"solid", "characters collide with it"}}},
        {"character", {{"width", "of the box that bumps into things, in voxels"}, {"height", "of that box"}, {"jump_height", "in voxels"},
                       {"step_height", "it walks up steps that are not higher, in voxels"}}},
        {"followcamera", {{"target", "what it follows; nothing: the camera stays where it is"}, {"distance", "in voxels; 0: through its eyes"}, {"height", "of the point it looks at, above the feet of the target"},
                          {"turn_speed", "per second at a normal movement of the mouse"}, {"lowest_angle", "how far it can look down"}, {"highest_angle", "how far it can look up"}}},
        {"water", {{"width", "along x, in voxels"}, {"length", "along z, in voxels"}, {"depth", "from the surface at rest down, in voxels"}, {"material", "what it looks like"},
                   {"wave1_height", "of the first wave, from its lowest to its highest point, in voxels; 0: there is none"}, {"wave1_length", "from one to the next, in voxels"},
                   {"wave1_speed", "in voxels per second"}, {"wave1_direction", "where it goes, seen from above: 0 is towards -z, 90 towards +x"},
                   {"wave2_height", "of the second wave"}, {"wave2_length", "likewise"}, {"wave2_speed", "likewise"}, {"wave2_direction", "likewise"},
                   {"wave3_height", "of the third wave"}, {"wave3_length", "likewise"}, {"wave3_speed", "likewise"}, {"wave3_direction", "likewise"},
                   {"wave4_height", "of the fourth wave"}, {"wave4_length", "likewise"}, {"wave4_speed", "likewise"}, {"wave4_direction", "likewise"},
                   {"ripple_strength", "of small waves that only bend and mirror light; 0: there are none"}, {"ripple_size", "from one of the largest to the next, in voxels"},
                   {"ripple_speed", "1: as fast as real water"}}},
        {"particles", {{"source", "where they begin: at the object, in a box around it, or where waves of some water meet the land"},
                       {"box_size", "of the box, in voxels"}, {"water", "whose shore it is; nothing: that of all water"}, {"emitting", "whether new ones appear; the others live on"},
                       {"rate", "how many per second; from the shore, how many for each contact of a wave"}, {"burst", "how many appear at once when it begins"},
                       {"lifetime", "in seconds"}, {"size", "of the cubes, in voxels"}, {"speed", "at the beginning, in voxels per second. From the shore, the speed of the rising water is added"},
                       {"direction", "in which they fly, as the object sees it"}, {"spread", "how far they stray from that direction"},
                       {"gravity", "1: they fall like everything else, 0: not at all, -1: upwards"}, {"start_color", "when they appear"}, {"end_color", "at the end of their life"},
                       {"contact", "what happens at voxels. What disappears also does so when it falls into water"}}},
    };
    if (component == "graphics") { // the same words as in the Settings panel
        for (const SettingInfo& info : settingInfos())
            if (isNamed(info.field, field)) return info.help;
        return {};
    }
    const auto texts = kTexts.find(component);
    if (texts == kTexts.end()) return {};
    const auto text = texts->second.find(field);
    return text == texts->second.end() ? std::string_view{} : text->second;
}

} // namespace vx::script
