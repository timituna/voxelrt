// src/editor/editor.h
#pragma once
#include "core/world.h"
#include <vector>

namespace vx::editor {

struct EditorOutput {
    std::vector<Command> commands;
    uint32_t             desiredRenderWidth  = 1280;
    uint32_t             desiredRenderHeight = 720;
    bool                 renderResChanged    = false;
};

class Editor {
public:
    EditorOutput draw(const World& world, void* sceneTextureId, float fps);
    void onEntityDestroyed(const EntityDestroyedEvent& e);
    
private:
    void drawViewport(const World& world, void* sceneTextureId, std::vector<Command>& outCmds);
    void drawScenePanel(const World& world, std::vector<Command>& outCmds);
    void drawInspectorPanel(const World& world, std::vector<Command>& outCmds);
    void drawVoxelEditorPanel(const World& world, std::vector<Command>& outCmds);

    Uuid     selectedEntity_{};
    Uuid     activeModelUuid_{};
    int      editCoord_[3]{0, 0, 0};
    int      editMaterial_ = 1;
    int      resPreset_    = 0; // 0 = 720p, 1 = 1080p
    float    camYaw_       = 0.0f;
    float    camPitch_     = -0.25f;
};

} // namespace vx::editor