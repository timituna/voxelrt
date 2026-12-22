#include "editor/panels.h"
#include "editor/widgets.h"

#include <format>

namespace vx::editor {

void drawStatsPanel(const PanelContext& c) {
    if (ImGui::Begin(kStatsWindow)) {
        const FrameInfo& f = c.frame;
        const float fps = ImGui::GetIO().Framerate;
        ImGui::Text("%.1f fps (%.2f ms)", fps, fps > 0.0f ? 1000.0f / fps : 0.0f);

        double total = 0.0;
        if (ImGui::BeginTable("passes", 2, ImGuiTableFlags_SizingStretchProp)) {
            const auto row = [](const char* name, double ms) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Text("GPU %s", name);
                ImGui::TableNextColumn();
                ImGui::Text("%.3f ms", ms);
            };
            for (const FrameInfo::Pass& pass : f.gpuPasses) {
                row(pass.name, pass.ms);
                total += pass.ms;
            }
            if (!f.gpuPasses.empty()) row("total", total);
            ImGui::EndTable();
        }
        if (f.gpuPasses.empty()) ImGui::TextDisabled("no GPU timestamps on this device");

        ImGui::Separator();
        ImGui::TextWrapped("%s", f.deviceName.c_str());
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", f.deviceDriver.c_str());
        ImGui::PopTextWrapPos();
        constexpr double kMiB = 1024.0 * 1024.0;
        ImGui::Text("VRAM %.0f of %.0f MiB", static_cast<double>(f.memoryUsed) / kMiB, static_cast<double>(f.memoryBudget) / kMiB);
        std::size_t modelBytes = 0;
        c.world.assets().models.forEach([&](AssetHandle<VoxelModel>, const AssetInfo&, const VoxelModel& m) { modelBytes += m.cells.size() + m.occupancy.size(); });
        ImGui::Text("Models %.1f MiB, undo %.1f MiB", static_cast<double>(modelBytes) / kMiB, static_cast<double>(f.project.undoBytes) / kMiB);
        if (f.instancesLeftOut > 0)
            warningText(std::format("{} models are not shown: only the {} nearest to the camera are.", f.instancesLeftOut, gpu::kMaxModels).c_str());
        ImGui::Text("Render %u x %u, %u samples", f.renderSize.x, f.renderSize.y, f.samples);
        if (!f.deviceWarning.empty()) warningText(f.deviceWarning.c_str());

        if (!f.validationActive) ImGui::TextDisabled("Validation off");
        else if (f.validationMessages == 0) ImGui::TextDisabled("Validation: clean");
        else ImGui::TextColored(kErrorColor, "Validation: %u messages, see the log", f.validationMessages);
    }
    ImGui::End();
}

} // namespace vx::editor
