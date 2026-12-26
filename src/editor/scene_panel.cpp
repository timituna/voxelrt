// The tree of everything in the scene (design F2, v2.5 3.3). Later entries are in front of earlier ones where
// groups overlap, like layers in an image editor.
#include "editor/panels.h"
#include "editor/widgets.h"

#include <imgui_stdlib.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace vx::editor {
namespace {

constexpr const char* kEntityDrag = "VX_ENTITY";

class TreePanel {
public:
    explicit TreePanel(const PanelContext& c) : c_(c), registry_(c.world.registry()), nodes_(c.world.tree().nodes) {
        for (const auto [entity, ref] : registry_.view<const GroupRef>().each()) ++copies_[ref.definition];
        if (const Entity open = c.world.find(c.state.showInTree); open != entt::null) show_ = open;
    }

    void draw() {
        drawPlayNotice(c_);
        drawButtons();
        ImGui::Separator();
        if (ImGui::BeginChild("tree")) {
            drawLooseVoxels();
            uint32_t place = 0;
            for (uint32_t i = 0; i < nodes_.size(); i = nodes_[i].end) drawNode(i, {}, place++);
            // The free space below the tree: drop here to bring something to the front, click to deselect.
            const ImVec2 rest = ImGui::GetContentRegionAvail();
            ImGui::InvisibleButton("##rest", ImVec2(std::max(1.0f, rest.x), std::max(24.0f, rest.y)));
            if (ImGui::IsItemClicked()) deselect(c_);
            if (!c_.isPlaying() && ImGui::BeginDragDropTarget()) {
                if (accept(false)) moveHere({}, place);
                ImGui::EndDragDropTarget();
            }
            if (!c_.isPlaying()) handleKeys();
        }
        ImGui::EndChild();
        c_.state.showInTree = {};
    }

private:
    // ---- creating ---------------------------------------------------------------------------

    void create(const char* name, std::vector<AnyComponent> components) {
        whenSettled(c_, [name, components = std::move(components)](const PanelContext& c) {
            Plan plan = addEntity(c.world, c.level(), name, components);
            Selection result = std::move(plan.result);
            if (c.act("Add " + quoted(name), std::move(plan))) selectMade(c, std::move(result));
        });
    }

    glm::quat cameraRotation() const {
        const auto cameras = registry_.view<const ActiveCamera, const WorldTransform>();
        for (const Entity entity : cameras) return toTransform(cameras.get<const WorldTransform>(entity).worldFromLocal).rotation;
        return {1.0f, 0.0f, 0.0f, 0.0f};
    }

    void drawAddMenu() {
        const Level level = c_.level();
        if (ImGui::MenuItem("Empty group")) { // and open: the next voxels go in there
            whenSettled(c_, [](const PanelContext& c) {
                CreateDefinition definition{generateUuid(), unusedEntityName(c.world, "Group"), encodeVolume({}), {}};
                const Level here = c.level();
                Transform place = inFrontOfCamera(c.world, here, 60.0f);
                place.position = glm::round(place.position);
                definition.imageOffset = here.imageOffset + glm::ivec3(place.position);
                Plan plan = addEntity(c.world, here, "Group", {place, GroupRef{definition.id}});
                plan.commands.insert(plan.commands.begin(), definition);
                const Uuid group = plan.result.entities[0];
                if (!c.act("Add group", std::move(plan))) return;
                select(c, {});
                c.state.tools.active = Tool::Place;
                c.state.deferred = [group](const PanelContext& later) { openGroup(later, group); }; // it exists in the next frame
            });
        }
        ImGui::SetItemTooltip("It is opened: the voxels that you draw next belong to it.");
        ImGui::Separator();
        if (ImGui::MenuItem("Point light")) create("Point light", {inFrontOfCamera(c_.world, level, 40.0f), PointLight{.intensity = 10.0f, .range = 60.0f, .falloff = Falloff::Physical}});
        if (ImGui::MenuItem("Spotlight")) {
            Transform pose = inFrontOfCamera(c_.world, level, 0.0f); // it shines where the user looks
            pose.rotation = cameraRotation();
            create("Spotlight", {pose, SpotLight{.color = glm::vec3(1.0f), .intensity = 40.0f, .range = 200.0f, .falloff = Falloff::Physical}});
        }
        if (ImGui::MenuItem("Sun light")) create("Sun light", {Transform{{}, sunRotation({120.0f, 50.0f})}, SunLight{}});
        if (ImGui::MenuItem("Camera")) {
            Transform pose = inFrontOfCamera(c_.world, level, 0.0f);
            pose.rotation = cameraRotation();
            create("Camera", {pose, Camera{}, kNewCameraEffects});
        }
        if (ImGui::MenuItem("Particles")) create("Particles", {inFrontOfCamera(c_.world, level, 40.0f), ParticleEmitter{}});
        ImGui::SetItemTooltip("Small coloured cubes for smoke, sparks or spray. They appear when the scene is played.");
        if (ImGui::MenuItem("Water", nullptr, false, level.group.isNull())) {
            whenSettled(c_, [](const PanelContext& c) {
                Plan plan = newWater(c.world);
                Selection result = std::move(plan.result);
                if (c.act("Add water", std::move(plan))) selectMade(c, std::move(result));
            });
        }
        ImGui::SetItemTooltip("A sea or a pool. Voxels are always in front of it, so it fits any shore.");
        const bool mayHaveSettings = registry_.view<const Environment>().empty() && level.group.isNull();
        if (ImGui::MenuItem("Scene settings", nullptr, false, mayHaveSettings))
            create("Scene settings", {Environment{{0.2f, 0.42f, 0.85f}, {0.75f, 0.78f, 0.8f}, 0.9f}});
    }

