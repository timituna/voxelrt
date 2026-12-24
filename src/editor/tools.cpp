// The viewport tools (design v2.5 3 and 4): what a click or a drag on the image does. The renderer says what is
// under the first click; from there on a stroke follows the mouse by itself. Cells are those of the world.
#include "editor/panels.h"
#include "editor/widgets.h"

#include "core/volume_draft.h"
#include "core/voxel_ops.h"
#include "core/water.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <set>
#include <tuple>

namespace vx::editor {
namespace {

constexpr float kFarthest = 8192.0f;
constexpr float kFarthestFloor = 1500.0f; // near the horizon a click could land anywhere
constexpr int64_t kMaxBoxChunks = 16384;  // such as 1024 x 512 x 1024 voxels
constexpr const char* kOutside = "The world ends there: it is 8192 x 8192 voxels large and 2048 high.";

struct ToolText {
    const char *name, *help;
};
ToolText textOf(Tool tool) {
    switch (tool) {
    case Tool::Select: return {"Select", "Click a voxel or a group to select it, and drag the arrows to move it.\n"
                                         "Shift+click adds to the selection, Alt+click removes from it.\n"
                                         "Double-click a group to open it: then you can change what is inside. Esc closes it."};
    case Tool::Place: return {"Place", "Click or drag on any surface to add voxels of the active material."};
    case Tool::Erase: return {"Erase", "Click or drag to remove voxels. Closed groups are protected."};
    case Tool::Paint: return {"Paint", "Click or drag to give voxels the active material. Closed groups are protected."};
    case Tool::PickMaterial: return {"Pick", "Click a voxel to make its material the active one."};
    case Tool::BoxFill: return {"Box fill", "Drag a rectangle on a surface, then move the mouse to set the height and click.\n"
                                            "Fills the empty places in the box with the active material."};
    case Tool::BoxErase: return {"Box erase", "Drag a rectangle on a surface, then move the mouse to set the depth and click.\n"
                                              "Closed groups are protected."};
    case Tool::BoxSelect: return {"Box select", "Drag a rectangle on a surface, then move the mouse to set the height or depth and click.\n"
                                                "Selects the voxels in the box, and groups that are completely inside.\n"
                                                "Shift adds to the selection, Alt removes from it."};
    case Tool::BrushSelect: return {"Brush select", "Paint over voxels to select them.\nShift adds to the selection, Alt removes from it."};
    case Tool::Connected: return {"Connected", "Click a voxel to select it with everything that touches it, optionally only of the same material.\n"
                                               "Shift adds to the selection, Alt removes from it."};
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
    return tool == Tool::BoxFill || tool == Tool::BoxErase || tool == Tool::BoxSelect;
}
bool addsVoxels(Tool tool) { // starts next to the clicked voxel, not in it
    return tool == Tool::Place || tool == Tool::BoxFill;
}

struct CellLess {
    bool operator()(glm::ivec3 a, glm::ivec3 b) const { return std::tie(a.z, a.y, a.x) < std::tie(b.z, b.y, b.x); }
};
using Cells = std::set<glm::ivec3, CellLess>;

struct Place { // what a pixel shows
    Uuid entity; // the group, or the loose voxels
    glm::ivec3 cell{0}, normal{0};
    MaterialNumber material = kAir;
};

std::optional<glm::vec3> pointOnPlane(const Ray& ray, int axis, float plane, float farthest) {
    if (ray.direction[axis] == 0.0f) return std::nullopt;
    const float distance = (plane - ray.origin[axis]) / ray.direction[axis];
    if (!(distance > 0.0f && distance < farthest)) return std::nullopt;
    return ray.origin + ray.direction * distance;
}
// The cell of the stroke's layer under a ray.
std::optional<glm::ivec3> cellOnPlane(const Ray& ray, int axis, float plane, int layer, float farthest = kFarthest) {
    const std::optional<glm::vec3> point = pointOnPlane(ray, axis, plane, farthest);
    if (!point) return std::nullopt;
    glm::ivec3 cell(glm::floor(*point));
    cell[axis] = layer;
    return cell;
}
std::optional<glm::ivec3> cellOnFloor(const Ray& ray) {
    return cellOnPlane(ray, 1, 0.0f, 0, kFarthestFloor);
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
    Tools(const PanelContext& c, const ViewportImage& image) : c_(c), image_(image), tools_(c.state.tools), level_(c.level()) {}

    void update() {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const bool isClicked = image_.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !tools_.usingGizmo && !tools_.overGizmo;
        const bool endsBox = isClicked && tools_.stroke && tools_.stroke->setsDepth;
        if (isClicked && !endsBox) {
            const bool isDouble = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            tools_.stroke.reset();
            if (tools_.active == Tool::Select && clickIcon(mouse, isDouble)) tools_.click.reset();
            else tools_.click = ToolState::Click{{++tools_.lastQuestion, image_.pixelAt(mouse)}, mouse, isDouble, combineByKeys()};
        }

        if (const std::optional<PickAnswer>& answer = c_.frame.pick) {
            tools_.hover = answer;
            if (tools_.click && answer->id == tools_.click->question.id) {
                const ToolState::Click click = *tools_.click;
                tools_.click.reset();
                onAnswer(placeOf(*answer), click);
            }
        }
        if (tools_.stroke && !continueStroke(*tools_.stroke, mouse, endsBox)) tools_.stroke.reset();

        // Keep asking until the answer to a click is there: a frame may be dropped on the way.
        if (tools_.click) c_.out.pick = tools_.click->question;
        else if (image_.hovered) c_.out.pick = PickQuestion{++tools_.lastQuestion, image_.pixelAt(mouse)};
        else tools_.hover.reset();
    }

    // While the scene runs, a click only says what the inspector shows.
    void updateInPlay() {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        if (image_.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (clickIcon(mouse, false)) tools_.click.reset();
            else tools_.click = ToolState::Click{{++tools_.lastQuestion, image_.pixelAt(mouse)}, mouse, false, Combine::Replace};
        }
        if (const std::optional<PickAnswer>& answer = c_.frame.pick; answer && tools_.click && answer->id == tools_.click->question.id) {
            tools_.click.reset();
            const Uuid member = answer->hit ? memberWith(c_.world, level_, answer->entity) : Uuid{};
            if (member.isNull()) deselect(c_);
            else selectEntity(c_, member);
        }
        if (tools_.click) c_.out.pick = tools_.click->question;
    }
    // The box of a selected character: what bumps into things (design v3 7.2).
    void drawCharacterBoxes(ImDrawList& list) const {
        const entt::registry& registry = c_.world.registry();
        for (const Uuid id : c_.state.selection.entities) {
            const Entity entity = c_.world.find(id);
            const Character* const character = entity == entt::null ? nullptr : registry.try_get<Character>(entity);
            const GroupRef* const group = character ? registry.try_get<GroupRef>(entity) : nullptr;
            const VoxelVolume* const own = group ? c_.world.volume(group->definition) : nullptr;
            const std::optional<CellBox> bounds = own ? solidBounds(*own) : std::nullopt;
            if (!bounds) continue;
            const glm::vec3 middle = glm::vec3(bounds->lo + bounds->hi) * 0.5f; // as vx_play puts it
            const glm::vec3 foot(registry.get<WorldTransform>(entity).worldFromLocal * glm::vec4(middle.x, float(bounds->lo.y), middle.z, 1.0f));
            const float half = character->width * 0.5f;
            image_.box(list, foot - glm::vec3(half, 0.0f, half), foot + glm::vec3(half, character->height, half), IM_COL32(110, 230, 140, 230), 1.5f, glm::mat4(1.0f));
        }
    }
    // The area of selected water.
    void drawWaterAreas(ImDrawList& list) const {
        for (const Uuid id : c_.state.selection.entities) {
            const Entity entity = c_.world.find(id);
            const WaterSurface* const water = entity == entt::null ? nullptr : c_.world.registry().try_get<WaterSurface>(entity);
            if (water) image_.box(list, water->corner, water->corner + glm::ivec3(water->size.x, int(water->water.depth), water->size.y), IM_COL32(90, 180, 255, 230), 1.5f, glm::mat4(1.0f));
        }
    }
    // Where a selected spotlight shines, which nothing else shows.
    void drawCones(ImDrawList& list) const {
        const entt::registry& registry = c_.world.registry();
        for (const Uuid id : c_.state.selection.entities) {
            const Entity entity = c_.world.find(id);
            if (entity == entt::null || !registry.all_of<SpotLight, WorldTransform>(entity)) continue;
            const SpotLight& spot = registry.get<SpotLight>(entity);
            const glm::mat4& pose = registry.get<WorldTransform>(entity).worldFromLocal;
            const float distance = std::min(spot.range, 60.0f), radius = distance * std::tan(std::min(spot.outerAngle, glm::radians(80.0f)));
            const auto place = [&](int i) {
                const float angle = float(i) * glm::two_pi<float>() / 24.0f;
                return glm::vec3(pose * glm::vec4(radius * std::cos(angle), radius * std::sin(angle), -distance, 1.0f));
            };
            constexpr ImU32 kConeColor = IM_COL32(255, 205, 70, 200);
            for (int i = 0; i < 24; ++i) {
                image_.line(list, place(i), place(i + 1), kConeColor, 1.5f);
                if (i % 6 == 0) image_.line(list, glm::vec3(pose[3]), place(i), kConeColor, 1.0f);
            }
        }
    }
    // Where selected emitters make particles, and where these go.
    void drawEmitters(ImDrawList& list) const {
        const entt::registry& registry = c_.world.registry();
        for (const Uuid id : c_.state.selection.entities) {
            const Entity entity = c_.world.find(id);
            if (entity == entt::null || !registry.all_of<ParticleEmitter, WorldTransform>(entity)) continue;
            const ParticleEmitter& emitter = registry.get<ParticleEmitter>(entity);
            if (emitter.source == ParticleSource::Shore) continue;
            const glm::mat4& pose = registry.get<WorldTransform>(entity).worldFromLocal;
            constexpr ImU32 kEmitterColor = IM_COL32(150, 230, 170, 220);
            if (emitter.source == ParticleSource::Box) image_.box(list, -glm::abs(emitter.boxSize) * 0.5f, glm::abs(emitter.boxSize) * 0.5f, kEmitterColor, 1.5f, pose);
            const float length = glm::length(emitter.direction);
            const glm::vec3 direction = length > 1e-6f ? glm::mat3(pose) * emitter.direction / length : glm::vec3(0, 1, 0), from(pose[3]);
            image_.line(list, from, from + direction * std::clamp(emitter.speed * 0.25f, 3.0f, 30.0f), kEmitterColor, 2.0f);
        }
    }
    void drawInPlay(ImDrawList& list) const {
        const entt::registry& registry = c_.world.registry();
        if (c_.frame.play == PlayState::Paused) forEachIcon([&](Uuid id, ImVec2 at) { drawIcon(list, at, c_.world.find(id), c_.state.selection.contains(id)); });
        if (c_.state.selection.entities.empty()) return;
        drawCones(list);
        drawCharacterBoxes(list);
        drawWaterAreas(list);
        drawEmitters(list);
        const Entity selected = c_.world.find(c_.state.selection.entities[0]);
        const TreeNode* node = registry.try_get<TreeNode>(selected);
        if (!node) return;
        const std::vector<SceneTree::Node>& nodes = c_.world.tree().nodes;
        constexpr uint32_t kMostOutlines = 200;
        for (uint32_t i = node->index; i < std::min(nodes[node->index].end, node->index + kMostOutlines); ++i) { // with everything in it
            const GroupRef* ref = registry.try_get<GroupRef>(nodes[i].entity);
            const VoxelVolume* volume = ref ? c_.world.volume(ref->definition) : nullptr;
            const std::optional<CellBox> box = volume ? solidBounds(*volume) : std::nullopt;
            if (box) image_.box(list, box->lo, box->hi, IM_COL32(255, 170, 40, 220), 1.5f, registry.get<WorldTransform>(nodes[i].entity).worldFromLocal);
        }
    }

private:
    // ---- clicks -------------------------------------------------------------------------------

    // The answer is some frames old: the voxel may be gone.
    std::optional<Place> placeOf(const PickAnswer& answer) const {
        if (!answer.hit) return std::nullopt;
        Place place{answer.entity, answer.cell, answer.normal};
        const Entity water = answer.entity.isNull() ? Entity{entt::null} : c_.world.find(answer.entity);
        if (water != entt::null && c_.world.registry().all_of<Water>(water)) {
            if (tools_.active == Tool::Select) {
                place.material = c_.world.materialNumber(c_.world.registry().get<Water>(water).material);
                return place;
            }
            // The other tools are about voxels: they reach through the water.
            const ImVec2 at{image_.min.x + (float(answer.pixel.x) + 0.5f) / float(c_.frame.renderSize.x) * (image_.max.x - image_.min.x),
                            image_.min.y + (float(answer.pixel.y) + 0.5f) / float(c_.frame.renderSize.y) * (image_.max.y - image_.min.y)};
            const std::optional<SceneHit> hit = raycast(visibleVolumes(c_.world, level_.group), image_.rayAt(at));
            if (!hit) return std::nullopt;
            return placeOf({.id = answer.id, .pixel = answer.pixel, .hit = true, .entity = hit->entity, .cell = hit->cell, .normal = hit->normal});
        }
        if (answer.entity.isNull()) { // one of the selected voxels, which may float
            place.entity = level_.voxelEntity();
            if (c_.state.floating) place.material = cellAt(c_.state.shown, answer.cell - level_.origin - c_.state.floating->offset);
            else place.material = cellAt(*level_.voxels, answer.cell - level_.origin);
        } else if (answer.entity == kLooseVoxels) {
            place.material = cellAt(c_.world.looseVoxels(), answer.cell);
        } else {
            const Entity entity = c_.world.find(answer.entity);
            const GroupRef* ref = entity == entt::null ? nullptr : c_.world.registry().try_get<GroupRef>(entity);
            const VoxelVolume* volume = ref ? c_.world.volume(ref->definition) : nullptr;
            if (volume) place.material = cellAt(*volume, answer.cell - gridOrigin(c_.world.registry(), entity));
        }
        return place.material == kAir ? std::nullopt : std::optional(place);
    }

    // Lights and cameras have no voxels, so they have icons.
    template <class F> void forEachIcon(F&& f) const {
        const entt::registry& registry = c_.world.registry();
        const Entity open = level_.group.isNull() ? Entity{entt::null} : c_.world.find(level_.group);
        for (const auto [entity, id, transform] : registry.view<const PersistentId, const WorldTransform>(entt::exclude<Hidden, GroupRef>).each()) {
            if (!registry.any_of<PointLight, SpotLight, SunLight, Camera, ParticleEmitter>(entity) || id.value == image_.cameraEntity) continue;
            if (open != entt::null && !isInside(c_.world, entity, open)) continue; // out of reach
            glm::vec3 place(transform.worldFromLocal[3]);
            if (registry.all_of<SunLight>(entity)) // in the sky, where the light comes from
                place = glm::vec3(image_.worldFromCamera[3]) + glm::normalize(glm::vec3(transform.worldFromLocal[2])) * 1000.0f;
            const auto at = image_.onScreen(place);
            if (at && at->x >= image_.min.x && at->x <= image_.max.x && at->y >= image_.min.y && at->y <= image_.max.y) f(id.value, *at);
        }
    }
    bool clickIcon(ImVec2 mouse, bool isDouble) {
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
        const Uuid member = nearest.isNull() ? nearest : memberWith(c_.world, level_, nearest);
        if (member.isNull()) return false;
        clickMember(member, isDouble, combineByKeys());
        return true;
    }

    void onAnswer(const std::optional<Place>& place, const ToolState::Click& click) {
        if (tools_.active == Tool::Select) return clickWithSelect(place, click);
        if (tools_.active == Tool::Connected) return selectConnected(place, click.combine);
        if (tools_.active != Tool::PickMaterial) return beginStroke(place, click);
        if (place) tools_.material = place->material;
    }

    void clickWithSelect(const std::optional<Place>& place, const ToolState::Click& click) {
        const Uuid member = place ? memberWith(c_.world, level_, place->entity) : Uuid{};
        if (!member.isNull()) return clickMember(member, click.isDouble, click.combine);
        if (tools_.choosesGroup) return c_.notify("Click a group, or press Esc.");
        if (place && place->entity == level_.voxelEntity()) {
            return whenSettled(c_, [cell = place->cell, how = click.combine](const PanelContext& c) {
                Selection one;
                one.cells.add(cell - c.level().origin);
                select(c, combined(c.state.selection, one, how));
            });
        }
        // The sky, or outside of the open group.
        if (click.isDouble && !level_.group.isNull()) leaveGroup(c_);
        else if (click.combine == Combine::Replace) deselect(c_);
    }
    void clickMember(Uuid member, bool isDouble, Combine how) {
        const bool group = isGroup(c_.world, member);
        if (tools_.choosesGroup) return group ? addSelectedTo(c_, member) : c_.notify("Click a group, or press Esc.");
        if (isDouble && group) return openGroup(c_, member);
        selectEntity(c_, member, how);
    }

    void selectConnected(const std::optional<Place>& place, Combine how) {
        if (!place) {
            if (how == Combine::Replace) deselect(c_);
            return;
        }
        if (place->entity != level_.voxelEntity()) return explainOwner(place->entity);
        whenSettled(c_, [cell = place->cell, how](const PanelContext& c) {
            const Level level = c.level();
            select(c, combined(c.state.selection, {connectedCells(*level.voxels, cell - level.origin, c.state.tools.sameMaterial), {}}, how));
        });
    }

    // Why something that is in view cannot be selected or changed at the moment.
    void explainOwner(Uuid entity) const {
        const Uuid member = memberWith(c_.world, level_, entity);
        if (!member.isNull()) c_.notify(std::format("That belongs to the group {}. Double-click it with Select to open it.", c_.name(member)));
        else c_.notify(std::format("That is not in the open group {}. Press Esc to close the group first.", c_.name(level_.group)));
    }

    // ---- strokes --------------------------------------------------------------------------------

    void beginStroke(const std::optional<Place>& place, const ToolState::Click& click) {
        Stroke stroke{.tool = tools_.active, .gesture = ++c_.state.gesture, .lastMouse = click.mouse, .combine = click.combine};
        if (place) {
            if (place->normal == glm::ivec3(0)) return; // the camera is inside this voxel
            for (int i = 0; i < 3; ++i)
                if (place->normal[i] != 0) stroke.axis = i;
            stroke.side = place->normal[stroke.axis];
            stroke.lastCell = addsVoxels(stroke.tool) ? place->cell + place->normal : place->cell;
            stroke.plane = float(place->cell[stroke.axis] + (stroke.side > 0 ? 1 : 0));
        } else if (addsVoxels(stroke.tool) || stroke.tool == Tool::BoxSelect) { // nothing to click on: use the floor
            const std::optional<glm::ivec3> cell = cellOnFloor(image_.rayAt(click.mouse));
            if (!cell) return;
            stroke.lastCell = *cell;
        } else return;
        stroke.layer = stroke.lastCell[stroke.axis];
        stroke.firstCell = stroke.lastCell;
        stroke.depth = defaultDepth(stroke.tool);

        if (addsVoxels(stroke.tool)) {
            if (!isInWorld(stroke.lastCell)) return c_.notify(kOutside);
            if (c_.world.registry().all_of<Hidden>(c_.world.find(level_.voxelEntity())))
                return c_.notify(level_.group.isNull() ? "The loose voxels are hidden. Show them in the Scene panel to add more."
                                                       : "The open group is hidden. Show it in the Scene panel to add voxels.");
        }
        if ((stroke.tool == Tool::Erase || stroke.tool == Tool::Paint || stroke.tool == Tool::BrushSelect) && place->entity != level_.voxelEntity())
            return explainOwner(place->entity);
        if (stroke.tool == Tool::Paint) paint({SceneHit{place->entity, place->cell, place->normal}}, stroke);
        else if (stroke.tool == Tool::BrushSelect) {
            putDown(c_);
            stroke.visited.add(place->cell - level_.origin);
        } else if (!isBox(stroke.tool)) brush(stroke, {stroke.lastCell});
        tools_.stroke = std::move(stroke);
    }

    // Returns false when it is over.
    bool continueStroke(Stroke& stroke, ImVec2 mouse, bool endsBox) {
        const bool isDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        const bool hasMoved = mouse.x != stroke.lastMouse.x || mouse.y != stroke.lastMouse.y;
        const ImVec2 from = std::exchange(stroke.lastMouse, mouse);
        if (isBox(stroke.tool)) {
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) return false;
            if (!stroke.setsDepth) {
                if (hasMoved) dragRectangle(stroke, mouse);
                if (!isDown) {
                    stroke.setsDepth = true;
                    stroke.releasedAt = mouse;
                    glm::vec3 corner = glm::vec3(stroke.lastCell) + 0.5f;
                    corner[stroke.axis] = stroke.plane;
                    stroke.corner = pointOnPlane(image_.rayAt(mouse), stroke.axis, stroke.plane, kFarthest).value_or(corner);
                }
            } else setDepth(stroke, mouse);
            if (stroke.tool == Tool::BoxSelect) {
                if (const Combine keys = combineByKeys(); keys != Combine::Replace) stroke.combine = keys;
                if (const CellBox box = boxOf(stroke); box != stroke.foundIn && !isTooLarge(box)) {
                    stroke.foundIn = box;
                    const Selection found = selectionIn(c_.world, level_, box);
                    stroke.found = describe(c_, found.cells.count(), found.entities);
                }
            }
            if (endsBox) finishBox(stroke);
            return !endsBox;
        }
        if (stroke.tool == Tool::BrushSelect) {
            if (hasMoved)
                for (const SceneHit& hit : hitsBetween(from, mouse))
                    if (hit.entity == level_.voxelEntity()) stroke.visited.add(hit.cell - level_.origin);
            if (c_.state.floating) return true; // they are just being put down
            if (!stroke.before) stroke.before = stroke.combine == Combine::Replace ? Selection{} : c_.state.selection;
            Selection now = combined(*stroke.before, {stroke.visited, {}}, stroke.combine);
            if (now != c_.state.selection) select(c_, std::move(now));
            return isDown;
        }
        if (hasMoved && stroke.tool == Tool::Paint) paint(hitsBetween(from, mouse), stroke);
        else if (hasMoved) dragBrush(stroke, mouse);
        return isDown;
    }

    // ---- brushes

    std::vector<SceneHit> hitsBetween(ImVec2 from, ImVec2 to) const { // follows the surface
        const int steps = std::clamp(int(std::hypot(to.x - from.x, to.y - from.y) / 2.0f), 1, 256);
        const std::vector<VisibleVolume> volumes = visibleVolumes(c_.world, level_.group);
        std::vector<SceneHit> hits;
        for (int i = 1; i <= steps; ++i) {
            const float t = float(i) / float(steps);
            if (const auto hit = raycast(volumes, image_.rayAt({from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t}))) hits.push_back(*hit);
        }
        return hits;
    }
    void dragBrush(Stroke& stroke, ImVec2 mouse) {
        const std::optional<glm::ivec3> cell = cellOnPlane(image_.rayAt(mouse), stroke.axis, stroke.plane, stroke.layer);
        if (!cell) return;
        const glm::ivec3 delta = *cell - stroke.lastCell;
        const int steps = std::max({std::abs(delta.x), std::abs(delta.y), std::abs(delta.z)});
        if (steps == 0) return;
        Cells cells;
        for (int i = 1; i <= std::min(steps, 512); ++i) // fast movement leaves no gaps
            cells.insert(stroke.lastCell + glm::ivec3(glm::round(glm::vec3(delta) * (float(i) / float(steps)))));
        stroke.lastCell = *cell;
        brush(stroke, cells);
    }
    void brush(Stroke& stroke, const Cells& cells) { // Place and Erase
        const std::vector<VisibleVolume> volumes = visibleVolumes(c_.world, level_.group);
        VolumeDraft draft(level_.voxels);
        for (const glm::ivec3 cell : cells) {
            if (stroke.visited.contains(cell)) continue;
            stroke.visited.add(cell);
            const VisibleVolume* seen = seenAt(volumes, cell);
            const glm::ivec3 own = cell - level_.origin;
            if (stroke.tool == Tool::Erase) {
                if (seen && seen->entity == level_.voxelEntity()) draft.set(runAt(own, kAir));
            } else if (!isInWorld(cell)) {
                c_.notify(kOutside);
            } else if (!seen && cellAt(*level_.voxels, own) == kAir) { // only where nothing is to be seen
                draft.set(runAt(own, tools_.material));
            }
        }
        commit(draft, stroke);
    }
    void paint(const std::vector<SceneHit>& hits, const Stroke& stroke) {
        VolumeDraft draft(level_.voxels);
        for (const SceneHit& hit : hits)
            if (hit.entity == level_.voxelEntity()) draft.set(runAt(hit.cell - level_.origin, tools_.material));
        commit(draft, stroke);
    }
    void commit(VolumeDraft& draft, const Stroke& stroke) {
        if (std::vector<ChunkChange> changes = draft.changes(); !changes.empty())
            c_.out.edits.push_back({undoName(stroke.tool), {EditVolume{level_.owner, std::move(changes)}}, stroke.gesture, true});
    }

    // ---- boxes: a rectangle on a surface, then the depth, then a click

    static int defaultDepth(Tool tool) { return addsVoxels(tool) ? 1 : -1; } // one layer on the surface, or the surface itself

    void dragRectangle(Stroke& stroke, ImVec2 mouse) const {
        const auto cell = cellOnPlane(image_.rayAt(mouse), stroke.axis, stroke.plane, stroke.layer);
        if (!cell) return;
        stroke.lastCell = glm::clamp(*cell, kWorldLo, kWorldHi - 1);
        stroke.lastCell[stroke.axis] = stroke.layer;
    }
    void setDepth(Stroke& stroke, ImVec2 mouse) const {
        if (image_.hovered) stroke.wheel += int(std::lround(ImGui::GetIO().MouseWheel));
        stroke.hasMoved |= std::hypot(mouse.x - stroke.releasedAt.x, mouse.y - stroke.releasedAt.y) > 4.0f;
        int depth = 0;
        if (stroke.hasMoved)
            if (const auto distance = distanceAlongAxis(image_.rayAt(mouse), stroke.axis, stroke.corner))
                depth = int(std::lround(std::clamp(*distance, -kFarthest, kFarthest))) * stroke.side;
        if (depth == 0) depth = defaultDepth(stroke.tool);
        for (int i = std::abs(stroke.wheel); i > 0; --i) { // there is no box without depth
            depth += stroke.wheel > 0 ? 1 : -1;
            if (depth == 0) depth += stroke.wheel > 0 ? 1 : -1;
        }
        stroke.depth = depth;
    }
    static CellBox boxOf(const Stroke& stroke) {
        CellBox box{glm::min(stroke.firstCell, stroke.lastCell), glm::max(stroke.firstCell, stroke.lastCell) + 1};
        const int face = int(stroke.plane), end = face + stroke.depth * stroke.side;
        box.lo[stroke.axis] = std::min(face, end);
        box.hi[stroke.axis] = std::max(face, end);
        return {glm::max(box.lo, kWorldLo), glm::min(box.hi, kWorldHi)};
    }
    static bool isTooLarge(const CellBox& box) {
        const glm::i64vec3 chunks = glm::i64vec3((box.hi + 31) >> 5) - glm::i64vec3(box.lo >> 5);
        return chunks.x * chunks.y * chunks.z > kMaxBoxChunks;
    }
    void finishBox(const Stroke& stroke) {
        const CellBox box = boxOf(stroke);
        if (box.isEmpty()) return c_.notify(kOutside);
        if (isTooLarge(box)) return c_.notify("That box is too large. It can have at most about 500 million voxels, such as 1024 x 512 x 1024.");
        if (stroke.tool == Tool::BoxSelect) {
            return whenSettled(c_, [box, how = stroke.combine](const PanelContext& c) {
                const Selection found = selectionIn(c.world, c.level(), box);
                if (found.empty()) c.notify("Nothing to select in that box. A group has to be completely inside of it.");
                select(c, combined(c.state.selection, found, how));
            });
        }
        VolumeDraft draft(level_.voxels);
        if (stroke.tool == Tool::BoxErase) {
            draft.set(solidCells(*level_.voxels, box.movedBy(-level_.origin)), kAir);
        } else {
            CellSet empty;
            empty.add(box);
            for (const VisibleVolume& placed : visibleVolumes(c_.world, level_.group))
                if (overlap(placed.box, box)) empty.remove(solidCells(*placed.volume, box.movedBy(-placed.origin)).movedBy(placed.origin));
            empty = empty.movedBy(-level_.origin);
            empty.remove(solidCells(*level_.voxels, box.movedBy(-level_.origin)));
            if (empty.empty()) return c_.notify("There is no empty place in that box.");
            draft.set(empty, tools_.material);
        }
        commit(draft, stroke);
    }

public:
    // ---- drawing ----------------------------------------------------------------------------------

    void draw(ImDrawList& list) const {
        forEachIcon([&](Uuid id, ImVec2 at) { drawIcon(list, at, c_.world.find(id), c_.state.selection.contains(id)); });
        drawWorldBoundary(list);
        drawCones(list);
        drawCharacterBoxes(list);
        drawWaterAreas(list);
        drawEmitters(list);

        if (!level_.group.isNull())
            if (const auto box = boundsOf(c_.world, level_.group)) image_.box(list, box->lo, box->hi, IM_COL32(110, 190, 255, 170), 1.5f);
        constexpr std::size_t kMostOutlines = 200;
        for (std::size_t i = 0; i < std::min(c_.state.selection.entities.size(), kMostOutlines); ++i)
            if (const auto box = boundsOf(c_.world, c_.state.selection.entities[i])) image_.box(list, box->lo, box->hi, IM_COL32(255, 170, 40, 220), 1.5f);
        if (tools_.move) {
            const glm::ivec3 delta(glm::round(tools_.move->delta));
            return drawLabel(list, std::format("{:+}, {:+}, {:+}", delta.x, delta.y, delta.z));
        }

        const bool removes = tools_.active == Tool::Erase || tools_.active == Tool::BoxErase;
        const ImU32 color = removes ? IM_COL32(255, 90, 80, 255) : IM_COL32(255, 255, 255, 255);
        if (tools_.stroke) {
            const Stroke& stroke = *tools_.stroke;
            if (isBox(stroke.tool)) drawBox(list, stroke, color);
            else if (stroke.tool == Tool::Place || stroke.tool == Tool::Erase) outline(list, cellBox(stroke.lastCell), color);
            return;
        }
        if (!image_.hovered || tools_.overGizmo || tools_.usingGizmo) return;
        const std::optional<Place> under = tools_.hover ? placeOf(*tools_.hover) : std::nullopt;
        if (!under) {
            if (!addsVoxels(tools_.active) && tools_.active != Tool::BoxSelect) return;
            const auto cell = cellOnFloor(image_.rayAt(ImGui::GetIO().MousePos));
            if (!cell || !isInWorld(*cell)) return;
            drawFloor(list, *cell);
            return outline(list, cellBox(*cell), color);
        }
        const bool isOwn = under->entity == level_.voxelEntity();
        if (tools_.active == Tool::Select) { // what a click would select
            const Uuid member = memberWith(c_.world, level_, under->entity);
            if (isOwn && !tools_.choosesGroup) outline(list, cellBox(under->cell), IM_COL32(255, 255, 255, 200));
            else if (!member.isNull() && !c_.state.selection.contains(member))
                if (const auto box = boundsOf(c_.world, member)) image_.box(list, box->lo, box->hi, tools_.choosesGroup ? IM_COL32(110, 255, 140, 230) : IM_COL32(255, 255, 255, 110), 1.5f);
            return;
        }
        // The voxel that a click would change, if that is possible.
        if (isOwn || addsVoxels(tools_.active) || tools_.active == Tool::PickMaterial || tools_.active == Tool::BoxSelect)
            outline(list, cellBox(addsVoxels(tools_.active) ? under->cell + under->normal : under->cell), color);
    }

private:
    static CellBox cellBox(glm::ivec3 cell) { return {cell, cell + 1}; }
    void outline(ImDrawList& list, const CellBox& box, ImU32 color, float thickness = 1.5f) const {
        const glm::vec3 lo = glm::vec3(box.lo) - 0.03f, hi = glm::vec3(box.hi) + 0.03f;
        image_.box(list, lo, hi, IM_COL32(0, 0, 0, 160), thickness + 2.0f);
        image_.box(list, lo, hi, color, thickness);
    }
    void drawBox(ImDrawList& list, const Stroke& stroke, ImU32 color) const {
        const CellBox box = boxOf(stroke);
        if (box.isEmpty()) return;
        outline(list, box, stroke.combine == Combine::Remove && stroke.tool == Tool::BoxSelect ? IM_COL32(255, 90, 80, 255) : color);
        const glm::ivec3 size = box.size();
        std::string text = std::format("{} x {} x {}", size.x, size.y, size.z);
        if (isTooLarge(box)) text += ", too large";
        else if (stroke.tool == Tool::BoxSelect) text += std::format(": {}{}", stroke.combine == Combine::Add ? "+ " : stroke.combine == Combine::Remove ? "- " : "", stroke.found);
        if (stroke.setsDepth) text += stroke.axis == 1 ? "\nMove the mouse up or down (or turn the wheel), then click" : "\nMove the mouse (or turn the wheel) to set the depth, then click";
        drawLabel(list, text);
    }
    void drawFloor(ImDrawList& list, glm::ivec3 cell) const { // some lines around the mouse, so that the floor can be seen
        constexpr int kLines = 8;
        for (int i = -kLines; i <= kLines + 1; ++i) {
            const float x = float(cell.x + i), z = float(cell.z + i);
            image_.line(list, {x, 0, float(cell.z - kLines)}, {x, 0, float(cell.z + kLines + 1)}, IM_COL32(255, 255, 255, 45), 1.0f);
            image_.line(list, {float(cell.x - kLines), 0, z}, {float(cell.x + kLines + 1), 0, z}, IM_COL32(255, 255, 255, 45), 1.0f);
        }
    }
    // The end of the world, where the camera is near it.
    void drawWorldBoundary(ImDrawList& list) const {
        constexpr int kNear = 512, kReachOfLines = 256, kStep = 32;
        const glm::vec3 camera(image_.worldFromCamera[3]);
        const glm::ivec3 middle = glm::clamp(glm::ivec3(glm::round(camera / float(kStep))) * kStep, kWorldLo, kWorldHi);
        for (int axis = 0; axis < 3; ++axis) {
            for (const glm::ivec3 end : {kWorldLo, kWorldHi}) {
                if (std::abs(camera[axis] - float(end[axis])) > float(kNear)) continue;
                const int u = (axis + 1) % 3, v = (axis + 2) % 3;
                const auto lines = [&](int along, int across) {
                    const int from = std::max(middle[along] - kReachOfLines, kWorldLo[along]), to = std::min(middle[along] + kReachOfLines, kWorldHi[along]);
                    for (int i = std::max(middle[across] - kReachOfLines, kWorldLo[across]); i <= std::min(middle[across] + kReachOfLines, kWorldHi[across]); i += kStep) {
                        glm::vec3 a(0.0f), b(0.0f);
                        a[axis] = b[axis] = float(end[axis]);
                        a[across] = b[across] = float(i);
                        a[along] = float(from);
                        b[along] = float(to);
                        image_.line(list, a, b, IM_COL32(255, 110, 90, 90), 1.0f);
                    }
                };
                lines(u, v);
                lines(v, u);
            }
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
        const PointLight* light = registry.try_get<PointLight>(entity);
        const SpotLight* spot = registry.try_get<SpotLight>(entity);
        const ParticleEmitter* emitter = registry.try_get<ParticleEmitter>(entity);
        if (emitter && !light && !spot && !registry.all_of<SunLight>(entity)) { // cubes that fly up
            for (const ImVec2 cube : {ImVec2(-0.1f, 0.9f), {-0.9f, 0.1f}, {0.7f, 0.0f}, {-0.2f, -0.9f}})
                list.AddRectFilled({at.x + (cube.x - 0.3f) * r, at.y + (cube.y - 0.3f) * r}, {at.x + (cube.x + 0.35f) * r, at.y + (cube.y + 0.35f) * r}, color);
            return;
        }
        if (light || spot) {
            const glm::vec3 shown = light ? light->color : spot->color;
            color = ImGui::ColorConvertFloat4ToU32(toImGui(shown / std::max({shown.r, shown.g, shown.b, 1e-6f})));
            if (light) list.AddCircleFilled(at, r * 0.9f, color);
            else list.AddTriangleFilled({at.x, at.y - r * 1.1f}, {at.x + r, at.y + r * 0.9f}, {at.x - r, at.y + r * 0.9f}, color);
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
    const Level level_;
};

} // namespace

void setTool(const PanelContext& c, Tool tool) {
    ToolState& tools = c.state.tools;
    tools.click.reset();
    tools.stroke.reset();
    tools.choosesGroup = false;
    if (isSelecting(tool)) tools.active = tool;
    else whenSettled(c, [tool](const PanelContext& later) { later.state.tools.active = tool; });
}

void drawToolButtons(const PanelContext& c) {
    ToolState& tools = c.state.tools;
    const ImGuiIO& io = ImGui::GetIO();
    const bool mayUseKeys = !c.isPlaying() && !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt && !tools.stroke && !tools.usingGizmo && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const auto continueLine = [&](float width) { // or start another one in a narrow window
        if (ImGui::GetItemRectMax().x + style.ItemInnerSpacing.x + width < right) ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
    };
    for (std::size_t i = 0; i < kTools.size(); ++i) {
        const ToolText text = textOf(kTools[i]);
        const int digit = int(i + 1) % 10;
        const bool active = tools.active == kTools[i];
        if (i > 0) continueLine(ImGui::CalcTextSize(text.name).x + 2.0f * style.FramePadding.x);
        if (!active) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
        const bool pressed = ImGui::Button(text.name);
        if (!active) ImGui::PopStyleColor();
        ImGui::SetItemTooltip("%s\nKey: %d", text.help, digit);
        if (pressed || (mayUseKeys && ImGui::IsKeyPressed(ImGuiKey(ImGuiKey_0 + digit), false))) setTool(c, kTools[i]);
    }
    const MaterialNumber number = c.world.material(tools.material) ? tools.material : kDefaultNumber;
    const std::string& name = c.world.assets().materials.info(c.world.materialId(number))->name;
    const float size = ImGui::GetFrameHeight();
    continueLine(size + style.ItemInnerSpacing.x + ImGui::CalcTextSize(name.c_str()).x);
    ImGui::ColorButton("##active", toImGui(c.world.material(number)->albedo), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, {size, size});
    helpTooltip("The active material: Place, Paint and Box fill use it. Choose another one in the Materials panel, or with Pick.");
    ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
    ImGui::TextUnformatted(name.c_str());
}

void updateTools(const PanelContext& c, const ViewportImage& image) {
    if (image.hasCamera) Tools(c, image).update();
}

void selectInPlay(const PanelContext& c, const ViewportImage& image) {
    if (image.hasCamera) Tools(c, image).updateInPlay();
}

namespace {
// Which way north is, in the upper right corner: for materials whose sides have different images (design v3 6.1).
void drawCompass(ImDrawList& list, const ViewportImage& image) {
    if (!image.hasCamera) return;
    glm::vec3 ahead = -glm::vec3(image.worldFromCamera[2]);
    if (std::abs(ahead.y) > 0.99f) ahead = glm::vec3(image.worldFromCamera[1]) * (ahead.y < 0.0f ? 1.0f : -1.0f); // straight up or down
    const glm::vec2 forward = glm::normalize(glm::vec2(ahead.x, ahead.z)), right(-forward.y, forward.x);
    const float radius = ImGui::GetFontSize() * 1.7f;
    const ImVec2 centre(image.max.x - radius * 1.8f, image.min.y + radius * 1.8f);
    list.AddCircleFilled(centre, radius * 1.45f, IM_COL32(20, 22, 26, 170));
    const auto letter = [&](const char* text, glm::vec2 direction, ImU32 color) {
        const ImVec2 at(centre.x + glm::dot(direction, right) * radius, centre.y - glm::dot(direction, forward) * radius), size = ImGui::CalcTextSize(text);
        list.AddText({at.x - size.x * 0.5f, at.y - size.y * 0.5f}, color, text);
        list.AddLine(centre, {centre.x + (at.x - centre.x) * 0.55f, centre.y + (at.y - centre.y) * 0.55f}, color, 1.5f);
    };
    letter("N", {0.0f, -1.0f}, IM_COL32(255, 120, 90, 255));
    letter("E", {1.0f, 0.0f}, IM_COL32(225, 225, 225, 230));
    letter("S", {0.0f, 1.0f}, IM_COL32(225, 225, 225, 230));
    letter("W", {-1.0f, 0.0f}, IM_COL32(225, 225, 225, 230));
}
} // namespace

void drawInPlay(const PanelContext& c, const ViewportImage& image) {
    if (!image.hasCamera) return;
    ImDrawList& list = *ImGui::GetWindowDrawList();
    list.PushClipRect(image.min, image.max, true);
    Tools(c, image).drawInPlay(list);
    list.PopClipRect();
}

void drawOverlay(const PanelContext& c, const ViewportImage& image) {
    if (!image.hasCamera) return;
    ImDrawList& list = *ImGui::GetWindowDrawList();
    list.PushClipRect(image.min, image.max, true);
    Tools(c, image).draw(list);
    if (const MaterialAsset* active = c.world.material(c.state.tools.material); active && active->layout == TextureLayout::SixSides) drawCompass(list, image);
    list.PopClipRect();
}

void acceptBlueprint(const PanelContext& c, const ViewportImage& image) {
    if (!image.hasCamera || !ImGui::BeginDragDropTarget()) return;
    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kBlueprintDrag, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
        Uuid definition;
        std::memcpy(&definition, payload->Data, sizeof(definition));
        const std::optional<CellBox> box = boundsOfContents(c.world, definition);
        const Ray ray = image.rayAt(ImGui::GetIO().MousePos);
        glm::ivec3 position(glm::round(ray.origin + ray.direction * 60.0f));
        if (const std::optional<SceneHit> hit = raycast(visibleVolumes(c.world, c.state.openGroup), ray)) { // it touches what is there
            position = hit->cell + hit->normal;
            for (int i = 0; box && i < 3; ++i)
                if (hit->normal[i] != 0) position[i] = hit->normal[i] > 0 ? hit->cell[i] + 1 - box->lo[i] : hit->cell[i] - box->hi[i];
        } else if (const auto cell = cellOnFloor(ray)) {
            position = *cell - glm::ivec3(0, box ? box->lo.y : 0, 0);
        }
        if (box) position = glm::max(glm::min(position, kWorldHi - box->hi), kWorldLo - box->lo);
        const CellBox shown = box.value_or(CellBox{{0, 0, 0}, {1, 1, 1}}).movedBy(position);
        image.box(*ImGui::GetWindowDrawList(), shown.lo, shown.hi, IM_COL32(110, 255, 140, 230), 2.0f);
        if (payload->IsDelivery()) {
            whenSettled(c, [definition, position](const PanelContext& later) {
                Plan plan = placeBlueprint(later.world, later.level(), definition, position);
                Selection result = std::move(plan.result);
                const AssetInfo* info = later.world.assets().groups.info(definition);
                if (!later.act("Place " + quoted(info ? info->name : ""), std::move(plan))) return;
                selectMade(later, std::move(result));
                later.state.tools.active = Tool::Select;
            });
        }
    }
    ImGui::EndDragDropTarget();
}

} // namespace vx::editor
