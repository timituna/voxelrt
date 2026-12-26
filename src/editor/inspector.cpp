// The selected entity's components, drawn generically from their visit() field lists (design 5.5).
// A new component type needs no change here.
#include "core/reflect.h"
#include "core/sky.h"
#include "core/systems.h"
#include "editor/field_editor.h"
#include "editor/panels.h"
#include "editor/widgets.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <map>
#include <string>

namespace vx::editor {
namespace {

std::string lowerFirst(std::string text) {
    if (!text.empty()) text[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(text[0])));
    return text;
}

// Things the component's fields cannot say.
void drawNotes(const PanelContext& c, Entity entity, std::size_t type) {
    const entt::registry& registry = c.world.registry();
    if (type == componentIndex<SunLight>()) {
        const Entity sun = renderedSun(c.world);
        if (sun != entity && sun != entt::null && !registry.any_of<Disabled, Hidden>(entity))
            warningText(std::format("Not used: a scene has one sun, and \"{}\" comes first. Hide that one to see this.", nameOf(registry, sun)).c_str());
    }
    const bool needsPose = type == componentIndex<Camera>() || type == componentIndex<SunLight>() || type == componentIndex<PointLight>() ||
                           type == componentIndex<SpotLight>() || type == componentIndex<Water>() || type == componentIndex<ParticleEmitter>();
    if (needsPose && !registry.all_of<Transform>(entity)) warningText("Has no effect without a Transform.");
    if (type == componentIndex<Character>()) ImGui::TextDisabled("The box in the image is what bumps into things.\nA script makes it walk.");
    if (const FollowCamera* follow = registry.try_get<FollowCamera>(entity); follow && type == componentIndex<FollowCamera>() && follow->target.isNull())
        warningText("Without a target the camera stays where it is.");
}


// What a group contains is changed in the image, not here.
void groupContents(const PanelContext& c, Uuid id, const GroupRef& ref) {
    const GroupDefinition* group = c.world.assets().groups.get(ref.definition);
    if (!group) return warningText("The file with the contents of this group is missing or damaged, so it is not shown.");
    drawVoxelInfo(c, group->voxels);
    if (c.isPlaying()) return;
    if (const std::size_t inside = group->children.size(); inside > 0) ImGui::Text("%zu %s inside", inside, inside == 1 ? "entry" : "entries");
    else if (group->voxels.chunks.empty()) ImGui::TextDisabled("Empty. Open it and draw something.");

    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (ImGui::Button("Open", {half, 0})) openGroup(c, id);
    ImGui::SetItemTooltip("Then new voxels belong to it, and what is inside can be selected and changed.\nThe same as a double-click in the image.");
    ImGui::SameLine();
    if (ImGui::Button("Ungroup", {half, 0})) ungroupSelected(c);
    ImGui::SetItemTooltip("Ctrl+Shift+G: what is in it moves one level up");
    if (isShared(c.world, id)) {
        const std::size_t copies = linkedCopies(c.world, ref.definition);
        warningText(copies > 1 ? std::format("{} linked copies: a change inside one of them changes all.", copies).c_str()
                               : "A group in it has linked copies elsewhere.");
        if (ImGui::Button("Make independent", {-FLT_MIN, 0})) makeSelectedIndependent(c);
        ImGui::SetItemTooltip("Gives this copy contents of its own");
    }
    bool saved = group->savedAsBlueprint;
    if (ImGui::Checkbox("Keep as a blueprint", &saved)) c.act(saved ? "Save blueprint" : "Remove blueprint", {SaveBlueprint{ref.definition, saved}});
    helpTooltip("Then it stays in the Blueprints panel, even when no copy of it is left in the scene.");
}

// Voxels do not rotate and stand on the grid of the world, so the Transform of a group is three whole
// numbers (ADR-0034).
void groupPosition(const PanelContext& c, Entity entity, Uuid id, Transform& transform, FieldEditor& fields) {
    rowLabel("Position");
    glm::ivec3 position(glm::round(transform.position));
    const glm::ivec3 before = position;
    if (!ImGui::DragInt3("##position", &position.x, 0.1f)) return;
    if (parentOf(c.world, entity) != entt::null) helpTooltip("In the group around it");
    const std::optional<CellBox> box = boundsOf(c.world, id);
    transform.position = glm::vec3(before + (box ? movementWithinWorld(*box, position - before) : position - before));
    fields.changed = true;
}

constexpr const char* kSunFollowsTime = "Follows from the time of day in the scene settings,\nbecause the sky is realistic.";
const Environment* realisticSky(const World& world) { // null: the scene has another kind
    for (const auto [entity, environment] : world.registry().view<const Environment>(entt::exclude<Hidden>).each())
        if (environment.sky == SkyKind::Realistic) return &environment;
    return nullptr;
}

// The sun only has a direction (its position would change nothing).
void sunDirection(const PanelContext& c, Entity entity, Uuid id, Transform& transform, FieldEditor& fields) {
    const WorldTransform* pose = c.world.registry().try_get<WorldTransform>(entity);
    if (!pose) return;
    const glm::vec3 towards = glm::normalize(glm::vec3(pose->worldFromLocal[2]));
    if (const Environment* const environment = realisticSky(c.world); environment && entity == renderedSun(c.world)) {
        SunAngles angles = sunAngles(sunOf(*environment).towards);
        ImGui::BeginDisabled();
        rowLabel("Direction");
        ImGui::DragFloat("##direction", &angles.direction, 0.5f, 0.0f, 360.0f, "%.1f°");
        rowLabel("Height");
        ImGui::DragFloat("##height", &angles.height, 0.5f, -90.0f, 90.0f, "%.1f°");
        ImGui::EndDisabled();
        ImGui::TextDisabled("%s", kSunFollowsTime);
        return;
    }
    SunCache& sun = c.state.sun;
    if (sun.entity != id || glm::dot(towardsSun(sun.angles), towards) < 0.999999f) sun = {id, sunAngles(towards)};
    rowLabel("Direction");
    bool edited = ImGui::DragFloat("##direction", &sun.angles.direction, 0.5f, 0.0f, 360.0f, "%.1f°", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_WrapAround);
    helpTooltip("Where the sun stands, seen from above: 0° is towards -z, 90° towards +x.");
    rowLabel("Height");
    edited |= ImGui::SliderFloat("##height", &sun.angles.height, -90.0f, 90.0f, "%.1f°", ImGuiSliderFlags_AlwaysClamp);
    helpTooltip("Above the horizon: 0° is sunset, 90° is straight overhead.");
    ImGui::TextDisabled("Or turn the rings in the image.");
    if (!edited) return;
    transform.rotation = sunRotation(sun.angles); // groups do not turn what is in them
    fields.changed = true;
}

// Water stands on whole voxels, too.
void waterPosition(Transform& transform, FieldEditor& fields) {
    rowLabel("Position");
    glm::ivec3 position(glm::round(transform.position));
    const bool changed = ImGui::DragInt3("##position", &position.x, 0.1f, kWorldLo.x, kWorldHi.x);
    ImGui::SetItemTooltip("The middle of the surface when it is calm");
    if (!changed) return;
    transform.position = glm::vec3(glm::clamp(position, kWorldLo, kWorldHi));
    fields.changed = true;
}

bool chooseMaterial(const PanelContext& c, const char* label, Uuid& value) {
    rowLabel(label);
    const auto& materials = c.world.assets().materials;
    const AssetInfo* const current = materials.info(materials.find(c.world.materialId(c.world.materialNumber(value))));
    if (!ImGui::BeginCombo("##material", current->name.c_str())) return false;
    bool changed = false;
    materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo& info, const MaterialAsset&) {
        ImGui::PushID(int(info.number));
        if (ImGui::Selectable(info.name.c_str(), &info == current) && info.id != value) {
            value = info.id;
            changed = true;
        }
        ImGui::PopID();
    });
    ImGui::EndCombo();
    return changed;
}

