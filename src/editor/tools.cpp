// The viewport tools (ADR-0033): what a click or a drag on the image does. The renderer says what is under
// the first click; from there on a stroke follows the mouse by itself. All cells here are cells of the world.
#include "editor/panels.h"
#include "editor/widgets.h"

#include "core/voxel_ops.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <set>
#include <tuple>

namespace vx::editor {
namespace {

constexpr int kMaxBoxSide = 512;
constexpr int64_t kMaxBoxCells = 256ll * 256 * 256;
constexpr float kFarthest = 4096.0f;
constexpr float kFarthestFloor = 1500.0f; // near the horizon a click could land anywhere

struct ToolText {
    const char *name, *help;
};
ToolText textOf(Tool tool) {
    switch (tool) {
    case Tool::Select: return {"Select", "Click a group or a loose voxel to select it, and drag the arrows to move it.\n"
                                         "Double-click a group to open it: then you can select and change its voxels.\n"
                                         "Ctrl+click adds voxels to the selection."};
    case Tool::Place: return {"Place", "Click or drag anywhere to add voxels of the active material."};
    case Tool::Erase: return {"Erase", "Click or drag to remove voxels."};
    case Tool::Paint: return {"Paint", "Click or drag to give voxels the active material."};
    case Tool::PickMaterial: return {"Pick", "Click a voxel to make its material the active one."};
    case Tool::BoxFill: return {"Box fill", "Drag out a box, with Shift for its height. All of it becomes the active material."};
    case Tool::BoxErase: return {"Box erase", "Drag out a box, with Shift for its depth. All of it is removed."};
    case Tool::SelectBox: return {"Box select", "Drag on the ground around something to select all voxels that stand there, or drag over a\n"
                                                "surface to select its voxels. Shift sets the height or depth, Ctrl adds to the selection,\n"
                                                "or takes away from it if you start on a selected voxel."};
    case Tool::SelectSame: return {"Select same", "Click a voxel to select it with all others that are connected to it and have the same material.\n"
                                                  "Ctrl adds to the selection."};
    }
    return {"", ""};
}

const char* undoName(Tool tool) {
    switch (tool) {
    case Tool::Place: return "Place voxels";
    case Tool::Paint: return "Paint voxels";
    case Tool::BoxFill: return "Fill box";
    case Tool::BoxErase: return "Erase box";
    default: return "Erase voxels";
    }
}
bool isBox(Tool tool) {
    return tool == Tool::BoxFill || tool == Tool::BoxErase || tool == Tool::SelectBox;
}
bool addsVoxels(Tool tool) { // starts next to the clicked voxel, not in it
    return tool == Tool::Place || tool == Tool::BoxFill;
}
bool removesVoxels(Tool tool) {
    return tool == Tool::Erase || tool == Tool::BoxErase;
}

struct CellLess {
    bool operator()(glm::ivec3 a, glm::ivec3 b) const { return std::tie(a.z, a.y, a.x) < std::tie(b.z, b.y, b.x); }
};
using Cells = std::set<glm::ivec3, CellLess>;

struct Place { // what a pixel shows
    PlacedVoxels voxels;
    glm::ivec3 cell{0}, normal{0};
};

// The cell of the stroke's layer under a ray.
std::optional<glm::ivec3> cellOnPlane(const Ray& ray, int axis, float plane, int layer, float farthest = kFarthest) {
    if (ray.direction[axis] == 0.0f) return std::nullopt;
    const float distance = (plane - ray.origin[axis]) / ray.direction[axis];
    if (!(distance > 0.0f && distance < farthest)) return std::nullopt;
    glm::ivec3 cell(glm::floor(ray.origin + ray.direction * distance));
    cell[axis] = layer;
    return cell;
}

// How far along `axis` from `start` the point is that is nearest to the ray.
std::optional<float> distanceAlongAxis(const Ray& ray, int axis, glm::vec3 start) {
    const float along = ray.direction[axis];
    const float across = 1.0f - along * along; // of the unit vectors; 0 = the ray runs along the axis
    if (across < 1e-4f) return std::nullopt;
    const glm::vec3 offset = start - ray.origin;
    return (glm::dot(offset, ray.direction) * along - offset[axis]) / across;
}

class Tools {
public:
    Tools(const PanelContext& c, const ViewportImage& image) : c_(c), image_(image), tools_(c.state.tools) {}