    void drawButtons() {
        ImGui::BeginDisabled(c_.isPlaying());
        if (ImGui::Button("Add")) ImGui::OpenPopup("add");
        if (ImGui::BeginPopup("add")) {
            drawAddMenu();
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(c_.state.selection.entities.empty());
        if (ImGui::Button("Delete")) deleteSelected(c_);
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        helpTooltip("Where groups overlap, the one that comes later in this list is seen; loose voxels come last. Drag an entry to "
                    "another place in the order, or onto a group to put it in there. Shift+click selects several.\n\n"
                    "Double-click a group to open it. F2: rename. The check box shows or hides an entry with everything in it.");
    }

    // ---- moving -------------------------------------------------------------------------------

    void drag(Uuid id) {
        if (!ImGui::BeginDragDropSource()) return;
        ImGui::SetDragDropPayload(kEntityDrag, &id, sizeof(id));
        const Selection& selection = c_.state.selection;
        if (selection.contains(id) && selection.entities.size() > 1) ImGui::Text("%zu entries", selection.entities.size());
        else ImGui::TextUnformatted(nameOf(registry_, c_.world.find(id)).c_str());
        ImGui::EndDragDropSource();
    }
    // Between BeginDragDropTarget() and EndDragDropTarget(). True when the button is released; dropped_ says what.
    bool accept(bool ownMark) {
        const ImGuiDragDropFlags flags = ImGuiDragDropFlags_AcceptBeforeDelivery | (ownMark ? ImGuiDragDropFlags_AcceptNoDrawDefaultRect : 0);
        const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kEntityDrag, flags);
        isOver_ = payload != nullptr;
        if (!payload || !payload->IsDelivery()) return false;
        std::memcpy(&dropped_, payload->Data, sizeof(dropped_));
        return true;
    }
    void moveHere(Uuid group, uint32_t index) {
        whenSettled(c_, [dropped = dropped_, group, index](const PanelContext& c) {
            std::vector<Uuid> moved{dropped};
            if (c.state.selection.contains(dropped)) { // all that is selected, in its order
                moved.clear();
                for (const Uuid member : membersOf(c.world, c.level()))
                    if (c.state.selection.contains(member)) moved.push_back(member);
            }
            if (c.world.find(dropped) == entt::null) return;
            const std::string name = moved.size() == 1 ? c.name(moved[0]) : "selection";
            Plan plan = moveInTree(c.world, moved, group, index);
            Selection result = std::move(plan.result);
            if (!c.act("Move " + name + " in the scene", std::move(plan))) return;
            if (group == c.state.openGroup && !result.empty()) selectMade(c, std::move(result));
        });
    }
    // Upper part of a row: before it. Lower part: after it. The middle of a group: into that.
    void acceptOnRow(uint32_t node, Uuid around, uint32_t place, bool isOpen) {
        if (!ImGui::BeginDragDropTarget()) return;
        const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
        const float part = (ImGui::GetMousePos().y - lo.y) / std::max(1.0f, hi.y - lo.y);
        const Entity entity = nodes_[node].entity;
        const bool group = registry_.all_of<GroupRef>(entity);
        const bool before = part < (group ? 0.3f : 0.5f), after = !before && (!group || (part > 0.7f && !isOpen));
        const bool isDropped = accept(before || after);
        if (isOver_ && (before || after)) {
            const float y = before ? lo.y : hi.y;
            ImGui::GetWindowDrawList()->AddLine({lo.x, y}, {hi.x, y}, ImGui::GetColorU32(ImGuiCol_DragDropTarget), 2.0f);
        }
        if (isDropped) {
            if (before || after) moveHere(around, place + (after ? 1 : 0));
            else moveHere(idOf(registry_, entity), kAtTheEnd);
        }
        ImGui::EndDragDropTarget();
    }

