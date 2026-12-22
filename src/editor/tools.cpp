// The viewport tools (design v2 6.4): what a click or a drag on the image does. The renderer says what is
// under the first click; from there on a stroke follows the mouse by itself.
#include "editor/panels.h"
#include "editor/widgets.h"

#include "core/voxel_ops.h"

#include <ImGuizmo.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <set>
#include <tuple>

namespace vx::editor {
namespace {

struct ToolText {
    const char *name, *help;
};
ToolText textOf(Tool tool) {
    switch (tool) {
    case Tool::Select: return {"Select", "Click an entity to select it, and drag the arrows to move it."};
    case Tool::Place: return {"Place", "Click or drag on the selected model to add voxels of the active material."};
    case Tool::Erase: return {"Erase", "Click or drag to remove voxels from the selected model."};
    case Tool::Paint: return {"Paint", "Click or drag to give voxels of the selected model the active material."};
    case Tool::PickMaterial: return {"Pick", "Click a voxel to make its material the active one."};
    }
    return {"", ""};
}

const char* undoName(Tool tool) {
    return tool == Tool::Place ? "Place voxels" : tool == Tool::Erase ? "Erase voxels" : "Paint voxels";
}

struct CellLess {
    bool operator()(glm::ivec3 a, glm::ivec3 b) const { return std::tie(a.z, a.y, a.x) < std::tie(b.z, b.y, b.x); }
};
using Cells = std::set<glm::ivec3, CellLess>;

uint8_t slotAt(const VoxelModel& model, glm::ivec3 cell) {
    return cellAt(model, uint32_t(cell.x), uint32_t(cell.y), uint32_t(cell.z));
}

Ray inModel(const Ray& ray, const PlacedModel& placed) {
    return {ray.origin - placed.origin, ray.direction};
}

// The cell of the stroke's layer under a ray.
std::optional<glm::ivec3> cellOnPlane(const Ray& ray, int axis, float plane, int layer) {
    constexpr float kFarthest = 4096.0f;
    if (ray.direction[axis] == 0.0f) return std::nullopt;
    const float distance = (plane - ray.origin[axis]) / ray.direction[axis];
    if (!(distance > 0.0f && distance < kFarthest)) return std::nullopt;
    glm::ivec3 cell(glm::floor(ray.origin + ray.direction * distance));
    cell[axis] = layer;
    return cell;
}

class Tools {
public:
    Tools(const PanelContext& c, const ViewportImage& image) : c_(c), image_(image), tools_(c.state.tools) {}

    void update() {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const bool clicked = image_.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGuizmo::IsUsing() &&
                             !(tools_.active == Tool::Select && ImGuizmo::IsOver());
        if (clicked) {
            tools_.stroke.reset();
            if (tools_.active == Tool::Select && selectIcon(mouse)) tools_.click.reset();
            else tools_.click = ToolState::Click{{++tools_.lastQuestion, image_.pixelAt(mouse)}, mouse};
        }

        if (const std::optional<PickAnswer>& answer = c_.frame.pick) {
            tools_.hover = answer;
            if (tools_.click && answer->id == tools_.click->question.id) {
                const ToolState::Click click = *tools_.click;
                tools_.click.reset();
                onAnswer(*answer, click.mouse);
            }
        }
        if (tools_.stroke) {
            continueStroke(mouse);
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) tools_.stroke.reset();
        }

        // Keep asking until the answer to a click is there: a frame may be dropped on the way.
        if (tools_.click) c_.out.pick = tools_.click->question;
        else if (image_.hovered) c_.out.pick = PickQuestion{++tools_.lastQuestion, image_.pixelAt(mouse)};
        else tools_.hover.reset();
    }

private:
    // ---- clicks -------------------------------------------------------------------------------

