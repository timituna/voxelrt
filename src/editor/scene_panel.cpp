// The entity tree: add, delete, rename, reparent, select, enable/disable (design F2).
#include "core/systems.h"
#include "editor/panels.h"
#include "editor/widgets.h"

#include <imgui_stdlib.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace vx::editor {
namespace {

constexpr const char* kDragType = "VX_ENTITY";

class SceneTree {
public:
    explicit SceneTree(const PanelContext& c)
        : c_(c), registry_(c.world.registry()), children_(buildChildIndex(c.world.registry())) {}

    void draw() {
        addMenuButton();
        ImGui::Separator();
        if (ImGui::BeginChild("tree")) {
            for (const Entity root : childrenOf(Uuid{})) drawNode(root);
            // The free space below the tree: drop here to make an entity a root, click to deselect.
            const ImVec2 rest = ImGui::GetContentRegionAvail();
            ImGui::InvisibleButton("##rest", ImVec2(std::max(1.0f, rest.x), std::max(24.0f, rest.y)));
            if (ImGui::IsItemClicked()) c_.state.selection = {};
            acceptDrop(Uuid{});
            handleKeys();
        }
        ImGui::EndChild();
    }

private:
    const std::vector<Entity>& childrenOf(Uuid id) const {
        static const std::vector<Entity> kNone;
        const auto it = children_.find(id);
        return it == children_.end() ? kNone : it->second;
    }

    // ---- creating ---------------------------------------------------------------------------

    void create(const char* name, std::vector<AnyComponent> components, Uuid parent) {
        const Uuid id = generateUuid();
        components.insert(components.begin(), {Name{name}, Hierarchy{parent, nextOrder(c_.world, parent)}});
        c_.act("Add " + quoted(name), {CreateEntity{id, std::move(components)}});
        c_.state.selection = id;
    }

    void addMenuItems(Uuid parent) {
        const Transform pose = parent.isNull() ? inFrontOfCamera(c_.world, 40.0f) : Transform{};
        if (ImGui::MenuItem("Empty")) create("Empty", {Transform{}}, parent);
        if (ImGui::BeginMenu("Voxel model")) {
            c_.world.assets().models.forEach([&](AssetHandle<VoxelModel> handle, const AssetInfo& info, const VoxelModel&) {
                ImGui::PushID(static_cast<int>(handle.index));
                if (ImGui::MenuItem(info.name.c_str()))
                    create(info.name.c_str(), {parent.isNull() ? onSurfaceInView(c_.world) : Transform{}, VoxelModelRef{info.id}}, parent);
                ImGui::PopID();
            });
            ImGui::Separator();
            if (ImGui::MenuItem("New model...")) c_.state.newModel = {.open = true, .name = unusedModelName(c_.world, "Model")};
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Camera")) {
            Transform cameraPose = parent.isNull() ? inFrontOfCamera(c_.world, 0.0f) : Transform{};
            const auto cameras = registry_.view<const ActiveCamera, const WorldTransform>();
            for (const Entity entity : cameras)
                if (parent.isNull()) cameraPose.rotation = toTransform(cameras.get<const WorldTransform>(entity).worldFromLocal).rotation;
            create("Camera", {cameraPose, Camera{}}, parent);
        }
        if (ImGui::MenuItem("Sun light")) {
            const glm::quat rotation = glm::quatLookAt(glm::normalize(glm::vec3(-0.5f, -1.0f, -0.3f)), glm::vec3(0, 1, 0));
            create("Sun light", {Transform{{}, rotation}, SunLight{}}, parent);
        }
        if (ImGui::MenuItem("Point light")) create("Point light", {pose, PointLight{glm::vec3(1.0f), 10.0f, 60.0f}}, parent);
        const bool hasEnvironment = !registry_.view<const Environment>().empty();
        if (ImGui::MenuItem("Scene settings", nullptr, false, !hasEnvironment))
            create("Scene settings", {Environment{{0.2f, 0.42f, 0.85f}, {0.75f, 0.78f, 0.8f}, 0.9f}}, parent);
    }

    void addMenuButton() {
        if (ImGui::Button("Add")) ImGui::OpenPopup("add");
        if (ImGui::BeginPopup("add")) {
            addMenuItems(Uuid{});
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(c_.state.selection.isNull() || holdsActiveCamera(c_.world, c_.state.selection));
        if (ImGui::Button("Delete")) deleteSelection(c_);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        helpTooltip("Drag an entity onto another to make it a child. F2 or double-click: rename. Ctrl+D: duplicate. "
                    "Delete: delete with children. The check box enables or disables one entity, not its children.");
    }

    // ---- deleting and moving ----------------------------------------------------------------

    bool isInside(Uuid id, Uuid ancestor) const {
        while (!id.isNull()) {
            if (id == ancestor) return true;
            const Hierarchy* h = registry_.try_get<Hierarchy>(c_.world.find(id));
            id = h ? h->parent : Uuid{};
        }
        return false;
    }

    // Keeps the entity where it is in the world.
    void reparent(Uuid id, Uuid parent) {
        const Entity entity = c_.world.find(id);
        if (entity == entt::null || isInside(parent, id)) return;
        const Hierarchy* old = registry_.try_get<Hierarchy>(entity);
        if ((old ? old->parent : Uuid{}) == parent) return;
        std::vector<Command> commands{SetComponent{id, Hierarchy{parent, nextOrder(c_.world, parent)}}};
        const std::string name = "Move " + quoted(nameOf(registry_, entity)) + " in the tree";

        const WorldTransform* pose = registry_.try_get<WorldTransform>(entity);
        if (!pose) return c_.act(name, std::move(commands));
        glm::mat4 worldFromParent(1.0f);
        if (const Entity target = c_.world.find(parent); target != entt::null) {
            const WorldTransform* own = registry_.try_get<WorldTransform>(target);
            worldFromParent = own ? own->worldFromLocal : parentMatrix(registry_, target);
        }
        commands.push_back(SetComponent{id, toTransform(glm::inverse(worldFromParent) * pose->worldFromLocal)});
        c_.act(name, std::move(commands));
    }

    void acceptDrop(Uuid parent) {
        if (!ImGui::BeginDragDropTarget()) return;
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kDragType)) {
            Uuid id;
            std::memcpy(&id, payload->Data, sizeof(id));
            reparent(id, parent);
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
        const Uuid selection = c_.state.selection;
        if (selection.isNull() || !c_.state.renaming.isNull() || c_.world.find(selection) == entt::null) return;
        if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || ImGui::GetIO().WantTextInput) return;
        if (ImGui::IsKeyPressed(ImGuiKey_F2)) startRename(selection);
    }

