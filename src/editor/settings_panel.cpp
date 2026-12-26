// The graphics settings tab (design v2 3, v4 3.1): generated from the visit() lists in core/settings.h and the texts in
// core/settings_info.h. The mode, a preset and the size come first, and everything else is in groups that can be opened.
#include "core/settings_info.h"
#include "editor/field_editor.h"
#include "editor/panels.h"

#include <imgui_stdlib.h>

#include <algorithm>
#include <format>
#include <map>

namespace vx::editor {
namespace {

const ImVec4 kChangedColor{0.62f, 0.80f, 1.0f, 1.0f};

const std::map<std::string, std::string, std::less<>> kDisplayHelp{
    {"vsync", "Wait for the display before showing a new frame. Off: lower latency, more power."},
};

double timeOf(const FrameInfo& frame, std::string_view pass) {
    const auto it = std::ranges::find_if(frame.gpuPasses, [&](const FrameInfo::Pass& p) { return pass == p.name; });
    return it == frame.gpuPasses.end() ? 0.0 : it->ms;
}

struct ByName { // finds the value of a field in another set of settings
    std::string_view name;
    const void* found = nullptr;
    template <class F, class... Attribute> void operator()(const char* field, F& value, Attribute&&...) {
        if (name == field) found = &value;
    }
};

// One row for each setting of a group, with the way back to its default.
struct Rows {
    const FrameInfo& frame;
    std::string_view group;
    RenderSettings& settings;
    RenderSettings defaults;
    FieldEditor fields;
    std::map<std::string, std::string, std::less<>> help{}, unused{};