    bool selectIcon(ImVec2 mouse) {
        const float radius = ImGui::GetFontSize() * 0.8f;
        Uuid nearest;
        float distance = radius * radius;
        forEachIcon([&](Uuid id, ImVec2 at) {
            const float d = (at.x - mouse.x) * (at.x - mouse.x) + (at.y - mouse.y) * (at.y - mouse.y);
            if (d < distance) {
                distance = d;
                nearest = id;
            }
        });
        if (nearest.isNull()) return false;
        c_.state.selection = nearest;
        tools_.clicked.reset();
        return true;
    }
    template <class F> void forEachIcon(F&& f) const {
        const entt::registry& registry = c_.world.registry();
        for (const auto [entity, id, transform] : registry.view<const PersistentId, const WorldTransform>(entt::exclude<Disabled, VoxelModelRef>).each()) {
            if (!registry.any_of<PointLight, SunLight, Camera>(entity) || id.value == image_.cameraEntity) continue;
            if (const auto at = image_.onScreen(glm::vec3(transform.worldFromLocal[3]))) f(id.value, *at);
        }
    }

    void onAnswer(const PickAnswer& answer, ImVec2 mouse) {
        const std::optional<PlacedModel> hit = placedModel(c_.world, answer.entity);
        const bool valid = hit && isInside(*hit->model, answer.voxel) && slotAt(*hit->model, answer.voxel) != 0;
        if (tools_.active == Tool::Select) {
            c_.state.selection = valid ? answer.entity : Uuid{};
            tools_.clicked.reset();
        }
        if (tools_.active == Tool::Select || tools_.active == Tool::PickMaterial) {
            if (!valid) return;
            const Uuid material = hit->model->palette[slotAt(*hit->model, answer.voxel)];
            tools_.material = c_.world.assets().materials.get(material) ? material : kDefaultMaterial;
            if (tools_.active == Tool::Select) tools_.clicked = VoxelRef{answer.entity, answer.voxel};
            return;
        }
        beginStroke(valid ? &answer : nullptr, mouse);
    }

    // ---- strokes --------------------------------------------------------------------------------

    void beginStroke(const PickAnswer* answer, ImVec2 mouse) {
        const std::optional<PlacedModel> target = placedModel(c_.world, c_.state.selection);
        if (!target) return c_.notify("Select an entity with a voxel model first. The tools change only the selected one.");
        Stroke stroke{.tool = tools_.active, .entity = c_.state.selection, .gesture = ++c_.state.gesture, .lastMouse = mouse};
        const bool isEmpty = countSolidCells(*target->model) == 0;

        if (answer && answer->entity == c_.state.selection) {
            for (int i = 0; i < 3; ++i)
                if (answer->normal[i] != 0) stroke.axis = i;
            const int side = answer->normal[stroke.axis];
            stroke.lastCell = stroke.tool == Tool::Place ? answer->voxel + answer->normal : answer->voxel;
            stroke.plane = float(answer->voxel[stroke.axis] + (side > 0 ? 1 : 0));
            if (stroke.tool == Tool::Place && !isInside(*target->model, stroke.lastCell))
                return c_.notify("The model ends here.", Notice::Fix::ResizeModel, target->id, answer->normal);
        } else if (stroke.tool == Tool::Place && (isEmpty || !answer)) {
            // Nothing of the model to click on: start on the floor of its box.
            const std::optional<glm::ivec3> cell = cellOnPlane(inModel(image_.rayAt(mouse), *target), 1, 0.0f, 0);
            if (!cell || !isInside(*target->model, *cell)) return c_.notify("Click inside the box of the selected model.");
            stroke.lastCell = *cell;
        } else if (answer) {
            return c_.notify(std::format("That is {}. The tools change only the selected entity, {}.", nameText(answer->entity), nameText(c_.state.selection)));
        } else return;
        stroke.layer = stroke.lastCell[stroke.axis];

        std::vector<Command> commands;
        if (stroke.tool != Tool::Erase) {
            const std::optional<uint8_t> slot = slotFor(c_.world, target->id, tools_.material, commands);
            if (!slot)
                return c_.notify("The palette of this model is full: it already uses 255 materials.", Notice::Fix::RemoveUnusedSlots, target->id);
            stroke.slot = *slot;
        }
        apply(stroke, *target, {stroke.lastCell}, std::move(commands));
        tools_.stroke = stroke;
    }

