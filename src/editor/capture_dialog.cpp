// The dialog for large still pictures (design v4 4). While it is open, nothing else can be used, so the scene stays as it is.
#include "core/settings_info.h"
#include "editor/field_editor.h"
#include "editor/panels.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <map>

namespace vx::editor {
namespace {

using Texts = std::map<std::string, std::string, std::less<>>;

std::string timeText(double seconds) {
    const auto s = static_cast<uint64_t>(std::max(seconds, 0.0));
    if (s < 60) return std::format("{} s", s);
    if (s < 3600) return std::format("{}:{:02} min", s / 60, s % 60);
    return std::format("{}:{:02} h", s / 3600, s / 60 % 60);
}

struct Choice {
    const char* name;
    uint32_t first, second = 0;
};

// A drop-down list for values that also have fields of their own.
template <std::size_t N> const Choice* choose(const char* label, const std::array<Choice, N>& choices, const Choice* current, const char* otherwise) {
    rowLabel(label);
    const Choice* picked = nullptr;
    if (!ImGui::BeginCombo((std::string("##") + label).c_str(), current ? current->name : otherwise)) return nullptr;
    for (const Choice& choice : choices)
        if (ImGui::Selectable(choice.name, &choice == current)) picked = &choice;
    ImGui::EndCombo();
    return picked;
}

// The settings about light and materials. What is only there for speed has no meaning in a still picture.
struct LightRows {
    RenderSettings& settings;
    FieldEditor fields;
    Texts help{}, unused{};