    void update() {
        const ImGuiIO& io = ImGui::GetIO();
        const ImVec2 mouse = io.MousePos;
        if (image_.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !tools_.usingGizmo && !tools_.overGizmo) {
            tools_.stroke.reset();
            if (tools_.active == Tool::Select && selectIcon(mouse)) tools_.click.reset();
            else tools_.click = ToolState::Click{{++tools_.lastQuestion, image_.pixelAt(mouse)}, mouse,
                                                 ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left), io.KeyCtrl};
        }

        if (const std::optional<PickAnswer>& answer = c_.frame.pick) {
            tools_.hover = answer;
            if (tools_.click && answer->id == tools_.click->question.id) {
                const ToolState::Click click = *tools_.click;
                tools_.click.reset();
                onAnswer(placeOf(*answer), click);
            }
        }
        if (tools_.stroke) {
            const bool isReleased = !ImGui::IsMouseDown(ImGuiMouseButton_Left);
            if (!isBox(tools_.stroke->tool)) continueStroke(mouse);
            else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) tools_.stroke.reset();
            else continueBox(mouse, isReleased);
            if (isReleased) tools_.stroke.reset();
        }
        if (!tools_.stroke && tools_.preview) setPreview({});

        // Keep asking until the answer to a click is there: a frame may be dropped on the way.
        if (tools_.click) c_.out.pick = tools_.click->question;
        else if (image_.hovered) c_.out.pick = PickQuestion{++tools_.lastQuestion, image_.pixelAt(mouse)};
        else tools_.hover.reset();
    }

private:
    // ---- clicks -------------------------------------------------------------------------------

