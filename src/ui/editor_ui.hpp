#pragma once

#include "material/ogre_material.hpp"
#include "material/texture_manager.hpp"
#include "render/renderer.hpp"
#include "scene/camera.hpp"
#include "scene/scene.hpp"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct GLFWwindow;

namespace oge {

class PolyHavenLibrary;

enum class BlenderBaseAction { None, Open, Refresh, Restore, AddNew, UseOther };

/// "Base de Blender" of a generator, as the panel shows it.
struct BlenderBaseStatus {
    bool saved = false, exists = false, busy = false, creating = false, own = false;
    int models = 0, textures = 0;
    std::string file, error;
    std::vector<std::string> missing; // Extras Animados: given to animations but not in the .blend yet
    bool any = true;                  // Extras Animados: some animation has a weapon or an adornment
    std::vector<std::string> notes;
};

struct UIActions {
    uint32_t extraPreviewObject = 0;  // Character and animation shown with its extras
    uint32_t extraPreviewClip = 0;
    BlenderBaseAction blenderBaseRequest = BlenderBaseAction::None;
    bool blenderBaseCity = false;
    bool blenderBaseExtras = false;   // The request is for the base of Extras Animados
    bool openProjectRequested = false;
    bool importSceneRequested = false;
    bool addLightRequested = false;
    bool addTriggerRequested = false;
    bool exportGameRequested = false;
    bool timelineChanged = false;
    bool toggleRenderModeRequested = false;   // Next engine: NOGRE -> OGRE -> NOGE -> NOGRE
    int renderModeRequest = -1;               // A given engine (RenderMode as int)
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

    // Cinematics tab
    bool openCinematicMenuRequested = false;
    int32_t createCinematicBoxNumber = 0;
    int32_t editCinematicNumber = 0;
    int32_t deleteCinematicNumber = 0;
    uint32_t selectObjectIdRequested = 0;
    bool selectAddRequested = false;     // Shift or Ctrl + click in the Outliner: adds to the selection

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

    // Asset library addon (PolyHaven): an asset was dropped on the node canvas (or double-clicked)
    bool assetLibraryApplyRequested = false;
    int assetLibraryKind = 0;              // 0 = texturas (nodo Base), 1 = HDRI (Entorno)
    std::string assetLibraryAssetId;
    std::string assetLibraryAssetName;
    uint32_t assetLibraryBaseNodeId = 0;   // Base node under the drop point (0 = automatic)
    glm::vec2 assetLibraryCanvasPos{0.0f};
    bool assetLibraryHasCanvasPos = false;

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
    bool fegoBakeFlowmapRequested = false;
    bool fegoUnbakeFlowmapRequested = false;
    uint32_t fegoTargetContainerId = 0;
    bool fegoFollowCharacterRequested = false;
    bool toggleInteractsWithFluidRequested = false;
    uint32_t targetFluidInteractObjId = 0;

    bool lockTriggerToObjectRequested = false;
    uint32_t targetLockTriggerId = 0;
    bool assignWallTriggerToSelectedRequested = false;
    uint32_t targetWallTriggerObjId = 0;

    int gizmoSnapAxis = -1; // 0:+X, 1:-X, 2:+Y, 3:-Y, 4:+Z, 5:-Z
    glm::vec2 gizmoOrbitDelta{0.0f};

    bool startAudioTriggerEyedropperRequested = false;
    uint32_t eyedropperAudioObjId = 0;

    // BOGE (NVIDIA Blast) destructibles panel actions
    bool bogeConvertSelectedRequested = false;
    bool bogeDisableSelectedRequested = false;
    bool bogeRebuildRequested = false;
    bool loadBogeDemoRequested = false;
    uint32_t targetBogeObjId = 0;

    // ZEGO (ZOZO cloth solver) panel actions
    bool zegoConvertRequested = false;
    bool zegoDisableRequested = false;
    bool zegoCreateSheetRequested = false;
    bool zegoBakeRequested = false;
    bool zegoCancelBakeRequested = false;
    bool zegoClearBakesRequested = false;
    bool zegoRedetectSolverRequested = false;
    uint32_t zegoTargetObjId = 0;
    float zegoSheetSize = 2.0f;
    int zegoSheetRes = 48;
    bool zegoSheetVertical = false;

    // OGRE Render Engine PS2 Showcase panel actions
    bool ogreApplyTextureSettingsRequested = false;
    bool ogreBakeAllSceneRequested = false;
    bool addGodRayBoxRequested = false;
    int loadOgreDemoIndex = -1; // 0..kOgreDemoCount-1 = load that built-in OGRE demo
    int loadPegoDemoIndex = -1; // 0..kPegoDemoCount-1 = load that built-in PEGO demo
    int loadCharacterDemoIndex = -1; // 0..kCharacterDemoCount-1 = load that built-in character demo
    int loadEnvironmentDemoIndex = -1; // 0..kEnvironmentDemoCount-1 = load that built-in environment demo
    int loadSoundDemoIndex = -1; // 0..kSoundDemoCount-1 = load that built-in sound demo