void drawWater(const PanelContext& c, Water& water, FieldEditor& fields) {
    static const std::map<std::string, std::string, std::less<>> kHelp{
        {"width", "Along X, in voxels"}, {"length", "Along Z, in voxels"}, {"depth", "Down from the calm surface, in voxels"},
        {"height", "From the lowest to the highest point, in voxels. 0: this wave does not exist"}};
    static const std::map<std::string, std::string, std::less<>> kWaveHelp{
        {"height", kHelp.at("height")}, {"length", "From one crest to the next, in voxels"}, {"speed", "In voxels per second"},
        {"direction", "Where it goes, seen from above: 0° is towards -z, 90° towards +x"}};
    fields.help = &kHelp;
    fields("width", water.width, Range{1.0f, 2048.0f});
    fields("length", water.length, Range{1.0f, 2048.0f});
    fields("depth", water.depth, Range{1.0f, 1024.0f});
    fields.changed |= chooseMaterial(c, "Material", water.material);
    fields.help = &kWaveHelp;
    for (std::size_t i = 0; i < kWaves; ++i) {
        ImGui::PushID(int(i));
        ImGui::SeparatorText(std::format("Wave {}", i + 1).c_str());
        visit(water.waves[i], fields);
        ImGui::PopID();
    }
    static const std::map<std::string, std::string, std::less<>> kRippleHelp{
        {"strength", "How steep they are. They bend and mirror light, and the surface stays blocky. Only seen with \"Ripples\" in the graphics settings"},
        {"size", "From one of the largest to the next, in voxels"}, {"speed", "1: as fast as real water"}};
    fields.help = &kRippleHelp;
    ImGui::PushID("ripples");
    ImGui::SeparatorText("Ripples");
    fields("strength", water.rippleStrength, Range{0.0f, 1.0f});
    fields("size", water.rippleSize, Range{4.0f, 64.0f});
    fields("speed", water.rippleSpeed, Range{0.0f, 10.0f});
    ImGui::PopID();
    fields.help = nullptr;
    if (c.isPlaying()) return;
    ImGui::Separator();
    ImGui::Checkbox("Preview waves", &c.state.previewWaves);
    ImGui::SetItemTooltip("Lets the waves of all waters move while you edit. Otherwise they stand still.");
}

