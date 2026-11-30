#pragma once

#include "material/ogre_material.hpp"
#include "material/texture_manager.hpp"
#include "render/renderer.hpp"
#include "scene/scene.hpp"
#include <cstdint>
#include <string>

struct GLFWwindow;

namespace oge {

struct UIActions {
    bool openProjectRequested = false;
    bool importSceneRequested = false;
    bool addLightRequested = false;
    bool addTriggerRequested = false;
    bool exportGameRequested = false;
    bool timelineChanged = false;
    bool toggleRenderModeRequested = false;
    bool openMaterialEditorRequested = false;
    bool closeMaterialEditorRequested = false;

    // PEGO & Audio always-visible panel actions
    bool physicsRebuildRequested = false;
    bool globalGravityChanged = false;
    bool addGeneralAudioRequested = false;
    bool addLocalizedAudioRequested = false;
    bool loadAudioFileRequested = false;
    bool addWaterVolumeRequested = false;
    bool addInteractTriggerRequested = false;
    uint32_t selectObjectIdRequested = 0;

    // Personaje / ALS Character panel actions
    bool importCharacterFbxRequested = false;
    bool importAnimationsFolderRequested = false;
    bool applyCharacterPhysicsRequested = false;
    bool createThirdPersonCameraRequested = false;
    bool createSwimBoxRequested = false;
    bool createWallTouchTriggerRequested = false;

    // OGRE Material Node Editor actions
    bool importTexturesForBaseRequested = false;
    uint32_t targetBaseNodeId = 0;
    bool loadEnvImageRequested = false;
    uint32_t targetEnvNodeId = 0;
    bool bakeLightsRequested = false;
    uint32_t targetMaterialId = 1;
    bool editingEnvironment = false;

    // Entorno (PS2 Rain & Painted Grass) & FEGO (Fluids) actions
    bool createGrassOnSelectedRequested = false;
    bool enterGrassPaintModeRequested = false;
    bool exitGrassPaintModeRequested = false;
    bool clearGrassPaintRequested = false;
    uint32_t targetGrassObjId = 0;

    bool fegoAddContainerRequested = false;
    bool fegoAddInflowRequested = false;
    bool fegoAddOutflowRequested = false;
    bool fegoAddInitialRequested = false;
    bool fegoAddEffectorRequested = false;
    bool fegoRebuildRequested = false;
};

/// Minimalist UI layer for OGE (HUD, OGRE switch, Bloom/Blur panel, Light panel, Timeline, Node Editor).
class EditorUI {
public:
    bool Initialize(GLFWwindow* window);
    void Shutdown();

    void BeginFrame();
    UIActions Draw(
        Scene& scene,
        SceneObject* selectedObject,
        OgreMaterialLibrary& materials,
        const TextureManager& textures,
        bool openContextMenu,
        bool openNodeAddMenu,
        double simulationTimeSec,
        const std::string& statusMessage,
        bool statusIsError,
        RenderMode renderMode,
        bool materialEditorOpen,
        bool playMode,
        float& ogreBloomIntensity,
        float& ogreBlurIntensity,
        float deltaTime,
        bool fbxImportBusy = false,
        bool uvEditMode = false,
        uint32_t grassPaintObjectId = 0
    );
    void EndFrame();

    void ShowStatus(const std::string& message, bool isError);
    bool IsContextMenuOpen() const { return contextMenuOpen_; }
    bool IsMouseOverNodeEditor() const { return mouseOverNodeEditor_; }
    bool IsDraggingNodeInEditor() const { return nodeGrabActive_; }
    bool IsEditingEnvironmentGraph() const { return editingEnvironment_; }
    bool WantCaptureMouse() const;
    bool WantCaptureKeyboard() const;
    bool IsAnyItemActive() const;

    void TriggerNodeGrab(OgreMaterialLibrary& materials, uint32_t activeMaterialId);

private:
    void ApplyMinimalistStyle();
    void DrawRenderModeSwitch(RenderMode renderMode, UIActions& actions);
    void DrawOgrePostFxPanel(float& bloomIntensity, float& blurIntensity);
    void DrawLightPropertiesPanel(SceneObject& lightObj, float topY);
    void DrawPegoAndAudioPanel(
        Scene& scene,
        SceneObject* selectedObject,
        float topY,
        UIActions& actions
    );
    void DrawMaterialNodeEditor(
        const Scene& scene,
        const SceneObject* selectedObject,
        OgreMaterialLibrary& materials,
        const TextureManager& textures,
        bool openNodeAddMenu,
        UIActions& actions
    );
    bool DrawTimelineBar(Scene& scene, const SceneObject* selectedObject, float leftX, float width);

    bool contextMenuOpen_ = false;
    bool contextMenuForObject_ = false;
    std::string contextMenuObjectName_;
    bool mouseOverNodeEditor_ = false;
    bool editingEnvironment_ = false;

    // Node Editor interactive state
    bool nodeGrabActive_ = false;
    uint32_t nodeGrabId_ = 0;
    glm::vec2 nodeGrabOrigPos{0.0f};
    glm::vec2 nodeGrabMouseStart{0.0f};
    bool nodePanActive_ = false;
    glm::vec2 nodePanLastMouse{0.0f};
    bool linkingActive_ = false;
    uint32_t linkFromNodeId_ = 0;
    int linkFromSocket_ = 0;
    bool linkFromIsOutput_ = true;
    glm::vec2 nodeMenuScreenPos{160.0f, 160.0f};

    float toastTimer_ = 0.0f;
    bool toastIsError_ = false;
    std::string toastText_;

    // Real-time FPS performance meter
    float fpsAccumSec_ = 0.0f;
    int fpsFrameCount_ = 0;
    float displayedFps_ = 0.0f;
    float displayedFrameMs_ = 0.0f;

    // Key/combo rebinding capture state inside Personaje tab
    uint32_t capturingClipId_ = 0;
    bool fbxImportBusy_ = false;
    uint32_t grassPaintObjectId_ = 0;
};

} // namespace oge
