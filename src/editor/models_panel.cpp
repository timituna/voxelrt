// The project's voxel models (design v2 E9): create, duplicate, rename, delete, assign, add to the scene.
#include "core/voxel_ops.h"
#include "editor/asset_list.h"

#include <format>

namespace vx::editor {
namespace {

std::string memoryText(glm::uvec3 dims) {
    const double kib = double(cellCount(capacityFor(dims))) / 1024.0;
    return kib < 1024.0 ? std::format("{:.0f} KiB", kib) : std::format("{:.1f} MiB", kib / 1024.0);
}

void openNewModel(const PanelContext& c) {
    c.state.newModel = {.open = true, .name = unusedModelName(c.world, "Model")};
}

void assign(const PanelContext& c, Uuid model) {
    c.act("Assign model", {SetComponent{c.state.selection, VoxelModelRef{model}}});
}

void drawModelList(const PanelContext& c) {
    const AssetTable<VoxelModel>& models = c.world.assets().models;
    const Entity selected = c.world.find(c.state.selection);
    const VoxelModelRef* used = selected == entt::null ? nullptr : c.world.registry().try_get<VoxelModelRef>(selected);
    AssetList list(c, "models");
    models.forEach([&](AssetHandle<VoxelModel>, const AssetInfo& info, const VoxelModel& model) {
        const std::vector<Uuid> users = entitiesUsing(c.world, info.id);
        const std::string details = info.missing ? "file missing" : std::format("{}x{}x{}, used {}x", model.dims.x, model.dims.y, model.dims.z, users.size());
        list.row({.id = info.id, .name = info.name, .details = details, .current = used && used->model == info.id});
        if (ImGui::BeginItemTooltip()) {
            ImGui::TextUnformatted(info.name.c_str());
            if (info.missing) ImGui::TextUnformatted("Its file is missing or damaged. It is kept so that nothing is lost if the file comes back.");
            else ImGui::Text("%s of CPU and GPU memory, %zu voxels", memoryText(model.dims).c_str(), countSolidCells(model));
            ImGui::EndTooltip();
        }
        if (list.beginMenu()) {
            if (ImGui::MenuItem("Add to scene")) addModelToScene(c, info.id, info.name);
            if (ImGui::MenuItem("Assign to selected entity", nullptr, false, selected != entt::null && !(used && used->model == info.id))) assign(c, info.id);
            if (ImGui::MenuItem("Select an entity that uses it", nullptr, false, !users.empty())) c.state.selection = users.front();
            ImGui::Separator();
            if (ImGui::MenuItem("Duplicate", nullptr, false, !info.missing)) c.act("Duplicate " + quoted(info.name), duplicateModel(c.world, info.id).commands);
            if (ImGui::MenuItem("Rename")) list.startRename(info.id, info.name);
            if (ImGui::MenuItem("Resize...", nullptr, false, !info.missing)) openResizeDialog(c, info.id);
            ImGui::Separator();
            if (ImGui::MenuItem("Delete")) {
                if (users.empty()) c.act("Delete " + quoted(info.name), deleteModel(c.world, info.id));
                else c.state.deleteAsset = {true, info.id};
            }
            ImGui::EndPopup();
        }
        list.endRow();
    });
}

} // namespace

void drawModelsPanel(const PanelContext& c) {
    if (ImGui::Begin(kModelsWindow)) {
        if (ImGui::Button("New model...")) openNewModel(c);
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        helpTooltip("Entities that show the same model share it: editing one changes all of them. Right-click a model for more.");
        ImGui::Separator();
        if (c.world.assets().models.count() == 0) ImGui::TextDisabled("This project has no models yet.");
        drawModelList(c);
    }
    ImGui::End();
}

void addModelToScene(const PanelContext& c, Uuid model, const std::string& name, std::vector<Command> before) {
    const Uuid entity = generateUuid();
    before.push_back(CreateEntity{entity, {Name{name}, Hierarchy{{}, nextOrder(c.world, {})}, onSurfaceInView(c.world),
                                           VoxelModelRef{model}}});
    c.act("Add " + quoted(name), std::move(before));
    c.state.selection = entity;
}

void openResizeDialog(const PanelContext& c, Uuid model, glm::ivec3 side) {
    const VoxelModel* m = c.world.assets().models.get(model);
    if (!m) return;
    ResizeDialog& dialog = c.state.resize;
    dialog = {.open = true, .model = model, .dims = glm::ivec3(m->dims)};
    for (int i = 0; i < 3; ++i) {
        if (side[i] == 0) continue;
        dialog.dims[i] = std::min(dialog.dims[i] + int(gpu::kEditChunk), int(kMaxModelDim));
        dialog.sides[i] = side[i];
    }
}

// ---- dialogs ----------------------------------------------------------------------------------------

namespace {

void sizeInput(const PanelContext& c, glm::ivec3& dims) {
    rowLabel("Size");
    ImGui::InputInt3("##dims", &dims.x);
    if (!ImGui::IsItemActive()) dims = glm::clamp(dims, glm::ivec3(1), glm::ivec3(int(kMaxModelDim)));
    const glm::ivec3 valid = glm::clamp(dims, glm::ivec3(1), glm::ivec3(int(kMaxModelDim)));
    const glm::vec3 metres = glm::vec3(valid) * c.world.voxelSize();
    rowLabel("");
    ImGui::TextDisabled("%s x %s x %s, %s of memory", metresText(metres.x).c_str(), metresText(metres.y).c_str(), metresText(metres.z).c_str(),
                        memoryText(glm::uvec3(valid)).c_str());
}

void newModelDialog(const PanelContext& c) {
    NewModelDialog& d = c.state.newModel;
    if (!beginDialog("New model", d.open)) return;
    ImGui::Dummy(ImVec2(ImGui::GetFontSize() * 24.0f, 0.0f));
    rowLabel("Name");
    ImGui::InputText("##name", &d.name);
    sizeInput(c, d.dims);
    rowLabel("In the scene");
    ImGui::Checkbox("##add", &d.addToScene);
    ImGui::TextDisabled("Voxels per axis, up to %u. You can change the size later.", kMaxModelDim);
    ImGui::Spacing();
    ImGui::BeginDisabled(d.name.empty());
    if (ImGui::Button("Create")) {
        const glm::uvec3 dims(glm::clamp(d.dims, glm::ivec3(1), glm::ivec3(int(kMaxModelDim))));
        VoxelModel model = makeVoxelModel(dims);
        model.pivot = {int(dims.x) / 2, 0, int(dims.z) / 2}; // stands on its position
        const Uuid id = generateUuid();
        const std::string name = unusedModelName(c.world, d.name);
        std::vector<Command> commands{CreateModel{id, name, encodeModel(model)}};
        if (d.addToScene) {
            addModelToScene(c, id, name, std::move(commands));
            c.state.tools.active = Tool::Place; // the next thing anyone wants to do
        } else c.act("Create " + quoted(name), std::move(commands));
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || escapePressed()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void resizeDialog(const PanelContext& c) {
    ResizeDialog& d = c.state.resize;
    if (!beginDialog("Resize model", d.open)) return;
    const VoxelModel* model = c.world.assets().models.get(d.model);
    if (!model) {
        ImGui::CloseCurrentPopup();
        return ImGui::EndPopup();
    }
    ImGui::Dummy(ImVec2(ImGui::GetFontSize() * 26.0f, 0.0f));
    rowLabel("Model");
    ImGui::Text("%s, now %u x %u x %u", c.world.assets().models.info(d.model)->name.c_str(), model->dims.x, model->dims.y, model->dims.z);
    sizeInput(c, d.dims);
    rowLabel("Change at");
    for (int i = 0; i < 3; ++i) {
        const char axis = "xyz"[i];
        const std::string names[]{std::format("-{} side", axis), std::format("{}: both", axis), std::format("+{} side", axis)};
        ImGui::PushID(i);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.0f);
        if (ImGui::BeginCombo("##side", names[d.sides[i] + 1].c_str())) {
            for (int side = -1; side <= 1; ++side)
                if (ImGui::Selectable(names[side + 1].c_str(), side == d.sides[i])) d.sides[i] = side;
            ImGui::EndCombo();
        }
        ImGui::PopID();
        if (i < 2) ImGui::SameLine();
    }
    const glm::uvec3 wanted(glm::clamp(d.dims, glm::ivec3(1), glm::ivec3(int(kMaxModelDim))));
    if (glm::any(glm::lessThan(wanted, model->dims))) warningText("Voxels outside the new size are deleted. Undo brings them back.");
    ImGui::TextDisabled("The voxels stay where they are in the world.");
    ImGui::Spacing();
    ImGui::BeginDisabled(wanted == model->dims);
    if (ImGui::Button("Resize")) {
        c.act("Resize model", {resizeAt(d.model, model->dims, wanted, d.sides)});
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || escapePressed()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void deleteAssetDialog(const PanelContext& c) {
    DeleteAssetDialog& d = c.state.deleteAsset;
    if (!beginDialog("Delete", d.open)) return;
    const AssetInfo* model = c.world.assets().models.info(d.asset);
    const AssetInfo* material = c.world.assets().materials.info(d.asset);
    if (!model && !material) {
        ImGui::CloseCurrentPopup();
        return ImGui::EndPopup();
    }
    const std::string& name = (model ? model : material)->name;
    if (model) {
        ImGui::Text("%s is used by %zu %s.", quoted(name).c_str(), entitiesUsing(c.world, d.asset).size(), "entities");
        ImGui::TextUnformatted("They stay in the scene, but without a voxel model.");
    } else {
        std::set<Uuid> models;
        for (const PaletteUse use : palettesUsing(c.world, d.asset)) models.insert(use.model);
        ImGui::Text("%s is used by %zu %s.", quoted(name).c_str(), models.size(), "models");
        ImGui::TextUnformatted("Their voxels will show the Default material instead.");
    }
    ImGui::Spacing();
    if (ImGui::Button("Delete")) {
        c.act("Delete " + quoted(name), model ? deleteModel(c.world, d.asset) : deleteMaterial(c.world, d.asset));
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || escapePressed()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

} // namespace

void drawAssetDialogs(const PanelContext& c) {
    newModelDialog(c);
    resizeDialog(c);
    deleteAssetDialog(c);
}

} // namespace vx::editor