    void drawRename(Uuid id) {
        if (c_.state.focusRename) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-FLT_MIN);
        const bool entered = ImGui::InputText("##rename", &c_.state.renameText,
                                              ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        const bool cancelled = ImGui::IsKeyPressed(ImGuiKey_Escape);
        if (entered || (ImGui::IsItemDeactivated() && !cancelled && !c_.state.focusRename)) {
            if (!c_.state.renameText.empty()) c_.act("Rename entity", {SetComponent{id, Name{c_.state.renameText}}});
            c_.state.renaming = {};
        } else if (cancelled) {
            c_.state.renaming = {};
        }
        c_.state.focusRename = false;
    }

    void drawContextMenu(Entity entity, Uuid id) {
        if (!ImGui::BeginPopupContextItem("context")) return;
        c_.state.selection = id;
        if (ImGui::BeginMenu("Add child")) {
            addMenuItems(id);
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Rename", "F2")) startRename(id);
        if (ImGui::MenuItem("Duplicate", "Ctrl+D")) duplicateSelection(c_);
        const Hierarchy* h = registry_.try_get<Hierarchy>(entity);
        if (ImGui::MenuItem("Move to root", nullptr, false, h && !h->parent.isNull())) reparent(id, Uuid{});
        if (registry_.all_of<Camera>(entity) &&
            ImGui::MenuItem("Make active camera", nullptr, false, !registry_.all_of<ActiveCamera>(entity)))
            c_.act("Change active camera", {SetComponent{id, ActiveCamera{}}});
        ImGui::Separator();
        const bool isCamera = holdsActiveCamera(c_.world, id);
        if (ImGui::MenuItem(isCamera ? "Delete (contains the active camera)" : "Delete", "Del", false, !isCamera)) deleteSelection(c_);
        ImGui::EndPopup();
    }

    void drawNode(Entity entity) {
        const Uuid id = idOf(registry_, entity);
        const std::vector<Entity>& children = childrenOf(id);
        const bool disabled = registry_.all_of<Disabled>(entity);
        ImGui::PushID(static_cast<int>(entt::to_integral(entity)));

        bool enabled = !disabled;
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(1, 1));
        if (ImGui::Checkbox("##enabled", &enabled)) {
            if (enabled) c_.act("Show " + quoted(nameOf(registry_, entity)), {RemoveComponent{id, componentIndex<Disabled>()}});
            else c_.act("Hide " + quoted(nameOf(registry_, entity)), {SetComponent{id, Disabled{}}});
        }
        ImGui::PopStyleVar();
        ImGui::SameLine();

        if (c_.state.renaming == id) {
            drawRename(id);
        } else {
            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen |
                                       ImGuiTreeNodeFlags_SpanAvailWidth;
            if (children.empty()) flags |= ImGuiTreeNodeFlags_Leaf;
            if (c_.state.selection == id) flags |= ImGuiTreeNodeFlags_Selected;
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(disabled ? ImGuiCol_TextDisabled : ImGuiCol_Text));
            const bool active = registry_.all_of<ActiveCamera>(entity);
            const bool open = ImGui::TreeNodeEx("node", flags, "%s%s", nameOf(registry_, entity).c_str(), active ? "  (active)" : "");
            ImGui::PopStyleColor();
            if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) c_.state.selection = id;
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) startRename(id);
            if (ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload(kDragType, &id, sizeof(id));
                ImGui::TextUnformatted(nameOf(registry_, entity).c_str());
                ImGui::EndDragDropSource();
            }
            acceptDrop(id);
            drawContextMenu(entity, id);
            if (open) {
                for (const Entity child : children) drawNode(child);
                ImGui::TreePop();
            }
        }
        ImGui::PopID();
    }

    const PanelContext& c_;
    const entt::registry& registry_;
    ChildIndex children_;
};

} // namespace

void deleteSelection(const PanelContext& c) {
    const Entity entity = c.world.find(c.state.selection);
    if (entity == entt::null) return;
    if (holdsActiveCamera(c.world, c.state.selection)) return c.notify("The active camera cannot be deleted. Make another camera active first.");
    c.act("Delete " + quoted(nameOf(c.world.registry(), entity)), deleteEntity(c.world, c.state.selection));
}

void duplicateSelection(const PanelContext& c) {
    const Entity entity = c.world.find(c.state.selection);
    if (entity == entt::null) return;
    Creation copy = duplicateEntity(c.world, c.state.selection);
    c.act("Duplicate " + quoted(nameOf(c.world.registry(), entity)), std::move(copy.commands));
    c.state.selection = copy.id;
}

void drawScenePanel(const PanelContext& c) {
    if (ImGui::Begin(kSceneWindow)) SceneTree(c).draw();
    ImGui::End();
}

} // namespace vx::editor