    // ---- drawing ----------------------------------------------------------------------------

    void startRename(Uuid id) {
        c_.state.renaming = id;
        c_.state.renameText = nameOf(registry_, c_.world.find(id));
        c_.state.focusRename = true;
    }
    void handleKeys() {
        const std::vector<Uuid>& selected = c_.state.selection.entities;
        const bool isPressed = ImGui::Shortcut(ImGuiKey_F2, ImGuiInputFlags_RouteGlobal); // in every frame, or the first press is lost
        if (isPressed && selected.size() == 1 && c_.state.renaming.isNull() && !ImGui::GetIO().WantTextInput) startRename(selected[0]);
    }
    void drawRename(Uuid id) {
        if (c_.state.focusRename) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-FLT_MIN);
        const bool entered = ImGui::InputText("##rename", &c_.state.renameText, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        const bool cancelled = ImGui::IsKeyPressed(ImGuiKey_Escape);
        if (entered || (ImGui::IsItemDeactivated() && !cancelled && !c_.state.focusRename)) {
            if (!c_.state.renameText.empty()) c_.act("Rename to " + quoted(c_.state.renameText), renameEntity(c_.world, id, c_.state.renameText));
            c_.state.renaming = {};
        } else if (cancelled) {
            c_.state.renaming = {};
        }
        c_.state.focusRename = false;
    }

    void drawContextMenu(Entity entity, Uuid id) {
        if (!ImGui::BeginPopupContextItem("context")) return;
        if (ImGui::IsWindowAppearing() && !c_.state.selection.contains(id)) selectEntity(c_, id);
        const EntityKey key = keyOf(registry_, entity);
        if (const GroupRef* ref = registry_.try_get<GroupRef>(entity)) {
            if (ImGui::MenuItem("Open")) openGroup(c_, id);
            if (ImGui::MenuItem("Ungroup", "Ctrl+Shift+G")) ungroupSelected(c_);
            if (ImGui::MenuItem("Make independent", nullptr, false, isShared(c_.world, id))) c_.act("Make independent", makeIndependent(c_.world, std::array{id}));
            const GroupDefinition* group = c_.world.assets().groups.get(ref->definition);
            if (group && ImGui::MenuItem("Keep as a blueprint", nullptr, group->savedAsBlueprint))
                c_.act(group->savedAsBlueprint ? "Remove blueprint" : "Save blueprint", {SaveBlueprint{ref->definition, !group->savedAsBlueprint}});
            ImGui::Separator();
        }
        if (ImGui::MenuItem("Rename", "F2")) startRename(id);
        if (ImGui::MenuItem("Duplicate", "Ctrl+D")) duplicateSelected(c_, false);
        if (ImGui::MenuItem("Duplicate linked", "Ctrl+Shift+D", false, hasSelectedGroup(c_))) duplicateSelected(c_, true);
        if (registry_.all_of<Camera>(entity) && ImGui::MenuItem("Make active camera", nullptr, false, key.owner.isNull() && !registry_.all_of<ActiveCamera>(entity)))
            c_.act("Change active camera", {SetComponent{id, ActiveCamera{}}});
        ImGui::Separator();
        if (ImGui::MenuItem("Delete", "Del", false, !registry_.all_of<ActiveCamera>(entity))) deleteSelected(c_);
        ImGui::EndPopup();
    }

    void drawVisibility(Entity entity, const EntityKey& key) {
        bool enabled = !registry_.all_of<Disabled>(entity);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(1, 1));
        if (ImGui::Checkbox("##enabled", &enabled)) {
            const std::string name = quoted(nameOf(registry_, entity));
            if (enabled) c_.act("Show " + name, {RemoveComponent{key.id, componentIndex<Disabled>(), key.owner}});
            else c_.act("Hide " + name, {SetComponent{key.id, Disabled{}, key.owner}});
        }
        ImGui::PopStyleVar();
        ImGui::SameLine();
    }