    // The answer is some frames old: the voxel may be gone.
    std::optional<Place> placeOf(const PickAnswer& answer) const {
        const std::optional<PlacedVoxels> voxels = placedVoxels(c_.world, answer.entity);
        if (!voxels || cellAt(*voxels->voxels, answer.voxel) == 0) return std::nullopt;
        return Place{*voxels, answer.voxel + voxels->origin, answer.normal};
    }
    Uuid materialAt(const Place& place) const {
        const VoxelModel& model = *place.voxels.voxels;
        const Uuid material = model.palette[cellAt(model, place.cell - place.voxels.origin)];
        return c_.world.assets().materials.get(material) ? material : kDefaultMaterial;
    }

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
        selectEntity(c_, nearest);
        return true;
    }
    template <class F> void forEachIcon(F&& f) const {
        const entt::registry& registry = c_.world.registry();
        for (const auto [entity, id, transform] : registry.view<const PersistentId, const WorldTransform>(entt::exclude<Hidden, VoxelModelRef>).each()) {
            if (!registry.any_of<PointLight, SunLight, Camera>(entity) || id.value == image_.cameraEntity) continue;
            glm::vec3 place(transform.worldFromLocal[3]);
            if (registry.all_of<SunLight>(entity)) // in the sky, where the light comes from
                place = glm::vec3(image_.worldFromCamera[3]) + glm::normalize(glm::vec3(transform.worldFromLocal[2])) * 1000.0f;
            const auto at = image_.onScreen(place);
            if (at && at->x >= image_.min.x && at->x <= image_.max.x && at->y >= image_.min.y && at->y <= image_.max.y) f(id.value, *at);
        }
    }

    void onAnswer(const std::optional<Place>& place, const ToolState::Click& click) {
        if (tools_.active == Tool::Select) return select(place, click);
        if (tools_.active == Tool::SelectSame) return selectSame(place, click);
        if (tools_.active != Tool::PickMaterial) return beginStroke(place, click);
        if (place) tools_.material = materialAt(*place);
    }

    void select(const std::optional<Place>& place, const ToolState::Click& click) {
        Editor::State& state = c_.state;
        if (!place) { // the sky
            if (click.withCtrl) return;
            selectEntity(c_, {});
            state.openGroup = {};
            return;
        }
        const Uuid hit = place->voxels.entity;
        if (hit == home(state)) {
            CellSet cells;
            cells.add(place->cell - place->voxels.origin);
            return combine(hit, std::move(cells), !click.withCtrl ? Combine::Replace : isSelected(*place) ? Combine::Remove : Combine::Add);
        }
        Uuid group = groupToSelect(c_.world, hit, state.openGroup);
        if (click.withCtrl && hasSelectedVoxels(state)) { // a place for the selected voxels
            if (group.isNull()) group = groupToSelect(c_.world, hit, {});
            if (isBelow(c_.world, state.openGroup, group)) group = hit;
            return selectEntity(c_, group, true);
        }
        if (group.isNull()) { // it is outside of the open group
            state.openGroup = {};
            return select(place, click);
        }
        if (click.isDouble) openGroup(c_, group);
        else selectEntity(c_, group);
    }

    void selectSame(const std::optional<Place>& place, const ToolState::Click& click) {
        const Uuid entity = home(c_.state);
        if (!place) return combine(entity, {}, click.withCtrl ? Combine::Add : Combine::Replace);
        if (place->voxels.entity != entity) return explainOwner(place->voxels.entity);
        const VoxelModel& model = *place->voxels.voxels;
        const glm::ivec3 cell = place->cell - place->voxels.origin;
        CellSet cells = tools_.connected      ? connectedCells(model, cell, tools_.sameMaterial)
                        : tools_.sameMaterial ? cellsWithSlot(model, cellAt(model, cell))
                                              : solidCells(model, *solidBounds(model));
        combine(entity, std::move(cells), !click.withCtrl ? Combine::Replace : isSelected(*place) ? Combine::Remove : Combine::Add);
    }

    bool isSelected(const Place& place) const {
        return tools_.selected.entity == place.voxels.entity && tools_.selected.cells.contains(place.cell - place.voxels.origin);
    }
    CellSet combined(Uuid entity, CellSet cells, Combine how) const {
        if (how == Combine::Replace || tools_.selected.entity != entity) return how == Combine::Remove ? CellSet{} : cells;
        CellSet all = tools_.selected.cells;
        if (how == Combine::Add) all.add(cells);
        else all.remove(cells);
        return all;
    }
    void combine(Uuid entity, CellSet cells, Combine how) { selectVoxels(c_, entity, combined(entity, std::move(cells), how), how != Combine::Replace); }
    void setPreview(std::optional<CellSet> preview) {
        tools_.preview = std::move(preview);
        ++tools_.selected.revision;
    }

    // Why something that is in view cannot be selected or changed at the moment.
    void explainOwner(Uuid entity) const {
        const Uuid open = c_.state.openGroup;
        if (!open.isNull()) return c_.notify(std::format("That is not in the open group {}. Leave it first: Esc, or Done above the image.", nameText(open)));
        Uuid group = groupToSelect(c_.world, entity, {});
        if (group.isNull()) group = entity;
        c_.notify(std::format("That is in the group {}. Double-click it with Select to open it, or ungroup it.", nameText(group)));
    }

    // ---- strokes --------------------------------------------------------------------------------

    void beginStroke(const std::optional<Place>& place, const ToolState::Click& click) {
        Stroke stroke{.tool = tools_.active, .gesture = ++c_.state.gesture, .lastMouse = click.mouse};
        if (place) {
            if (place->normal == glm::ivec3(0)) return; // the camera is inside this voxel
            for (int i = 0; i < 3; ++i)
                if (place->normal[i] != 0) stroke.axis = i;
            stroke.side = place->normal[stroke.axis];
            stroke.lastCell = addsVoxels(stroke.tool) ? place->cell + place->normal : place->cell;
            stroke.plane = float(place->cell[stroke.axis] + (stroke.side > 0 ? 1 : 0));
        } else if (addsVoxels(stroke.tool) || stroke.tool == Tool::SelectBox) { // nothing to click on: use the floor
            const std::optional<glm::ivec3> cell = cellOnFloor(click.mouse);
            if (!cell) return;
            stroke.lastCell = *cell;
        } else return;
        stroke.layer = stroke.lastCell[stroke.axis];
        stroke.firstCell = stroke.lastCell;

        if (addsVoxels(stroke.tool) && isHidden(home(c_.state)))
            return c_.notify(c_.state.openGroup.isNull() ? "The loose voxels are hidden. Show them in the Scene panel to add more."
                                                         : "The open group is hidden. Show it in the Scene panel to add voxels.");
        if (stroke.tool == Tool::Erase || stroke.tool == Tool::Paint) {
            const Uuid entity = place->voxels.entity;
            if (!mayChange(entity)) return explainOwner(entity);
            if (const std::size_t copies = linkedCopies(c_.world, entity); copies > 0 && entity != c_.state.openGroup)
                c_.notify(std::format("{} has {} linked {}, which {} too.", nameText(entity), copies, copies == 1 ? "copy" : "copies", copies == 1 ? "changes" : "change"));
        }
        if (stroke.tool == Tool::SelectBox) {
            stroke.combine = !click.withCtrl ? Combine::Replace : place && isSelected(*place) ? Combine::Remove : Combine::Add;
            setPreview(combined(home(c_.state), cellsToSelect(stroke), stroke.combine));
        }
        if (stroke.tool == Tool::Paint) paint({raycast(visible(), image_.rayAt(click.mouse))}, stroke);
        else if (!isBox(stroke.tool)) apply(stroke, {stroke.lastCell});
        tools_.stroke = std::move(stroke);
    }

    // Shows the box while it is dragged out; something happens when the button is released.
    void continueBox(ImVec2 mouse, bool isReleased) {
        Stroke& stroke = *tools_.stroke;
        if (mouse.x != stroke.lastMouse.x || mouse.y != stroke.lastMouse.y) {
            stroke.lastMouse = mouse;
            const Stroke before = stroke;
            const Ray ray = image_.rayAt(mouse);
            const glm::ivec3 lo = stroke.firstCell - (kMaxBoxSide - 1), hi = stroke.firstCell + (kMaxBoxSide - 1);
            if (ImGui::GetIO().KeyShift) { // the mouse moves the end of the box along the third axis
                glm::vec3 start = glm::vec3(stroke.lastCell) + 0.5f;
                start[stroke.axis] = stroke.plane;
                if (const auto distance = distanceAlongAxis(ray, stroke.axis, start)) {
                    const int moved = std::clamp(int(std::lround(*distance)), 1 - kMaxBoxSide, kMaxBoxSide - 1);
                    if (stroke.tool == Tool::SelectBox) stroke.depth = moved * stroke.side;
                    else stroke.lastCell[stroke.axis] = stroke.layer + moved;
                }
            } else {
                // At the height of that end, so that it stays under the mouse when Shift is released.
                const int layer = stroke.lastCell[stroke.axis];
                const float plane = stroke.plane + float(stroke.tool == Tool::SelectBox ? stroke.depth * stroke.side : layer - stroke.layer);
                if (const auto cell = cellOnPlane(ray, stroke.axis, plane, layer)) stroke.lastCell = glm::clamp(*cell, lo, hi);
            }
            if (stroke.tool == Tool::SelectBox && (stroke.lastCell != before.lastCell || stroke.depth != before.depth))
                setPreview(combined(home(c_.state), cellsToSelect(stroke), stroke.combine));
        }
        if (!isReleased) return;
        const CellBox box = boxOf(stroke);
        if (stroke.tool == Tool::SelectBox) {
            const CellSet found = cellsToSelect(stroke);
            if (found.empty())
                if (const Uuid owner = firstOwnerIn(rangeOf(stroke, false)); !owner.isNull()) explainOwner(owner);
            combine(home(c_.state), found, stroke.combine);
            return;
        }
        const glm::ivec3 size = box.size();
        VoxelChanges changes(c_.world);
        if (stroke.tool == Tool::BoxErase) {
            for (const PlacedVoxels& placed : visible()) {
                if (!mayChange(placed.entity)) continue;
                solidCells(*placed.voxels, {box.lo - placed.origin, box.hi - placed.origin}).forEachRun([&](glm::ivec3 cell, int length) {
                    changes.erase(placed.entity, cell + placed.origin, length);
                });
            }
        } else if (int64_t(size.x) * size.y * size.z > kMaxBoxCells) {
            return c_.notify("That box is too large. It can have at most 16 million voxels, such as 256 x 256 x 256.");
        } else {
            for (int z = box.lo.z; z < box.hi.z; ++z)
                for (int y = box.lo.y; y < box.hi.y; ++y)
                    if (!changes.set(home(c_.state), {box.lo.x, y, z}, tools_.material, size.x)) return complain(changes);
        }
        commit(changes, stroke);
    }

    static CellBox boxOf(const Stroke& stroke) {
        return {glm::min(stroke.firstCell, stroke.lastCell), glm::max(stroke.firstCell, stroke.lastCell) + 1};
    }
    // Box select, in cells of the world: the layers that were asked for, or all above the face, or the one below it.
    static CellBox rangeOf(const Stroke& stroke, bool below) {
        CellBox box = boxOf(stroke);
        const int face = int(stroke.plane), layers = stroke.depth != 0 ? stroke.depth : below ? -1 : 4 * kReach;
        const int end = face + layers * stroke.side;
        box.lo[stroke.axis] = std::min(face, end);
        box.hi[stroke.axis] = std::max(face, end);
        return box;
    }
    CellSet cellsToSelect(const Stroke& stroke) const {
        const std::optional<PlacedVoxels> own = placedVoxels(c_.world, home(c_.state));
        if (!own || isHidden(own->entity)) return {};
        for (const bool below : {false, true}) {
            const CellBox box = rangeOf(stroke, below);
            CellSet cells = solidCells(*own->voxels, {box.lo - own->origin, box.hi - own->origin});
            if (!cells.empty() || stroke.depth != 0) return cells;
            if (!firstOwnerIn(box).isNull()) return {}; // something stands there, but it is in another group
        }
        return {};
    }
    Uuid firstOwnerIn(const CellBox& box) const {
        for (const PlacedVoxels& placed : visible())
            if (placed.entity != home(c_.state) && !solidCells(*placed.voxels, {box.lo - placed.origin, box.hi - placed.origin}).empty()) return placed.entity;
        return {};
    }

    void continueStroke(ImVec2 mouse) {
        Stroke& stroke = *tools_.stroke;
        if (mouse.x == stroke.lastMouse.x && mouse.y == stroke.lastMouse.y) return;
        const ImVec2 from = std::exchange(stroke.lastMouse, mouse);
        if (stroke.tool == Tool::Paint) { // follows the surface
            const float length = std::hypot(mouse.x - from.x, mouse.y - from.y);
            const int steps = std::clamp(int(length / 2.0f), 1, 256);
            std::vector<std::optional<SceneHit>> hits;
            const std::vector<PlacedVoxels> all = visible();
            for (int i = 1; i <= steps; ++i) {
                const float t = float(i) / float(steps);
                hits.push_back(raycast(all, image_.rayAt({from.x + (mouse.x - from.x) * t, from.y + (mouse.y - from.y) * t})));
            }
            return paint(hits, stroke);
        }
        const std::optional<glm::ivec3> cell = cellOnPlane(image_.rayAt(mouse), stroke.axis, stroke.plane, stroke.layer);
        if (!cell) return;
        const glm::ivec3 delta = *cell - stroke.lastCell;
        const int steps = std::max({std::abs(delta.x), std::abs(delta.y), std::abs(delta.z)});
        if (steps == 0) return;
        Cells cells;
        for (int i = 1; i <= std::min(steps, kMaxBoxSide); ++i) // fast movement leaves no gaps
            cells.insert(stroke.lastCell + glm::ivec3(glm::round(glm::vec3(delta) * (float(i) / float(steps)))));
        stroke.lastCell = *cell;
        apply(stroke, cells);
    }

    // Place and Erase.
    void apply(Stroke& stroke, const Cells& cells) {
        const std::vector<PlacedVoxels> all = visible();
        VoxelChanges changes(c_.world);
        for (const glm::ivec3 cell : cells) {
            if (stroke.visited.contains(cell)) continue;
            stroke.visited.add(cell);
            const PlacedVoxels* seen = seenAt(all, cell);
            if (stroke.tool == Tool::Place) {
                if (!seen && !changes.set(home(c_.state), cell, tools_.material)) return complain(changes);
            } else if (seen && mayChange(seen->entity)) changes.erase(seen->entity, cell);
        }
        commit(changes, stroke);
    }
    void paint(const std::vector<std::optional<SceneHit>>& hits, const Stroke& stroke) {
        VoxelChanges changes(c_.world);
        Cells done;
        for (const std::optional<SceneHit>& hit : hits) {
            if (!hit || !mayChange(hit->entity) || !done.insert(hit->cell).second) continue;
            const PlacedVoxels placed = *placedVoxels(c_.world, hit->entity);
            if (materialAt({placed, hit->cell, {}}) == tools_.material) continue;
            if (!changes.set(hit->entity, hit->cell, tools_.material)) return complain(changes);
        }
        commit(changes, stroke);
    }
    void commit(VoxelChanges& changes, const Stroke& stroke) {
        if (!changes.empty()) c_.out.edits.push_back({undoName(stroke.tool), changes.take(), stroke.gesture, true});
    }
    void complain(const VoxelChanges& changes) const { c_.notify("Not possible: " + changes.problem() + "."); }

    // ---- questions about the world ----------------------------------------------------------------

    std::vector<PlacedVoxels> visible() const { return visibleVoxels(c_.world, c_.state.openGroup); }
    bool mayChange(Uuid entity) const { return c_.state.openGroup.isNull() || entity == c_.state.openGroup; }
    bool isHidden(Uuid entity) const { return c_.world.registry().all_of<Hidden>(c_.world.find(entity)); }
    std::optional<glm::ivec3> cellOnFloor(ImVec2 mouse) const { return cellOnPlane(image_.rayAt(mouse), 1, 0.0f, 0, kFarthestFloor); }
    std::string nameText(Uuid entity) const { return quoted(nameOf(c_.world.registry(), c_.world.find(entity))); }