    void continueStroke(ImVec2 mouse) {
        Stroke& stroke = *tools_.stroke;
        const std::optional<PlacedModel> target = placedModel(c_.world, stroke.entity);
        if (!target) return tools_.stroke.reset();
        if (mouse.x == stroke.lastMouse.x && mouse.y == stroke.lastMouse.y) return;
        const ImVec2 from = std::exchange(stroke.lastMouse, mouse);
        Cells cells;
        if (stroke.tool == Tool::Paint) { // follows the surface
            const float length = std::hypot(mouse.x - from.x, mouse.y - from.y);
            const int steps = std::clamp(int(length / 2.0f), 1, 256);
            for (int i = 1; i <= steps; ++i) {
                const float t = float(i) / float(steps);
                const Ray ray = image_.rayAt({from.x + (mouse.x - from.x) * t, from.y + (mouse.y - from.y) * t});
                if (const auto hit = raycast(*target->model, inModel(ray, *target))) cells.insert(hit->cell);
            }
        } else {
            const std::optional<glm::ivec3> cell = cellOnPlane(inModel(image_.rayAt(mouse), *target), stroke.axis, stroke.plane, stroke.layer);
            if (!cell) return;
            const glm::ivec3 delta = *cell - stroke.lastCell;
            const int steps = std::max({std::abs(delta.x), std::abs(delta.y), std::abs(delta.z), 1});
            for (int i = 1; i <= steps; ++i) // fast movement leaves no gaps
                cells.insert(stroke.lastCell + glm::ivec3(glm::round(glm::vec3(delta) * (float(i) / float(steps)))));
            stroke.lastCell = *cell;
        }
        apply(stroke, *target, cells, {});
    }

    void apply(const Stroke& stroke, const PlacedModel& target, const Cells& cells, std::vector<Command> commands) {
        SetVoxels edit{target.id, {}};
        for (const glm::ivec3 cell : cells) {
            if (!isInside(*target.model, cell)) continue;
            const uint8_t now = slotAt(*target.model, cell);
            const bool wanted = stroke.tool == Tool::Place ? now == 0 : now != 0 && now != stroke.slot;
            if (wanted) edit.runs.push_back({uint16_t(cell.x), uint16_t(cell.y), uint16_t(cell.z), stroke.slot});
        }
        if (edit.runs.empty()) return;
        commands.push_back(std::move(edit));
        c_.out.edits.push_back({undoName(stroke.tool), std::move(commands), stroke.gesture, true});
    }

    std::string nameText(Uuid entity) const { return quoted(nameOf(c_.world.registry(), c_.world.find(entity))); }

public:
    // ---- drawing ----------------------------------------------------------------------------------