// Only what the chosen kind of sky needs.
void drawEnvironment(const PanelContext& c, Environment& environment, FieldEditor& fields) {
    static const std::map<std::string, std::string, std::less<>> kHelp{
        {"sky", "Simple: two colours. Image: a picture all around, or stars. Realistic: its colours and the sun follow from the time of day"},
        {"ambient", "Light from everywhere, in the same colours as the sky. Path traced pictures do not need it"},
        {"skyBrightness", "0: it is black"}, {"skyRotation", "Around the vertical axis"},
        {"timeOfDay", "In hours. The sun rises at 6 and sets at 18"}, {"sunHeight", "How high the sun is at noon"},
        {"north", "Seen from above: 0° is towards -z, 90° towards +x. The sun rises in the east"}, {"air", "0: clear. 1: full of dust, for hazy days and red evenings"},
        {"visibility", "How far one can see, in voxels. 0: the air is clear. Beams of light can only be seen in haze"},
        {"hazeColor", "White is what it gets from the sky and the lights"}, {"glare", "How much brighter haze is when one looks towards a light"},
        {"fogStrength", "Of fog near the ground. 0: there is none"}, {"fogHeight", "Up to there, in the world"}};
    fields.help = &kHelp;
    const auto image = [&](const char* label, const char* help) {
        rowLabel(label);
        fields.changed |= chooseImage(c, "skyImage", environment.skyImage, "Stars", {c.state.image.path, {}, {}});
        helpTooltip(help);
        fields("skyBrightness", environment.skyBrightness, Range{0.0f, 100.0f});
        fields("skyRotation", environment.skyRotation, Angle{-3.141593f, 3.141593f});
    };
    ImGui::SeparatorText("Sky");
    fields("sky", environment.sky, Choices{kSkyKindNames});
    if (environment.sky == SkyKind::Simple) {
        fields("skyTop", environment.skyTop, Color{});
        fields("skyBottom", environment.skyBottom, Color{});
    } else if (environment.sky == SkyKind::Image) {
        image("Image", "A picture of everything around, twice as wide as high. It also lights the scene");
    } else {
        fields("timeOfDay", environment.timeOfDay, Range{0.0f, 24.0f});
        fields("sunHeight", environment.sunHeight, Angle{0.0f, 1.570797f});
        fields("north", environment.north, Angle{-3.141593f, 3.141593f});
        fields("air", environment.air, Range{0.0f, 1.0f});
        if (renderedSun(c.world) == entt::null) warningText("It is dark without a sun. Add one with Add > Sun light.");
        ImGui::SeparatorText("Night");
        image("Image", "It appears after sunset");
    }
    fields("ambient", environment.ambient, Range{0.0f, 10.0f});
    ImGui::SeparatorText("Haze");
    fields("visibility", environment.visibility, Range{0.0f, 100000.0f});
    fields("hazeColor", environment.hazeColor, Color{});
    fields("glare", environment.glare, Range{0.0f, 1.0f});
    fields("fogStrength", environment.fogStrength, Range{0.0f, 1.0f});
    fields("fogHeight", environment.fogHeight, Range{-10000.0f, 10000.0f});
    fields.help = nullptr;
}