    template <class T, class... Attribute> void operator()(const char* name, T& value, Attribute... attribute) {
        const SettingInfo* const info = settingInfo(name);
        if (!info || group != info->group) return;
        ByName standard{name};
        visit(defaults, standard);
        const T& usual = *static_cast<const T*>(standard.found);
        const bool isChanged = value != usual;

        const double ms = info->pass ? timeOf(frame, info->pass) : 0.0;
        std::string text = info->help;
        if (info->pass) text += std::format("\n\nThe GPU takes {:.2f} ms for \"{}\" now.", ms, info->pass);
        if (info->hitches) text += "\n\nA change can take a moment.";
        help[name] = std::move(text);
        if (std::string why = frame.unavailableSettings.contains(name) ? frame.unavailableSettings.find(name)->second : whyUnused(settings, name); !why.empty()) unused[name] = std::move(why);
        fields.help = &help;
        fields.unavailable = &unused;
        fields.label = info->label;
        fields.labelColor = isChanged ? std::optional(kChangedColor) : std::nullopt;
        const float button = ImGui::CalcTextSize("Reset").x + 2.0f * ImGui::GetStyle().FramePadding.x;
        fields.roomRight = isChanged ? button + ImGui::GetStyle().ItemSpacing.x : 0.0f;

        ImGui::PushID(name);
        fields(name, value, attribute...);
        if constexpr (std::is_same_v<T, bool>) {
            if (info->pass && value && !unused.contains(name)) {
                ImGui::SameLine();
                ImGui::TextDisabled("%.2f ms", ms);
            }
        }
        if (isChanged) {
            ImGui::SameLine();
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(ImGui::GetContentRegionAvail().x - button, 0.0f));
            if (ImGui::Button("Reset")) {
                value = usual;
                fields.changed = true;
            }
        }
        ImGui::PopID();
    }
};

void choosePreset(GraphicsSettings& settings, bool& changed) {
    RenderSettings& current = settings.render();
    const std::optional<Preset> known = matchingPreset(settings.mode, current);
    const auto own = std::ranges::find_if(settings.presets, [&](const UserPreset& p) {
        RenderSettings with = current;
        apply(p.settings, with);
        return p.mode == settings.mode && with == current;
    });
    const char* name = known ? kPresetNames[std::size_t(*known)] : own != settings.presets.end() ? own->name.c_str() : "Custom";
    rowLabel("Preset");
    if (ImGui::BeginCombo("##preset", name)) {
        for (std::size_t i = 0; i < std::size(kPresetNames); ++i) {
            if (!ImGui::Selectable(kPresetNames[i], known == static_cast<Preset>(i))) continue;
            apply(presetOf(settings.mode, static_cast<Preset>(i)), current);
            changed = true;
        }
        int id = 0;
        for (const UserPreset& preset : settings.presets) {
            if (preset.mode != settings.mode) continue;
            if (id == 0) ImGui::Separator();
            ImGui::PushID(id++);
            if (ImGui::Selectable(preset.name.c_str(), !known && own != settings.presets.end() && &*own == &preset)) {
                apply(preset.settings, current);
                changed = true;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    helpTooltip("Values for all settings at once. A lower one is faster. After a change of a single setting, this reads \"Custom\".");
}

// Saves the values under a name, and forgets or shares those that were saved.
void drawOwnPresets(const PanelContext& c, GraphicsSettings& settings, bool& changed) {
    if (!ImGui::TreeNode("Your presets")) return;
    static std::string name;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0f);
    ImGui::InputTextWithHint("##name", "Name", &name);
    ImGui::SameLine();
    ImGui::BeginDisabled(name.empty());
    if (ImGui::Button("Save")) {
        std::erase_if(settings.presets, [&](const UserPreset& p) { return p.name == name && p.mode == settings.mode; });
        settings.presets.push_back({name, settings.mode, settings.render()});
        name.clear();
        changed = true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Import...")) c.request(Request::BrowseForPreset);
    std::optional<std::size_t> deleted;
    for (std::size_t i = 0; i < settings.presets.size(); ++i) {
        const UserPreset& preset = settings.presets[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s (%s)", preset.name.c_str(), kRenderModeNames[std::size_t(preset.mode)]);
        ImGui::SameLine();
        if (ImGui::SmallButton("Export...")) c.out.exportPreset = preset;
        ImGui::SameLine();
        if (ImGui::SmallButton("Delete")) deleted = i;
        ImGui::PopID();
    }
    if (deleted) {
        settings.presets.erase(settings.presets.begin() + std::ptrdiff_t(*deleted));
        changed = true;
    }
    ImGui::TreePop();
}

} // namespace

void drawSettingsPanel(const PanelContext& c) {
    if (ImGui::Begin(kSettingsWindow)) {
        GraphicsSettings settings = c.frame.settings;
        bool changed = false, resolutionPicked = false;
        drawPlayNotice(c);
        if (std::size(kRenderModeNames) > 1) {
            rowLabel("Mode");
            int mode = static_cast<int>(settings.mode);
            ImGui::BeginDisabled(c.isPlaying());
            if (ImGui::Combo("##mode", &mode, kRenderModeNames, static_cast<int>(std::size(kRenderModeNames)))) {
                settings.mode = static_cast<RenderMode>(mode);
                changed = true;
            }
            ImGui::EndDisabled();
            helpTooltip("Each mode remembers its own settings.");
        }
        choosePreset(settings, changed);

        std::string_view group;
        for (const SettingInfo& info : settingInfos()) {
            if (group == info.group) continue;
            group = info.group;
            // What the passes of the group take together, each one counted once.
            double ms = 0.0;
            std::vector<std::string_view> counted;
            for (const SettingInfo& other : settingInfos()) {
                if (group != other.group || !other.pass || std::ranges::find(counted, other.pass) != counted.end()) continue;
                counted.push_back(other.pass);
                ms += timeOf(c.frame, other.pass);
            }
            const std::string title = ms > 0.0 ? std::format("{}  ({:.1f} ms)###{}", group, ms, group) : std::format("{}###{}", group, group);
            if (!ImGui::CollapsingHeader(title.c_str(), group == "Resolution" ? ImGuiTreeNodeFlags_DefaultOpen : 0)) continue;
            Rows rows{c.frame, group, settings.render(), defaultsOf(settings.mode), {}};
            if (group == "Resolution" && c.frame.customSize)
                rows.fields.choicePreview = std::format("{} x {} (--size)", c.frame.customSize->x, c.frame.customSize->y);
            const RenderResolution before = settings.render().resolution;
            visit(settings.render(), rows);
            changed |= rows.fields.changed;
            resolutionPicked |= settings.render().resolution != before || (group == "Resolution" && rows.fields.choicePicked && c.frame.customSize);
        }
        if (ImGui::CollapsingHeader("Display")) {
            FieldEditor fields;
            fields.help = &kDisplayHelp;
            fields.unavailable = &c.frame.unavailableSettings;
            visit(settings.display, fields);
            changed |= fields.changed;
        }
        drawOwnPresets(c, settings, changed);

        ImGui::Spacing();
        ImGui::BeginDisabled(c.isPlaying());
        if (ImGui::Button("Reset to defaults")) {
            settings.render() = defaultsOf(settings.mode);
            settings.display = {};
            changed = resolutionPicked = true;
        }
        ImGui::EndDisabled();
        if (changed || resolutionPicked) c.out.settings = settings;
        c.out.resolutionPicked = resolutionPicked;
        ImGui::Spacing();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Kept on this computer for all projects. The sky, the sun and other parts of the scene's "
                            "look belong to the project: select them in the Scene panel.");
        ImGui::PopTextWrapPos();
    }
    ImGui::End();
}

} // namespace vx::editor