    void draw(ImDrawList& list) const {
        forEachIcon([&](Uuid id, ImVec2 at) { drawIcon(list, at, c_.world.find(id), id == c_.state.selection); });

        const std::optional<PlacedModel> selected = placedModel(c_.world, c_.state.selection);
        if (selected) image_.box(list, selected->origin, selected->origin + glm::vec3(selected->model->dims), IM_COL32(255, 170, 40, 200), 1.5f);

        const auto outline = [&](const PlacedModel& placed, glm::ivec3 cell, ImU32 color) {
            const glm::vec3 lo = placed.origin + glm::vec3(cell) - 0.03f;
            image_.box(list, lo, lo + 1.06f, IM_COL32(0, 0, 0, 160), 3.5f);
            image_.box(list, lo, lo + 1.06f, color, 1.5f);
        };
        if (tools_.active == Tool::Select) {
            if (tools_.clicked && tools_.clicked->entity == c_.state.selection && selected && isInside(*selected->model, tools_.clicked->cell))
                outline(*selected, tools_.clicked->cell, IM_COL32(255, 255, 255, 230));
            return;
        }
        // The voxel that a click would change.
        const bool erases = tools_.active == Tool::Erase;
        const ImU32 color = erases ? IM_COL32(255, 90, 80, 255) : IM_COL32(255, 255, 255, 255);
        if (tools_.stroke) {
            if (selected && tools_.stroke->tool != Tool::Paint) outline(*selected, tools_.stroke->lastCell, color);
            return;
        }
        if (!image_.hovered) return;
        const std::optional<PlacedModel> under = tools_.hover ? placedModel(c_.world, tools_.hover->entity) : std::nullopt;
        if (under && (tools_.active == Tool::PickMaterial || tools_.hover->entity == c_.state.selection)) {
            const glm::ivec3 cell = tools_.hover->voxel + (tools_.active == Tool::Place ? tools_.hover->normal : glm::ivec3(0));
            if (isInside(*under->model, cell)) outline(*under, cell, color);
        } else if (selected && tools_.active == Tool::Place && (!under || countSolidCells(*selected->model) == 0)) {
            const auto cell = cellOnPlane(inModel(image_.rayAt(ImGui::GetIO().MousePos), *selected), 1, 0.0f, 0);
            if (cell && isInside(*selected->model, *cell)) outline(*selected, *cell, color);
        }
    }

private:
    void drawIcon(ImDrawList& list, ImVec2 at, Entity entity, bool selected) const {
        const entt::registry& registry = c_.world.registry();
        const float r = ImGui::GetFontSize() * 0.34f;
        const ImU32 back = IM_COL32(20, 20, 24, 190);
        ImU32 color = selected ? IM_COL32(255, 170, 40, 255) : IM_COL32(235, 235, 235, 255);
        list.AddCircleFilled(at, r * 2.1f, back);
        list.AddCircle(at, r * 2.1f, color, 0, selected ? 2.0f : 1.0f);
        if (registry.all_of<Camera>(entity)) {
            list.AddRectFilled({at.x - r * 1.1f, at.y - r * 0.7f}, {at.x + r * 0.4f, at.y + r * 0.7f}, color);
            list.AddTriangleFilled({at.x + r * 0.3f, at.y}, {at.x + r * 1.2f, at.y - r * 0.7f}, {at.x + r * 1.2f, at.y + r * 0.7f}, color);
            return;
        }
        if (const PointLight* light = registry.try_get<PointLight>(entity)) {
            const float strongest = std::max({light->color.r, light->color.g, light->color.b, 1e-6f});
            color = ImGui::ColorConvertFloat4ToU32(toImGui(light->color / strongest));
            list.AddCircleFilled(at, r * 0.9f, color);
            return;
        }
        list.AddCircleFilled(at, r * 0.7f, color); // the sun
        for (int i = 0; i < 8; ++i) {
            const float angle = float(i) * 0.785398f, x = std::cos(angle), y = std::sin(angle);
            list.AddLine({at.x + x * r * 1.05f, at.y + y * r * 1.05f}, {at.x + x * r * 1.6f, at.y + y * r * 1.6f}, color, 1.5f);
        }
    }

    const PanelContext& c_;
    const ViewportImage& image_;
    ToolState& tools_;
};

} // namespace

void drawToolButtons(const PanelContext& c) {
    ToolState& tools = c.state.tools;
    const bool mayUseKeys = !ImGui::GetIO().WantTextInput && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyAlt && !tools.stroke &&
                            !tools.usingGizmo && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    for (std::size_t i = 0; i < kTools.size(); ++i) {
        const ToolText text = textOf(kTools[i]);
        const bool active = tools.active == kTools[i];
        if (!active) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
        const bool pressed = ImGui::Button(text.name);
        if (!active) ImGui::PopStyleColor();
        ImGui::SetItemTooltip("%s\nKey: %d", text.help, int(i) + 1);
        if (pressed || (mayUseKeys && ImGui::IsKeyPressed(ImGuiKey(ImGuiKey_1 + int(i)), false))) {
            tools.active = kTools[i];
            tools.click.reset();
        }
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    }
    const MaterialAsset* material = c.world.assets().materials.get(tools.material);
    if (!material) { // it was deleted
        tools.material = kDefaultMaterial;
        material = c.world.assets().materials.get(tools.material);
    }
    ImGui::SameLine();
    const float size = ImGui::GetFrameHeight();
    ImGui::ColorButton("##active", toImGui(material->albedo), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, {size, size});
    helpTooltip("The active material: Place and Paint use it. Choose another one in the Materials panel, or with Pick.");
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::TextUnformatted(c.world.assets().materials.info(tools.material)->name.c_str());
}

void updateTools(const PanelContext& c, const ViewportImage& image) {
    if (image.hasCamera) Tools(c, image).update();
}

void drawOverlay(const PanelContext& c, const ViewportImage& image) {
    if (!image.hasCamera) return;
    ImDrawList& list = *ImGui::GetWindowDrawList();
    list.PushClipRect(image.min, image.max, true);
    Tools(c, image).draw(list);
    list.PopClipRect();
}

} // namespace vx::editor