void drawEffects(const PanelContext& c, CameraEffects& effects, FieldEditor& fields) {
    static const std::map<std::string, std::string, std::less<>> kHelp{
        {"exposure", "How many times brighter the picture is"},
        {"automaticExposure", "The picture gets brighter in the dark and darker in bright light, as if an eye got used to it"},
        {"exposureSpeed", "How fast it does that"}, {"lowestExposure", "It does not get darker than that"}, {"highestExposure", "It does not get brighter than that, so that a night stays dark"},
        {"glow", "Light spreads around what is very bright"}, {"glowSize", "How far it spreads"},
        {"blur", "What is nearer or farther than the focus gets blurred, as in a photograph"}, {"focusDistance", "How many voxels away things are sharp. 0: whatever is in the middle of the picture"}};
    static const std::string kNotAutomatic = "Only if the exposure is automatic", kNoGlow = "Needs glow", kNoBlur = "Needs blur";
    FieldEditor::Unavailable unavailable;
    if (!effects.automaticExposure) unavailable = {{"exposureSpeed", kNotAutomatic}, {"lowestExposure", kNotAutomatic}, {"highestExposure", kNotAutomatic}};
    if (effects.glow == 0.0f) unavailable["glowSize"] = kNoGlow;
    if (effects.blur == 0.0f) unavailable["focusDistance"] = kNoBlur;
    fields.help = &kHelp;
    fields.unavailable = &unavailable;
    visit(effects, fields);
    fields.unavailable = nullptr;
    fields.help = nullptr;
    if (c.isPlaying()) return;
    ImGui::Separator();
    ImGui::Checkbox("Preview effects", &c.state.previewEffects);
    ImGui::SetItemTooltip("Shows the picture with the effects of the active camera while you edit.");
}

void drawEmitter(const PanelContext& c, ParticleEmitter& emitter, FieldEditor& fields) {
    static const std::map<std::string, std::string, std::less<>> kHelp{
        {"source", "Where they begin: at the object, anywhere in a box around it, or where waves meet the land"},
        {"water", "The water whose waves count. None: all of them"},
        {"emitting", "Whether new ones appear. Scripts can start and stop them"},
        {"rate", "New ones per second. From the shore: for each place that a wave reaches"},
        {"burst", "As many as this appear at once when it begins"},
        {"lifetime", "In seconds"}, {"size", "In voxels"},
        {"speed", "At the beginning, in voxels per second. From the shore, the speed of the rising water is added"},
        {"direction", "As the object sees it"}, {"spread", "How far they stray from the direction"},
        {"gravity", "1: they fall like everything else. 0: they do not. Below that they rise, like smoke"},
        {"contact", "What happens when they meet voxels. What disappears also does so when it falls into water"}};
    FieldEditor::Unavailable unavailable;
    if (emitter.source != ParticleSource::Box) unavailable["boxSize"] = "Only if the source is a box";
    if (emitter.source != ParticleSource::Shore) unavailable["water"] = "Only if the source is the shore";
    else unavailable["burst"] = "The shore has no beginning: its particles come with the waves";
    fields.help = &kHelp;
    fields.unavailable = &unavailable;
    visit(emitter, fields);
    fields.unavailable = nullptr;
    fields.help = nullptr;
    if (!c.isPlaying()) ImGui::TextDisabled("They appear when the scene is played.");
}