    // NPC Companion panel actions
    bool importNpcFbxRequested = false;
    bool importNpcAnimationsFolderRequested = false;
    bool applyNpcPhysicsRequested = false;

    // OGRE Material Manager actions (Shader Editor header)
    uint32_t assignMaterialIdRequested = 0;
    bool createNewMaterialRequested = false;
    bool duplicateMaterialRequested = false;
    uint32_t deleteMaterialIdRequested = 0;
    bool loadVideoForBaseRequested = false;
    uint32_t targetVideoBaseNodeId = 0;
    int activeMaterialSlotIdx = 0;
    bool addMaterialSlotRequested = false;
    bool removeMaterialSlotRequested = false;
    int removeMaterialSlotIdx = 0;

    // Live .blend sync manual / link triggers
    bool syncLinkedBlendRequested = false;
    bool linkBlendFileRequested = false;
};

/// Minimalist UI layer for OGE (HUD, OGRE switch, Bloom/Blur panel, Light panel, Timeline, Node Editor).
// State of the ZEGO bake shown in the ZEGO tab (filled by the editor every frame).
struct ZegoPanelStatus {
    bool solverFound = false;
    std::string solverDir;
    bool running = false;
    std::string stage;
    int currentFrame = 0;
    int totalFrames = 0;
    float elapsedSeconds = 0.0f;
    float remainingSeconds = -1.0f;
    std::string lastMessage;
    bool lastIsError = false;
};

class EditorUI {
public:
    ZegoPanelStatus zegoStatus;
    std::array<BlenderBaseStatus, 2> baseStatus; // Land, city
    BlenderBaseStatus extrasBaseStatus;

    bool Initialize(GLFWwindow* window);
    void Shutdown();
    /// Everything selected now (the active object first), so the Outliner can show it.
    void SetMultiSelection(std::vector<uint32_t> ids) { multiSelection_ = std::move(ids); }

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
        uint32_t grassPaintObjectId = 0,
        const Camera* camera = nullptr,
        uint32_t audioEyedropperSourceId = 0,
        bool wireframeMode = false,
        uint32_t materialAssignObjectId = 0,
        int materialAssignFaceCount = 0,
        bool matAssignBoxActive = false,
        glm::vec2 matAssignBoxMin = {},
        glm::vec2 matAssignBoxMax = {}
    );
    void EndFrame();

    void ShowStatus(const std::string& message, bool isError);
    bool IsContextMenuOpen() const { return contextMenuOpen_; }
    bool IsMouseOverNodeEditor() const { return mouseOverNodeEditor_; }
    bool IsDraggingNodeInEditor() const { return nodeGrabActive_; }
    bool IsPointOverInspectorPanel(float mouseX, float mouseY) const;
    void ScrollInspectorTabs(float wheelYOffset);
    int ActiveInspectorTabIndex() const { return activeInspectorTabIdx_; }
    // Shown in the NOGE tab (the renderer fills them every frame)
    float nogeScale = 1.0f;
    float nogeGpuMs = 0.0f;
    bool IsEditingEnvironmentGraph() const { return editingEnvironment_; }
    bool WantCaptureMouse() const;
    bool WantCaptureKeyboard() const;
    bool IsAnyItemActive() const;

    void TriggerNodeGrab(OgreMaterialLibrary& materials, uint32_t activeMaterialId);

    // Asset library addon shown under the node canvas (nullptr = addon not installed).
    void SetAssetLibrary(PolyHavenLibrary* library) { assetLibrary_ = library; }
    /// Text shown in the viewport header for the current view ("Ortográfica · Superior"); empty = nothing.
    void SetViewportViewLabel(const std::string& label) { viewportViewLabel_ = label; }
    const std::string& ViewportViewLabel() const { return viewportViewLabel_; }
    void Draw3DNavGizmo(const Camera& camera, float rightEdgeX, float topY, UIActions& actions);
    bool IsAssetLibraryVisible() const { return assetLibraryVisible_; }

private:
    void ApplyMinimalistStyle();
    void DrawRenderModeSwitch(RenderMode renderMode, UIActions& actions);
    void DrawOgrePostFxPanel(float& bloomIntensity, float& blurIntensity);
    void DrawOutlinerPanel(
        const Scene& scene,
        const SceneObject* selectedObject,
        float leftX,
        float topY,
        UIActions& actions
    );
    /// Generadores Procedurales, right below the Outliner.
    void DrawProceduralPanel(Scene& scene, const SceneObject* selected, float leftX, float topY, UIActions& actions);
    void DrawExtrasTab(Scene& scene, const SceneObject* selected, UIActions& actions);
    void DrawExtrasBase(UIActions& actions);
    uint32_t extrasObject_ = 0, extrasClip_ = 0;
    int extrasTheme_ = 0;
    bool extrasPreview_ = true;
    void DrawLightPropertiesPanel(SceneObject& lightObj, float topY);
    void DrawPegoAndAudioPanel(
        Scene& scene,
        SceneObject* selectedObject,
        const OgreMaterialLibrary& materials,
        const TextureManager& textures,
        RenderMode renderMode,
        float& ogreBloomIntensity,
        float& ogreBlurIntensity,
        float topY,
        UIActions& actions
    );

