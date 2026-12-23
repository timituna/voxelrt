// The graphics settings tab (design v2 3): generated from the visit() lists in core/settings.h.
#include "editor/field_editor.h"
#include "editor/panels.h"

#include <format>

namespace vx::editor {
namespace {

const std::map<std::string, std::string, std::less<>> kHelp{
    {"resolution", "Render resolution. Independent of the window size: the image is scaled to fit."},
    {"samplesPerPixel", "How many rays each pixel gets in every frame. While something moves, more of them keep edges and textures "
                        "smooth, but the cost rises in proportion. A picture that stands still becomes smooth by itself."},
    {"reflections", "One glossy reflection ray per pixel. Slower, but metals look right."},
    {"maxSteps", "How many cells a ray may visit before it gives up. Lower is faster, but distant voxels disappear."},
    {"maxTransparentSurfaces", "How many transparent surfaces a ray passes through. Behind that, glass is drawn as opaque. "
                               "Only matters in scenes with transparent materials."},
    {"maxLights", "How many point lights and spotlights are drawn: first those that are marked as important, then the ones "
                  "nearest to the camera. Each one costs a shadow ray per pixel."},
    {"vsync", "Wait for the display before showing a new frame. Off: lower latency, more power."},
};

} // namespace

void drawSettingsPanel(const PanelContext& c) {
    if (ImGui::Begin(kSettingsWindow)) {
        GraphicsSettings settings = c.frame.settings;
        FieldEditor fields;
        fields.help = &kHelp;
        fields.unavailable = &c.frame.unavailableSettings;
        if (c.frame.customSize)
            fields.choicePreview = std::format("{} x {} (--size)", c.frame.customSize->x, c.frame.customSize->y);
        drawPlayNotice(c);
        ImGui::SeparatorText("Rendering");
        visit(settings.render, fields);
        ImGui::SeparatorText("Display");
        visit(settings.display, fields);
        ImGui::Spacing();
        ImGui::BeginDisabled(c.isPlaying());
        const bool reset = ImGui::Button("Reset to defaults");
        ImGui::EndDisabled();
        if (reset) settings = {};
        if (reset || fields.changed || fields.choicePicked) c.out.settings = settings;
        c.out.resolutionPicked = reset || fields.choicePicked;
        ImGui::Spacing();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Kept on this computer for all projects. The sky, the sun and other parts of the scene's "
                            "look belong to the project: select them in the Scene panel.");
        ImGui::PopTextWrapPos();
    }
    ImGui::End();
}

} // namespace vx::editor