const std::map<std::string, std::string, std::less<>> kLightHelp{
    {"size", "The larger the light, the softer its shadows, if the graphics settings show soft ones. The sun is given by its angle in the sky, about 0.5 degrees; everything else by its radius in voxels"},
    {"range", "In voxels. At a fifth of it a lamp with physical falloff is as bright as its intensity"},
    {"falloff", "By range: no light arrives beyond the range. Physical: a quarter of the light at twice the distance, without an end"},
    {"important", "Its shadows and its light are kept when there are more lamps than the graphics settings allow"}};

void drawComponent(const PanelContext& c, Entity entity, Uuid id, std::size_t type) {
    const entt::registry& registry = c.world.registry();
    const EntityKey key = keyOf(c.world, entity, type);
    std::optional<AnyComponent> component = getComponent(registry, entity, type);
    if (!component) return;
    const GroupRef* group = std::get_if<GroupRef>(&*component);
    const bool isHidden = type == componentIndex<Disabled>();
    const std::string title = group ? "Group" : isHidden ? "Hidden" : displayName(componentName(type));
    const bool belongsToGroup = group || (registry.all_of<GroupRef>(entity) && type == componentIndex<Transform>());
    const bool removable = type != componentIndex<Name>() && type != componentIndex<ActiveCamera>() && !belongsToGroup && (!c.isPlaying() || isHidden);
    ImGui::PushID(static_cast<int>(type));
    bool keep = true;
    const bool open = ImGui::CollapsingHeader(title.c_str(), removable ? &keep : nullptr, ImGuiTreeNodeFlags_DefaultOpen);
    if (open) {
        FieldEditor visitor(id, c.state.euler);
        if (c.isPlaying()) visitor.held = &c.state.held;
        visitor.object = [&](const char* name, Uuid& value) { return drawObjectChoice(c, entity, name, value); };
        Transform* transform = std::get_if<Transform>(&*component);
        if (transform && registry.all_of<SunLight>(entity)) sunDirection(c, entity, id, *transform, visitor);
        else if (transform && registry.all_of<Water>(entity) && !c.isPlaying()) waterPosition(*transform, visitor);
        else if (Water* water = std::get_if<Water>(&*component)) drawWater(c, *water, visitor);
        else if (ParticleEmitter* emitter = std::get_if<ParticleEmitter>(&*component)) drawEmitter(c, *emitter, visitor);
        else if (Environment* environment = std::get_if<Environment>(&*component)) drawEnvironment(c, *environment, visitor);
        else if (CameraEffects* effects = std::get_if<CameraEffects>(&*component)) drawEffects(c, *effects, visitor);
        else if (transform && registry.all_of<GroupRef>(entity) && !c.isPlaying()) groupPosition(c, entity, id, *transform, visitor);
        else if (group) groupContents(c, id, *group);
        else if (Scripts* scripts = std::get_if<Scripts>(&*component)) visitor.changed |= drawScripts(c, entity, *scripts);
        else {
            if (type == componentIndex<SunLight>() || type == componentIndex<PointLight>() || type == componentIndex<SpotLight>()) visitor.help = &kLightHelp;
            const FieldEditor::Unavailable followsTime{{"color", kSunFollowsTime}};
            if (type == componentIndex<SunLight>() && realisticSky(c.world)) visitor.unavailable = &followsTime;
            std::visit([&](auto& value) { visit(value, visitor); }, *component);
        }
        if (visitor.changed) {
            const Name* name = std::get_if<Name>(&*component);
            // Renaming a group also renames what it is a copy of, if it is the only one.
            if (!name || c.isPlaying()) c.change("Change " + lowerFirst(title), {SetComponent{key.id, *component, key.owner}});
            else if (!name->value.empty()) c.change("Rename", renameEntity(c.world, id, name->value).commands);
        }
        drawNotes(c, entity, type);
        if (const GroupRef* ref = registry.try_get<GroupRef>(entity); ref && !c.isPlaying() && belongsToContents(type))
            if (const std::size_t copies = linkedCopies(c.world, ref->definition); copies > 1) ImGui::TextDisabled("The same for all %zu linked copies.", copies);
        if (type == componentIndex<ActiveCamera>()) ImGui::TextDisabled("The scene is seen through this camera.");
        if (isHidden) ImGui::TextDisabled("Not shown, and neither is anything in it.");
        ImGui::Spacing();
    }
    if (!keep) c.act("Remove " + lowerFirst(title), {RemoveComponent{key.id, type, key.owner}});
    ImGui::PopID();
}