    // References to DrawPegoAndAudioPanel's parameters, handed to each inspector tab.
    struct InspectorTabContext {
        Scene& scene;
        SceneObject*& selectedObject;
        const OgreMaterialLibrary& materials;
        const TextureManager& textures;
        RenderMode& renderMode;
        float& ogreBloomIntensity;
        float& ogreBlurIntensity;
        float& topY;
        UIActions& actions;
    };
    // One function per inspector tab (src/ui/inspector/tab_*.cpp).
    void DrawInspectorTabPego(InspectorTabContext& ctx);
    void DrawInspectorTabAudio(InspectorTabContext& ctx);
    void DrawInspectorTabCharacter(InspectorTabContext& ctx);
    void DrawInspectorTabEnvironment(InspectorTabContext& ctx);
    void DrawInspectorTabFego(InspectorTabContext& ctx);
    void DrawInspectorTabBoge(InspectorTabContext& ctx);
    void DrawInspectorTabZego(InspectorTabContext& ctx);
    void DrawInspectorTabOgre(InspectorTabContext& ctx);
    void DrawInspectorTabNoge(InspectorTabContext& ctx);
    void DrawInspectorTabNpcs(InspectorTabContext& ctx);
    void DrawInspectorTabCinematics(InspectorTabContext& ctx);
    // Fade/slide-in of the inspector tab contents when switching tabs (pair with ImGui::PopStyleVar()).
    void PushInspectorTabFade(int tabIdx);

    void DrawMaterialNodeEditor(
        const Scene& scene,
        const SceneObject* selectedObject,
        OgreMaterialLibrary& materials,
        const TextureManager& textures,
        bool openNodeAddMenu,
        UIActions& actions
    );
    bool DrawTimelineBar(Scene& scene, const SceneObject* selectedObject, float leftX, float width);
    // Category tabs + thumbnail grid of the asset library addon (src/ui/editor_ui_asset_library.cpp).
    void DrawAssetLibraryPanel(float x, float y, float width, float height, UIActions& actions);

    PolyHavenLibrary* assetLibrary_ = nullptr;
    std::string viewportViewLabel_;
    bool assetLibraryVisible_ = false;
    int assetLibraryKindShown_ = 0;
    std::string assetLibraryCategory_[2] = {"all", "all"};
    int assetLibraryPendingTab_[2] = {-1, -1};
    char assetLibrarySearch_[2][64] = {};
    std::string assetLibrarySelected_;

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
    float toastAge_ = 0.0f;      // seconds since the current notification appeared (entry animation)
    bool toastIsError_ = false;
    std::string toastText_;

    // Real-time FPS performance meter
    float fpsAccumSec_ = 0.0f;
    int fpsFrameCount_ = 0;
    float displayedFps_ = 0.0f;
    float displayedFrameMs_ = 0.0f;
    bool gizmoDragging_ = false;

    // Key/combo rebinding capture state inside Personaje tab
    uint32_t capturingClipId_ = 0;
    bool fbxImportBusy_ = false;
    uint32_t grassPaintObjectId_ = 0;
    uint32_t audioEyedropperSourceId_ = 0;
    bool outlinerExpanded_ = true;
    float outlinerBottomY_ = 380.0f;
    bool proceduralExpanded_ = true;
    std::vector<uint32_t> multiSelection_;
    TerrainSettings terrainDraft_; // Parameters being edited, applied by "Generar Terreno"
    TerrainSettings terrainSeen_;
    CitySettings cityDraft_, citySeen_;
    void DrawCityTab(Scene& scene, UIActions& actions);
    void ApplyTerrainLook(Scene& scene);
    char outlinerFilter_[64] = {};
    int activeMaterialSlot_ = 0;
    uint32_t lastSelectedSlotObjId_ = 0;

    // Right-hand inspector panel bounds & Alt+Wheel tab scrolling state
    glm::vec2 inspectorPanelMin_{0.0f};
    glm::vec2 inspectorPanelMax_{0.0f};
    bool inspectorPanelBoundsValid_ = false;
    int activeInspectorTabIdx_ = 0;
    // ZEGO "Crear tela nueva" options
    float zegoSheetSize_ = 2.0f;
    int zegoSheetRes_ = 48;
    bool zegoSheetVertical_ = false;
    int pendingInspectorTabSelectIdx_ = -1;
    static constexpr int kInspectorTabCount = 10;
    int32_t selectedCinematic_ = 0;

    // UI animation state
    float postFxPanelBottomY_ = 0.0f; // bottom edge of the OGRE effects panel (relative to the work area)
    int tabFadeIdx_ = -1;
    float tabFadeT_ = 0.0f;
};

} // namespace oge
