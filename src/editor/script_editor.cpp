// The scripts of an object: which ones it has and the values of their properties (design v3 4.2). The files are written
// in the user's own editor.
#include "editor/panels.h"
#include "editor/widgets.h"

#include <imgui_stdlib.h>

#include <algorithm>
#include <format>
#include <map>
#include <utility>

namespace vx::editor {
namespace {

constexpr const char* kLuaExtension = ".lua";

const std::string* pathOf(const World& world, Uuid script) {
    const AssetInfo* info = world.assets().scripts.info(world.assets().scripts.find(script));
    return info ? &info->name : nullptr;
}
Uuid scriptAt(const World& world, const std::string& path) { // null: the project does not know the file yet
    Uuid found;
    world.assets().scripts.forEach([&](AssetHandle<ScriptFile>, const AssetInfo& info, const ScriptFile&) {
        if (info.name == path) found = info.id;
    });
    return found;
}

void attach(const PanelContext& c, Uuid entity, const std::string& path) {
    const Entity e = c.world.find(entity);
    if (e == entt::null) return;
    const EntityKey key = keyOf(c.world, e, componentIndex<Scripts>());
    const Scripts* old = c.world.registry().try_get<Scripts>(e);
    Scripts scripts = old ? *old : Scripts{};
    std::vector<Command> commands;
    Uuid script = scriptAt(c.world, path);
    if (script.isNull()) {
        script = generateUuid();
        commands.push_back(CreateScript{script, path});
    }
    scripts.list.push_back({script, {}});
    commands.push_back(SetComponent{key.id, std::move(scripts), key.owner});
    c.act("Add script " + quoted(path), std::move(commands));
}

// ---- objects as values --------------------------------------------------------------------------------

struct Candidate {
    Uuid id; // as it is stored
    std::string name;
    const char* place;
};
// What a property of `entity` can mean: something in it, something beside it, or something in the scene itself. Inside of
// groups the records are stored, so each linked copy uses its own ones. While the game runs, all objects are independent.
std::vector<Candidate> candidates(const PanelContext& c, Entity entity) {
    std::vector<Candidate> all;
    const entt::registry& registry = c.world.registry();
    const std::vector<SceneTree::Node>& nodes = c.world.tree().nodes;
    const auto addChildren = [&](Entity group, const char* place) {
        const TreeNode* node = registry.try_get<TreeNode>(group);
        if (!node) return;
        for (uint32_t i = node->index + 1; i < nodes[node->index].end; i = nodes[i].end)
            all.push_back({c.isPlaying() ? idOf(registry, nodes[i].entity) : keyOf(registry, nodes[i].entity).id, nameOf(registry, nodes[i].entity), place});
    };
    if (registry.all_of<GroupRef>(entity)) addChildren(entity, "In this group");
    if (const Entity around = parentOf(c.world, entity); around != entt::null) addChildren(around, "In the same group");
    for (uint32_t i = 0; i < nodes.size(); i = nodes[i].end) all.push_back({idOf(registry, nodes[i].entity), nameOf(registry, nodes[i].entity), "In the scene"});
    return all;
}

} // namespace

bool drawObjectChoice(const PanelContext& c, Entity entity, const char* name, Uuid& value) {
    rowLabel(displayName(name).c_str());
    std::string preview = value.isNull() ? "(none)" : "(missing)";
    const std::vector<Candidate> all = value.isNull() ? std::vector<Candidate>{} : candidates(c, entity);
    if (const auto it = std::find_if(all.begin(), all.end(), [&](const Candidate& one) { return one.id == value; }); it != all.end()) preview = it->name;
    else if (const Entity found = c.world.find(value); found != entt::null) preview = nameOf(c.world.registry(), found);
    if (!ImGui::BeginCombo(std::format("##{}", name).c_str(), preview.c_str())) return false;
    bool changed = false;
    const auto offer = [&](Uuid id, const char* text) {
        ImGui::PushID(toString(id).c_str());
        if (ImGui::Selectable(text, id == value)) {
            value = id;
            changed = true;
        }
        ImGui::PopID();
    };
    offer({}, "(none)");
    const char* place = nullptr;
    for (const Candidate& one : candidates(c, entity)) {
        if (place != one.place) ImGui::SeparatorText(place = one.place);
        offer(one.id, one.name.c_str());
    }
    ImGui::EndCombo();
    return changed;
}

namespace {

// ---- properties -----------------------------------------------------------------------------------------

std::string textOf(const PropertyValue& value) {
    struct Text {
        std::string operator()(bool v) const { return v ? "yes" : "no"; }
        std::string operator()(double v) const { return std::format("{:g}", v); }
        std::string operator()(const std::string& v) const { return quoted(v); }
        std::string operator()(glm::vec2 v) const { return std::format("{:g}, {:g}", v.x, v.y); }
        std::string operator()(glm::vec3 v) const { return std::format("{:g}, {:g}, {:g}", v.x, v.y, v.z); }
        std::string operator()(Uuid) const { return "none"; }
    };
    return std::visit(Text{}, value);
}

bool drawProperty(const PanelContext& c, Entity entity, const PropertyInfo& info, PropertyValue& value) {
    FieldEditor fields;
    if (c.isPlaying()) fields.held = &c.state.held;
    const char* name = info.name.c_str();
    if (auto* v = std::get_if<bool>(&value)) fields(name, *v);
    else if (auto* number = std::get_if<double>(&value)) fields.number(name, *number, info.min, info.max);
    else if (auto* text = std::get_if<std::string>(&value)) fields(name, *text);
    else if (auto* v2 = std::get_if<glm::vec2>(&value)) fields(name, *v2);
    else if (auto* v3 = std::get_if<glm::vec3>(&value)) info.isColor ? fields(name, *v3, Color{}) : fields(name, *v3);
    else if (auto* object = std::get_if<Uuid>(&value)) return drawObjectChoice(c, entity, name, *object);
    return fields.changed;
}

bool drawProperties(const PanelContext& c, Entity entity, const ScriptInfo& script, ScriptUse& use) {
    bool changed = false;
    for (const PropertyInfo& info : script.properties) {
        const auto own = std::find_if(use.properties.begin(), use.properties.end(), [&](const ScriptProperty& p) { return p.name == info.name; });
        const bool isOwn = own != use.properties.end() && own->value.index() == info.value.index(); // the script may have changed since
        PropertyValue value = isOwn ? own->value : info.value;
        ImGui::PushID(info.name.c_str());
        bool edited = drawProperty(c, entity, info, value);
        if (isOwn && ImGui::BeginPopupContextItem("value")) {
            if (ImGui::MenuItem(std::format("Back to the default: {}", textOf(info.value)).c_str())) {
                value = info.value;
                edited = true;
            }
            ImGui::EndPopup();
        }
        if (isOwn && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("The default is %s. Right-click to go back to it.", textOf(info.value).c_str());
        ImGui::PopID();
        if (!edited) continue;
        changed = true;
        if (value == info.value) { // only what differs is saved
            if (own != use.properties.end()) use.properties.erase(own);
        } else if (own != use.properties.end()) own->value = value;
        else use.properties.push_back({info.name, value});
    }
    return changed;
}

// The file is not where it was: perhaps it was renamed in another program (design v3 10.2).
void askForFile(const PanelContext& c, Uuid script, const std::string& path) {
    warningText(std::format("There is no file {} in the folder scripts.", path).c_str());
    if (c.isPlaying() || !c.frame.scripts) return;
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (!ImGui::BeginCombo("##where", "Where is it now?")) return;
    bool isAny = false;
    for (const auto& [file, info] : *c.frame.scripts) {
        if (!scriptAt(c.world, file).isNull()) continue; // that is another one
        isAny = true;
        if (ImGui::Selectable(file.c_str())) c.act("Find script " + quoted(file), {RenameAsset{script, file}});
    }
    if (!isAny) ImGui::TextDisabled("All files in the folder belong to other scripts");
    ImGui::EndCombo();
}

} // namespace

bool drawScripts(const PanelContext& c, Entity entity, Scripts& scripts) {
    bool changed = false;
    std::optional<std::size_t> removed;
    std::optional<std::pair<std::size_t, std::size_t>> swapped;
    for (std::size_t i = 0; i < scripts.list.size(); ++i) {
        ScriptUse& use = scripts.list[i];
        const std::string* known = pathOf(c.world, use.script);
        const std::string path = known ? *known : "?";
        const auto file = c.frame.scripts ? c.frame.scripts->find(path) : ScriptFiles::const_iterator{};
        const bool isThere = c.frame.scripts && file != c.frame.scripts->end();
        ImGui::PushID(toString(use.script).c_str());
        ImGui::AlignTextToFramePadding();
        if (isThere) {
            if (ImGui::TextLink(path.c_str())) c.out.openScript = path;
            ImGui::SetItemTooltip("Open the script in your editor");
        } else ImGui::TextUnformatted(path.c_str());
        if (!c.isPlaying()) {
            const float size = ImGui::GetFrameHeight();
            const float width = size * 3.0f + ImGui::GetStyle().ItemInnerSpacing.x * 2.0f;
            ImGui::SameLine(std::max(ImGui::GetItemRectSize().x + ImGui::GetFontSize(), ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - width));
            ImGui::BeginDisabled(i == 0);
            if (ImGui::ArrowButton("up", ImGuiDir_Up)) swapped = {i - 1, i};
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Runs earlier");
            ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
            ImGui::BeginDisabled(i + 1 == scripts.list.size());
            if (ImGui::ArrowButton("down", ImGuiDir_Down)) swapped = {i, i + 1};
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Runs later");
            ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
            if (ImGui::Button("X", {size, size})) removed = i;
            ImGui::SetItemTooltip("Takes the script off this object. The file stays.");
        }
        if (!isThere) askForFile(c, use.script, path);
        else if (!file->second.error.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, kErrorColor);
            ImGui::TextWrapped("%s", file->second.error.c_str());
            ImGui::PopStyleColor();
        } else changed |= drawProperties(c, entity, file->second, use);
        ImGui::PopID();
        if (i + 1 < scripts.list.size()) ImGui::Separator();
    }
    if (swapped) std::swap(scripts.list[swapped->first], scripts.list[swapped->second]);
    if (removed) scripts.list.erase(scripts.list.begin() + std::ptrdiff_t(*removed));
    if (!c.isPlaying()) {
        if (ImGui::Button("Add script", {-FLT_MIN, 0.0f})) ImGui::OpenPopup("add script");
        if (ImGui::BeginPopup("add script")) {
            drawScriptMenu(c, idOf(c.world.registry(), entity));
            ImGui::EndPopup();
        }
    }
    return changed || swapped || removed;
}

void drawScriptMenu(const PanelContext& c, Uuid entity) {
    if (c.frame.project.path.empty()) return ImGui::TextDisabled("Scripts are files in the folder of a project.\nThis is a built-in scene, which has none.");
    const Scripts* scripts = c.world.registry().try_get<Scripts>(c.world.find(entity));
    if (c.frame.scripts) {
        for (const auto& [path, info] : *c.frame.scripts) {
            const Uuid id = scriptAt(c.world, path);
            const bool hasIt = scripts && std::any_of(scripts->list.begin(), scripts->list.end(), [&](const ScriptUse& use) { return use.script == id; });
            if (ImGui::MenuItem(path.c_str(), nullptr, hasIt, !hasIt)) attach(c, entity, path);
        }
        if (!c.frame.scripts->empty()) ImGui::Separator();
    }
    if (ImGui::MenuItem("New script...")) c.state.newScript = {entity, "", true};
    ImGui::SetItemTooltip("Creates a file in the folder scripts of the project. You can also put files there yourself.");
}

void drawNewScriptDialog(const PanelContext& c) {
    NewScript& wanted = c.state.newScript;
    if (!beginDialog("New script", wanted.open)) return;
    ImGui::TextUnformatted("Name of the file:");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18.0f);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool entered = ImGui::InputText("##name", &wanted.name, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::TextUnformatted(kLuaExtension);
    std::string path = wanted.name;
    if (!path.ends_with(kLuaExtension)) path += kLuaExtension;
    const bool isTaken = c.frame.scripts && c.frame.scripts->contains(path);
    if (isTaken) ImGui::TextColored(kWarningColor, "There is a script with this name already.");
    else ImGui::TextDisabled("It is attached to %s, and turns it until you change it.", c.name(wanted.entity).c_str());
    ImGui::Spacing();
    const bool isPossible = !wanted.name.empty() && !isTaken && wanted.name.find_first_of("\\:*?\"<>|") == std::string::npos && wanted.name.front() != '.' && wanted.name.front() != '/';
    ImGui::BeginDisabled(!isPossible);
    const bool confirmed = ImGui::Button("Create") || (entered && isPossible);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || escapePressed() || confirmed) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (!confirmed) return;
    c.out.createScript = path;
    attach(c, wanted.entity, path);
}

} // namespace vx::editor