    void drawLooseVoxels() { // always there, and cannot be anything but hidden
        const Entity entity = c_.world.find(kLooseVoxels);
        drawVisibility(entity, {{}, kLooseVoxels});
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(registry_.all_of<Disabled>(entity) ? ImGuiCol_TextDisabled : ImGuiCol_Text));
        ImGui::TreeNodeEx("Loose voxels", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth);
        ImGui::PopStyleColor();
        helpTooltip("All voxels that belong to no group. They are behind every group.");
        if (c_.isPlaying()) return;
        if (ImGui::IsItemClicked()) openGroup(c_, {});
        if (ImGui::BeginPopupContextItem("context")) {
            if (ImGui::MenuItem("Select all")) {
                openGroup(c_, {});
                selectAll(c_);
            }
            ImGui::EndPopup();
        }
    }

    // `place`: which child of the group `around` it is.
    void drawNode(uint32_t index, Uuid around, uint32_t place) {
        const SceneTree::Node& node = nodes_[index];
        const Entity entity = node.entity;
        const Uuid id = idOf(registry_, entity);
        const bool hasChildren = node.end > index + 1;
        ImGui::PushID(static_cast<int>(entt::to_integral(entity)));
        const bool isShown = entity == show_, showsInside = show_ != entt::null && !isShown && isInside(c_.world, show_, entity);
        const ImGuiID nodeId = ImGui::GetID("node");
        const bool wasOpen = hasChildren && ImGui::GetStateStorage()->GetBool(nodeId, false);
        if (!wasOpen && !showsInside && !isShown && c_.state.renaming != id && !ImGui::IsRectVisible({1.0f, ImGui::GetFrameHeight()})) {
            ImGui::Dummy({1.0f, ImGui::GetFrameHeight() - ImGui::GetStyle().FramePadding.y * 2.0f + 2.0f}); // a scene can have thousands of entries
            ImGui::PopID();
            return;
        }
        const EntityKey key = keyOf(registry_, entity);
        drawVisibility(entity, key);
        if (c_.state.renaming == id) {
            drawRename(id);
            ImGui::PopID();
            return;
        }

        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
        if (!hasChildren) flags |= ImGuiTreeNodeFlags_Leaf;
        if (c_.state.selection.contains(id)) flags |= ImGuiTreeNodeFlags_Selected;
        if (showsInside) ImGui::SetNextItemOpen(true);
        const GroupRef* ref = registry_.try_get<GroupRef>(entity);
        const char* mark = registry_.all_of<ActiveCamera>(entity) ? "  (active)"
                           : c_.state.openGroup == id             ? "  (open)"
                           : ref && copies_.at(ref->definition) > 1 && !c_.isPlaying() ? "  (linked)"
                                                                    : "";
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(registry_.any_of<Hidden, Disabled>(entity) ? ImGuiCol_TextDisabled : ImGuiCol_Text));
        const bool isOpen = ImGui::TreeNodeEx("node", flags, "%s%s", nameOf(registry_, entity).c_str(), mark);
        ImGui::PopStyleColor();
        if (isShown) ImGui::SetScrollHereY();
        // When the button is released, so that dragging an entry does not select it.
        const bool isOnArrow = hasChildren && ImGui::GetMousePos().x < ImGui::GetItemRectMin().x + ImGui::GetTreeNodeToLabelSpacing();
        const bool isHovered = ImGui::IsItemHovered();
        // With a key, tree nodes do not take clicks (and cannot be dragged): then as soon as it is pressed.
        const Combine how = combineByKeys();
        const bool isClicked = ImGui::IsItemDeactivated() || (how != Combine::Replace && ImGui::IsMouseClicked(ImGuiMouseButton_Left));
        if (isHovered && !isOnArrow && how == Combine::Replace && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && ref && !c_.isPlaying()) openGroup(c_, id);
        else if (isHovered && !isOnArrow && isClicked && c_.state.openGroup != id) {
            if (c_.state.tools.choosesGroup) ref ? addSelectedTo(c_, id) : c_.notify("Click a group, or press Esc.");
            else selectEntity(c_, id, how);
        }
        if (!c_.isPlaying()) {
            drag(id);
            acceptOnRow(index, around, place, isOpen);
            drawContextMenu(entity, id);
        }
        if (isOpen) {
            uint32_t childPlace = 0;
            for (uint32_t i = index + 1; i < node.end; i = nodes_[i].end) drawNode(i, id, childPlace++);
            ImGui::TreePop();
        }
        ImGui::PopID();
    }

    const PanelContext& c_;
    const entt::registry& registry_;
    const std::vector<SceneTree::Node>& nodes_;
    std::unordered_map<Uuid, std::size_t> copies_; // by definition
    Entity show_ = entt::null; // open the tree down to this one
    Uuid dropped_;
    bool isOver_ = false;
};

} // namespace

void drawScenePanel(const PanelContext& c) {
    if (ImGui::Begin(kSceneWindow)) TreePanel(c).draw();
    ImGui::End();
}

} // namespace vx::editor