public:
    // ---- drawing ----------------------------------------------------------------------------------

    void draw(ImDrawList& list) const {
        forEachIcon([&](Uuid id, ImVec2 at) { drawIcon(list, at, c_.world.find(id), id == c_.state.selection); });

        const auto outline = [&](CellBox box, ImU32 color, float thickness = 1.5f) {
            const glm::vec3 lo = glm::vec3(box.lo) - 0.03f, hi = glm::vec3(box.hi) + 0.03f;
            image_.box(list, lo, hi, IM_COL32(0, 0, 0, 160), thickness + 2.0f);
            image_.box(list, lo, hi, color, thickness);
        };
        const auto cellBox = [](glm::ivec3 cell) { return CellBox{cell, cell + 1}; };
        const Uuid open = c_.state.openGroup;
        if (!open.isNull())
            if (const auto box = boundsOf(c_.world, open)) image_.box(list, box->lo, box->hi, IM_COL32(110, 190, 255, 170), 1.5f);
        if (!c_.state.selection.isNull())
            if (const auto box = boundsOf(c_.world, c_.state.selection)) image_.box(list, box->lo, box->hi, IM_COL32(255, 170, 40, 220), 1.5f);

        if (tools_.shift) { // where the selected voxels are going
            const std::optional<PlacedVoxels> placed = placedVoxels(c_.world, tools_.selected.entity);
            const std::optional<CellBox> box = tools_.selected.cells.bounds();
            if (placed && box) outline({box->lo + placed->origin + *tools_.shift, box->hi + placed->origin + *tools_.shift}, IM_COL32(255, 170, 40, 255));
            drawLabel(list, std::format("{:+}, {:+}, {:+}", tools_.shift->x, tools_.shift->y, tools_.shift->z));
            return;
        }

        const ImU32 color = removesVoxels(tools_.active) ? IM_COL32(255, 90, 80, 255) : IM_COL32(255, 255, 255, 255);
        if (tools_.stroke) {
            const Stroke& stroke = *tools_.stroke;
            if (stroke.tool == Tool::Paint) return;
            if (!isBox(stroke.tool)) return outline(cellBox(stroke.lastCell), color);
            drawBox(list, stroke, outline, color);
            return;
        }
        if (!image_.hovered || tools_.overGizmo || tools_.usingGizmo) return;
        const std::optional<Place> under = tools_.hover ? placeOf(*tools_.hover) : std::nullopt;
        if (tools_.active == Tool::Select) { // what a click would select
            if (!under) return;
            if (under->voxels.entity == home(c_.state)) return outline(cellBox(under->cell), IM_COL32(255, 255, 255, 200));
            const Uuid group = groupToSelect(c_.world, under->voxels.entity, open);
            if (group.isNull() || group == c_.state.selection) return;
            if (const auto box = boundsOf(c_.world, group)) image_.box(list, box->lo, box->hi, IM_COL32(255, 255, 255, 110), 1.5f);
            return;
        }
        if (under) { // the voxel that a click would change
            const bool isPossible = tools_.active == Tool::Erase || tools_.active == Tool::Paint ? mayChange(under->voxels.entity)
                                    : tools_.active == Tool::SelectSame                         ? under->voxels.entity == home(c_.state)
                                                                                                : true;
            if (isPossible) outline(cellBox(addsVoxels(tools_.active) ? under->cell + under->normal : under->cell), color);
        } else if (addsVoxels(tools_.active)) {
            if (const auto cell = cellOnFloor(ImGui::GetIO().MousePos)) {
                drawFloor(list, *cell);
                outline(cellBox(*cell), color);
            }
        }
    }

