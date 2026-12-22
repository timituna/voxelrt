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

    uint32_t nextOrder(Uuid parent) const { // after the last sibling
        uint32_t order = 0;
        for (const Entity child : childrenOf(parent))
            if (const Hierarchy* h = registry_.try_get<Hierarchy>(child)) order = std::max(order, h->order + 1);
        return order;
    }

    static std::string nameText(const std::string& name) { return "\"" + name + "\""; }

    // ---- creating ---------------------------------------------------------------------------

    void create(const char* name, std::vector<AnyComponent> components, Uuid parent) {
        const Uuid id = generateUuid();
        components.insert(components.begin(), {Name{name}, Hierarchy{parent, nextOrder(parent)}});
        c_.act("Add " + nameText(name), {CreateEntity{id, std::move(components)}});
        c_.state.selection = id;
    }

    // A pose in front of the active camera, so that new things appear in view. Root entities only.
    Transform inFrontOfCamera(float distance) const {
        const auto cameras = registry_.view<const ActiveCamera, const WorldTransform>();
        for (const Entity entity : cameras) {
            const glm::mat4& m = cameras.get<const WorldTransform>(entity).worldFromLocal;
            return {glm::vec3(m[3]) - glm::normalize(glm::vec3(m[2])) * distance, {1, 0, 0, 0}};
        }
        return {};
    }

    void addMenuItems(Uuid parent) {
        const Transform pose = parent.isNull() ? inFrontOfCamera(40.0f) : Transform{};
        if (ImGui::MenuItem("Empty")) create("Empty", {Transform{}}, parent);
        if (ImGui::BeginMenu("Voxel model", c_.world.assets().models.count() > 0)) {
            c_.world.assets().models.forEach([&](AssetHandle<VoxelModel> handle, const AssetInfo& info, const VoxelModel&) {
                ImGui::PushID(static_cast<int>(handle.index));
                if (ImGui::MenuItem(info.name.c_str()))
                    create(info.name.c_str(), {Transform{glm::round(pose.position), {1, 0, 0, 0}}, VoxelModelRef{info.id}}, parent);
                ImGui::PopID();
            });
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Camera")) {
            Transform cameraPose = parent.isNull() ? inFrontOfCamera(0.0f) : Transform{};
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
        ImGui::BeginDisabled(c_.state.selection.isNull() || holdsActiveCamera(c_.world.find(c_.state.selection)));
        if (ImGui::Button("Delete")) destroySubtree(c_.world.find(c_.state.selection));
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        helpTooltip("Drag an entity onto another to make it a child. F2 or double-click: rename. Ctrl+D: duplicate. "
                    "Delete: delete with children. The check box enables or disables one entity, not its children.");
    }

    // ---- deleting and moving ----------------------------------------------------------------

    bool holdsActiveCamera(Entity entity) const {
        if (entity == entt::null) return false;
        if (registry_.all_of<ActiveCamera>(entity)) return true;
        const std::vector<Entity>& children = childrenOf(idOf(registry_, entity));
        return std::any_of(children.begin(), children.end(), [&](Entity child) { return holdsActiveCamera(child); });
    }

    void collectDestruction(Entity entity, std::vector<Command>& commands) const { // children first: DestroyEntity rejects parents
        const Uuid id = idOf(registry_, entity);
        for (const Entity child : childrenOf(id)) collectDestruction(child, commands);
        commands.push_back(DestroyEntity{id});
    }
    void destroySubtree(Entity entity) {
        if (entity == entt::null) return;
        std::vector<Command> commands;
        collectDestruction(entity, commands);
        c_.act("Delete " + nameText(nameOf(registry_, entity)), std::move(commands));
    }

    // A copy of the entity and its children, next to it in the tree and in the same place.
    void collectCopies(Entity entity, Uuid parent, uint32_t order, std::vector<Command>& commands) const {
        CreateEntity copy{generateUuid(), {}};
        for (AnyComponent& component : snapshot(registry_, entity)) {
            const bool unique = std::holds_alternative<ActiveCamera>(component) || std::holds_alternative<Environment>(component);
            if (!unique && !std::holds_alternative<Hierarchy>(component)) copy.components.push_back(std::move(component));
        }
        copy.components.push_back(Hierarchy{parent, order});
        const Uuid id = copy.id;
        commands.push_back(std::move(copy));
        uint32_t childOrder = 0;
        for (const Entity child : childrenOf(idOf(registry_, entity))) collectCopies(child, id, childOrder++, commands);
    }
    void duplicate(Entity entity) {
        const Hierarchy* h = registry_.try_get<Hierarchy>(entity);
        const Uuid parent = h ? h->parent : Uuid{};
        std::vector<Command> commands;
        collectCopies(entity, parent, nextOrder(parent), commands);
        c_.state.selection = std::get<CreateEntity>(commands.front()).id;
        c_.act("Duplicate " + nameText(nameOf(registry_, entity)), std::move(commands));
    }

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
        std::vector<Command> commands{SetComponent{id, Hierarchy{parent, nextOrder(parent)}}};
        const std::string name = "Move " + nameText(nameOf(registry_, entity)) + " in the tree";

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
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_D)) duplicate(c_.world.find(selection));
        if (ImGui::IsKeyPressed(ImGuiKey_Delete) && !holdsActiveCamera(c_.world.find(selection)))
            destroySubtree(c_.world.find(selection));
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
        if (ImGui::MenuItem("Duplicate", "Ctrl+D")) duplicate(entity);
        const Hierarchy* h = registry_.try_get<Hierarchy>(entity);
        if (ImGui::MenuItem("Move to root", nullptr, false, h && !h->parent.isNull())) reparent(id, Uuid{});
        if (registry_.all_of<Camera>(entity) &&
            ImGui::MenuItem("Make active camera", nullptr, false, !registry_.all_of<ActiveCamera>(entity)))
            c_.act("Change active camera", {SetComponent{id, ActiveCamera{}}});
        ImGui::Separator();
        const bool isCamera = holdsActiveCamera(entity);
        if (ImGui::MenuItem(isCamera ? "Delete (contains the active camera)" : "Delete", "Del", false, !isCamera))
            destroySubtree(entity);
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
            if (enabled) c_.act("Show " + nameText(nameOf(registry_, entity)), {RemoveComponent{id, componentIndex<Disabled>()}});
            else c_.act("Hide " + nameText(nameOf(registry_, entity)), {SetComponent{id, Disabled{}}});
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

void drawScenePanel(const PanelContext& c) {
    if (ImGui::Begin(kSceneWindow)) SceneTree(c).draw();
    ImGui::End();
}

} // namespace vx::editor