    template <class T, class... Attribute> void operator()(const char* name, T& value, Attribute... attribute) {
        const std::string_view field = name;
        const SettingInfo* const info = settingInfo(name);
        const std::string_view group = info ? info->group : "";
        if (group != "Light" && group != "Glass and water" && group != "Reflections" && group != "Surface detail" && group != "Tracing") return;
        if (field == "bounces" || field == "glassWays" || field == "ambientOcclusion" || field == "aoDistance" || field == "aoStrength") return;
        help[name] = info->help;
        if (std::string why = whyUnused(settings, name); !why.empty()) unused[name] = std::move(why);
        fields.help = &help;
        fields.unavailable = &unused;
        fields.label = info->label;
        fields(name, value, attribute...);
    }
};

void drawSetup(const PanelContext& c, CaptureSettings& s, bool& changed) {
    const glm::uvec2 view = c.state.viewportPixels;
    const std::array<Choice, 5> sizes{{{"Like the viewport", view.x, view.y}, {"1080p", 1920, 1080}, {"1440p", 2560, 1440}, {"4K", 3840, 2160}, {"8K", 7680, 4320}}};
    const auto size = std::ranges::find_if(sizes, [&](const Choice& x) { return x.first == s.width && x.second == s.height; });
    if (const Choice* picked = choose("Size", sizes, size == sizes.end() ? nullptr : &*size, "Other")) {
        s.width = std::clamp(picked->first, 16u, 7680u);
        s.height = std::clamp(picked->second, 16u, 7680u);
        changed = true;
    }
    static const Texts kHelp{
        {"width", "In pixels, up to 7680. Independent of the size of the window."}, {"height", "In pixels, up to 7680."},
        {"samples", "More means less grain and takes longer, in proportion. 0: until you stop it."},
        {"bounces", "How often light goes on from one surface to the next. Closed rooms need more than places under the sky."},
        {"format", "PNG: as it looks on the screen. HDR: with the full range of brightness, for changing it in other programs."},
        {"denoise", "Smooths the grain that is left when the picture is saved, for example in rooms with a small window. Fine patterns of light can get softer. "
                    "It needs more of the graphics memory."}};
    FieldEditor fields;
    fields.help = &kHelp;
    fields("width", s.width, Range{16.0f, 7680.0f});
    fields("height", s.height, Range{16.0f, 7680.0f});
    static constexpr std::array<Choice, 4> kQualities{{{"Draft", 64}, {"Good", 512}, {"Best", 4096}, {"Until I stop", 0}}};
    const auto quality = std::ranges::find_if(kQualities, [&](const Choice& x) { return x.first == s.samples; });
    if (const Choice* picked = choose("Quality", kQualities, quality == kQualities.end() ? nullptr : &*quality, "Other")) {
        s.samples = picked->first;
        changed = true;
    }
    fields("samples", s.samples, Range{0.0f, 1000000.0f});
    fields("bounces", s.bounces, Range{0.0f, 32.0f});
    fields("format", s.format, Choices{kCaptureFormatNames});
    fields("denoise", s.denoise);
    changed |= fields.changed;

    if (ImGui::TreeNode("Light and materials")) {
        if (ImGui::Button("Match real time")) {
            const GraphicsSettings& all = c.frame.settings;
            s.render = all.pathTraced;
            s.bounces = s.render.bounces;
            changed = true;
        }
        helpTooltip("The same light as in the viewport in the Path traced mode, but without its shortcuts. What still looks different comes from the filters and the upscaler.");
        ImGui::SameLine();
        if (ImGui::Button("Reset")) {
            s.render = captureSettings();
            s.bounces = CaptureSettings{}.bounces;
            changed = true;
        }
        LightRows rows{s.render, {}};
        visit(s.render, rows);
        changed |= rows.fields.changed;
        ImGui::TreePop();
    }
    rowLabel("Folder");
    ImGui::TextUnformatted(c.frame.capture.folder.c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("Change...")) c.request(Request::BrowseForCaptures);
}

void drawProgress(const CaptureInfo& info) {
    const float width = ImGui::GetFontSize() * 24.0f;
    if (info.isPreparing) {
        ImGui::ProgressBar(-float(ImGui::GetTime()), {width, 0.0f}, "Preparing...");
    } else if (info.wanted == 0) {
        ImGui::Text("%u samples per pixel", info.samples);
    } else {
        ImGui::ProgressBar(float(info.part), {width, 0.0f}, std::format("{} of {} samples", info.samples, info.wanted).c_str());
    }
    std::string text = std::format("Time: {}", timeText(info.seconds));
    if (info.isDone) text += ", finished";
    else if (info.secondsLeft) text += std::format(", about {} left", timeText(*info.secondsLeft));
    ImGui::TextUnformatted(text.c_str());
}

} // namespace

void drawCaptureDialog(const PanelContext& c) {
    if (std::exchange(c.state.openCapture, false)) ImGui::OpenPopup("Capture");
    // It stands at the edge, and the picture behind it stays bright, because that is what the user wants to see.
    const ImGuiViewport* const main = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos({main->WorkPos.x + 20.0f, main->WorkPos.y + 40.0f}, ImGuiCond_Appearing);
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    const bool isOpen = ImGui::BeginPopupModal("Capture", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleColor();
    if (!isOpen) return;
    const CaptureInfo& info = c.frame.capture;
    ImGui::Dummy({ImGui::GetFontSize() * 24.0f, 0.0f});
    if (!info.isRunning) {
        GraphicsSettings settings = c.frame.settings;
        bool changed = false;
        drawSetup(c, settings.capture, changed);
        if (changed) c.out.settings = settings;
        const double needed = double(info.bytesNeeded) / (1024.0 * 1024.0);
        ImGui::TextDisabled("%s", std::format("Needs {:.0f} MB of the graphics memory.", needed).c_str());
        ImGui::Spacing();
        if (ImGui::Button("Start")) c.out.capture = CaptureRequest::Start;
        ImGui::SameLine();
        if (ImGui::Button("Close") || escapePressed()) ImGui::CloseCurrentPopup();
    } else {
        drawProgress(info);
        ImGui::Spacing();
        ImGui::BeginDisabled(info.isPreparing || info.isSaving || info.samples == 0);
        if (ImGui::Button(info.isDone ? "Save again" : "Save now")) c.out.capture = CaptureRequest::Save;
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", info.isDone ? "It has been saved already." : "Saves the picture as it is and goes on.");
        ImGui::SameLine();
        if (info.isDone) {
            if (ImGui::Button("Continue")) c.out.capture = CaptureRequest::Continue;
            ImGui::SetItemTooltip("Adds as many samples again.");
            ImGui::SameLine();
        }
        if (ImGui::Button(info.isDone ? "Finish" : "Stop") || (info.isDone && escapePressed())) c.out.capture = CaptureRequest::Stop;
    }
    if (info.isSaving) ImGui::TextDisabled("Saving...");
    else if (!info.savedAs.empty()) ImGui::TextWrapped("Saved as %s", info.savedAs.c_str());
    if (!info.problem.empty()) warningText(info.problem.c_str());
    ImGui::EndPopup();
}

} // namespace vx::editor