private:
    template <class Outline> void drawBox(ImDrawList& list, const Stroke& stroke, Outline&& outline, ImU32 color) const {
        CellBox box = boxOf(stroke);
        const int u = stroke.axis == 0 ? 2 : 0, v = stroke.axis == 1 ? 2 : 1; // the sides of the clicked face
        const glm::ivec3 size = box.size();
        if (stroke.tool != Tool::SelectBox) {
            outline(box, color);
            const bool tooLarge = stroke.tool == Tool::BoxFill && int64_t(size.x) * size.y * size.z > kMaxBoxCells;
            drawLabel(list, std::format("{} x {} x {}{}   Shift: {}", size.x, size.y, size.z, tooLarge ? ", too large" : "", !addsVoxels(stroke.tool) ? "depth" : stroke.axis == 1 ? "height" : "thickness"));
            return;
        }
        if (stroke.depth != 0) box = rangeOf(stroke, false);
        else box.lo[stroke.axis] = box.hi[stroke.axis] = int(stroke.plane);
        outline(box, stroke.combine == Combine::Remove ? IM_COL32(255, 90, 80, 255) : color);
        const std::string height = stroke.depth > 0 ? std::format(" x {} up", stroke.depth) : stroke.depth < 0 ? std::format(" x {} deep", -stroke.depth) : "";
        const char* sign = stroke.combine == Combine::Add ? "+ " : stroke.combine == Combine::Remove ? "- " : "";
        drawLabel(list, std::format("{}{} x {}{}, {} selected   Shift: height or depth", sign, size[u], size[v], height, tools_.preview ? tools_.preview->count() : 0));
    }
    void drawFloor(ImDrawList& list, glm::ivec3 cell) const { // some lines around the mouse, so that the floor can be seen
        constexpr int kLines = 8;
        for (int i = -kLines; i <= kLines + 1; ++i) {
            const float x = float(cell.x + i), z = float(cell.z + i);
            image_.line(list, {x, 0, float(cell.z - kLines)}, {x, 0, float(cell.z + kLines + 1)}, IM_COL32(255, 255, 255, 45), 1.0f);
            image_.line(list, {float(cell.x - kLines), 0, z}, {float(cell.x + kLines + 1), 0, z}, IM_COL32(255, 255, 255, 45), 1.0f);
        }
    }
    void drawLabel(ImDrawList& list, const std::string& text) const { // next to the mouse, inside the image
        const float em = ImGui::GetFontSize();
        const ImVec2 mouse = ImGui::GetIO().MousePos, size = ImGui::CalcTextSize(text.c_str());
        const ImVec2 at(std::max(image_.min.x + em * 0.35f, std::min(mouse.x + em, image_.max.x - size.x - em * 0.5f)),
                        std::min(mouse.y + em, image_.max.y - size.y - em * 0.4f));
        list.AddRectFilled({at.x - em * 0.35f, at.y - em * 0.2f}, {at.x + size.x + em * 0.35f, at.y + size.y + em * 0.2f}, IM_COL32(20, 20, 24, 210), 3.0f);
        list.AddText(at, IM_COL32(235, 235, 235, 255), text.c_str());
    }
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
    helpTooltip("The active material: Place, Paint and Box fill use it. Choose another one in the Materials panel, or with Pick.");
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