void drawAddComponentMenu(const PanelContext& c, Entity entity) {
    if (ImGui::Button("Add component", ImVec2(-FLT_MIN, 0.0f))) ImGui::OpenPopup("add component");
    if (!ImGui::BeginPopup("add component")) return;
    for (std::size_t type = 0; type < kComponentTypeCount; ++type) {
        if (hasComponent(c.world.registry(), entity, type) || type == componentIndex<GroupRef>()) continue; // groups are made of a selection
        const EntityKey key = keyOf(c.world, entity, type);
        const bool onlyInScene = type == componentIndex<ActiveCamera>() || type == componentIndex<Environment>() || type == componentIndex<Water>();
        if ((onlyInScene && !key.owner.isNull()) || !isUseful(type, c.world.registry().all_of<GroupRef>(entity), c.world.registry().all_of<Camera>(entity))) continue;
        const std::string name = displayName(componentName(type));
        if (type == componentIndex<Scripts>()) {
            if (ImGui::BeginMenu("Script")) {
                drawScriptMenu(c, idOf(c.world.registry(), entity));
                ImGui::EndMenu();
            }
            continue;
        }
        if (ImGui::MenuItem(name.c_str())) c.act("Add " + lowerFirst(name), {SetComponent{key.id, firstValue(c.world, entity, type), key.owner}});
    }
    ImGui::EndPopup();
}

void drawEntity(const PanelContext& c, Uuid id) {
    const Entity entity = c.world.find(id);
    if (entity == entt::null) return;
    const EntityKey key = keyOf(c.world.registry(), entity);
    ImGui::PushID(static_cast<int>(entt::to_integral(entity)));
    for (std::size_t type = 0; type < kComponentTypeCount; ++type) drawComponent(c, entity, id, type);
    if (!c.isPlaying()) drawAddComponentMenu(c, entity);
    ImGui::TextDisabled("%s", toString(key.id).c_str());
    ImGui::PopID();
}

// Several entries: what they have in common is that they can be moved, grouped and so on.
void drawSeveral(const PanelContext& c) {
    const std::vector<Uuid>& entities = c.state.selection.entities;
    ImGui::SeparatorText("Selected entries");
    constexpr std::size_t kMostShown = 20;
    for (std::size_t i = 0; i < std::min(entities.size(), kMostShown); ++i) {
        ImGui::PushID(int(i));
        if (ImGui::Selectable(nameOf(c.world.registry(), c.world.find(entities[i])).c_str())) selectEntity(c, entities[i]);
        ImGui::PopID();
    }
    if (entities.size() > kMostShown) ImGui::TextDisabled("and %zu more", entities.size() - kMostShown);
    if (isAnyShared(c.world, entities) && ImGui::Button("Make independent", {-FLT_MIN, 0})) makeSelectedIndependent(c);
}

} // namespace

void drawInspectorPanel(const PanelContext& c) {
    if (ImGui::Begin(kInspectorWindow)) {
        drawPlayNotice(c);
        const Selection selection = c.state.selection; // a click in here may change it
        if (!selection.cells.empty()) drawVoxelSelection(c);
        if (selection.entities.size() == 1) drawEntity(c, selection.entities[0]);
        else if (!selection.entities.empty()) drawSeveral(c);
        if (selection.empty()) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("Nothing is selected. Click something in the image or in the Scene panel.");
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::End();
}

} // namespace vx::editor
