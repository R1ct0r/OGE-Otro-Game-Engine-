#pragma once

// Editor-wide state (scene, selection, undo history, async import jobs...).
// Moved verbatim from src/main.cpp during the Step 3 reorganisation (no behaviour change).

#include "addons/addon_manager.hpp"
#include "addons/polyhaven_library.hpp"
#include "animation/scene_evaluator.hpp"
#include "audio/audio_engine.hpp"
#include "character/fbx_importer.hpp"
#include "core/file_dialog.hpp"
#include "core/gl_loader.hpp"
#include "core/paths.hpp"
#include "editor/blender_bases.hpp"
#include "editor/extras_blender_base.hpp"
#include "editor/cinematic_editor.hpp"
#include "editor/extras_preview.hpp"
#include "editor/zego_bake_runner.hpp"
#include "environment/env_systems.hpp"
#include "export/game_exporter.hpp"
#include "import/blend_importer.hpp"
#include "material/light_baker.hpp"
#include "material/ogre_material.hpp"
#include "material/texture_manager.hpp"
#include "physics/boge_world.hpp"
#include "physics/fego_fluid.hpp"
#include "physics/physics_world.hpp"
#include "render/renderer.hpp"
#include "runtime/game_pack.hpp"
#include "runtime/game_runner.hpp"
#include "cinematics/cinematic_player.hpp"
#include "scene/camera.hpp"
#include "scene/demo_scene.hpp"
#include "scene/oge_format.hpp"
#include "scene/scene.hpp"
#include "scene/uv_projection.hpp"
#include "tests/test_report.hpp"
#include "ui/editor_ui.hpp"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace oge_editor {

enum class Transform3DMode : uint8_t {
    None = 0,
    Grab = 1,
    Rotate = 2,
    Scale = 3
};

struct AppState {
    oge::Camera camera;
    oge::EditorUI ui;
    oge::Renderer renderer;
    oge::Scene scene;
    oge::PhysicsWorld physics;
    oge::BogeBlastWorld bogeBlast;
    oge::FegoFluidWorld fegoFluids;
    oge::ZegoBakeRunner zegoBaker; // ZEGO cloth bakes (ZOZO solver in the background)
    oge::ZegoLiveWorld zegoLive;   // ZEGO Vivo: real-time cloth in play mode
    oge::AudioEngine audio;
    oge::OgreMaterialLibrary materials;
    oge::TextureManager textures;

    // Addons (<OGE>/addons): installed by dropping their .zip on the window, active forever.
    oge::AddonManager addons;
    std::unique_ptr<oge::PolyHavenLibrary> assetLibrary; // "asset_library"/"polyhaven" addon, when installed
    std::vector<std::string> droppedFiles;                // From the GLFW drop callback (UTF-8 paths)

    oge::RenderMode renderMode = oge::RenderMode::Normal;
    bool materialEditorOpen = false;
    float ogreBloomIntensity = 0.45f;
    float ogreBlurIntensity = 0.18f;
    std::unordered_map<uint32_t, std::vector<oge::BakedFrameData>> animatedBakedLights;

    std::string activeOgeFilePath;
    oge::BlenderBases blenderBases;
    oge::ExtrasBlenderBase extrasBlenderBase;
    uint32_t selectedObjectId = 0;
    uint32_t lastActiveTriggerId = 0;
    uint32_t audioEyedropperSourceId = 0;
    GLFWcursor* crosshairCursor = nullptr;
    bool middleDragging = false;
    bool firstDragSample = true;
    double lastMouseX = 0.0;
    double lastMouseY = 0.0;
    bool requestContextMenu = false;
    bool requestNodeAddMenu = false;
    bool requestNodeTextures = false;
    bool requestSaveProject = false;
    std::string statusMessage;
    bool statusIsError = false;

    // 3D modal transform, UV edit, Grass Paint, and Material Assigner (Q) state
    bool wireframeMode = false;
    bool uvEditMode = false;
    uint32_t grassPaintObjectId = 0;
    bool grassBrushHoverValid = false;
    glm::vec3 grassBrushHoverWorld{0.0f};
    enum class MatAssignDragMode { None = 0, Add, Remove };
    uint32_t materialAssignObjectId = 0;
    std::vector<uint8_t> materialAssignSelectedFaces;
    int materialAssignHoverFace = -1;
    bool materialAssignDragging = false;
    bool matAssignBoxSelecting = false;
    glm::vec2 matAssignBoxStart{0.0f};
    glm::vec2 matAssignBoxEnd{0.0f};
    MatAssignDragMode materialAssignDragMode = MatAssignDragMode::None;
    int activeMaterialSlotIdx = 0;
    Transform3DMode transformMode = Transform3DMode::None;
    int transformAxis = -1; // -1=free, 0=X, 1=Y, 2=Z
    glm::vec3 transformOrigPos{0.0f};
    glm::quat transformOrigRot{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 transformOrigScale{1.0f};
    glm::vec2 transformOrigUvOffset{0.0f};
    glm::vec2 transformOrigUvScale{1.0f};
    float transformOrigUvRot = 0.0f;
    double transformStartMouseX = 0.0;
    double transformStartMouseY = 0.0;
    /// Every object that G, R or S is moving, as it was when the move began.
    struct TransformItem {
        uint32_t id = 0;
        bool live = false;            // Its place comes from animation or a parent: only its OGE move changes
        bool canScale = true;
        glm::vec3 pos{0.0f}, scale{1.0f};
        glm::quat rot{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3 localPos{0.0f}, localEuler{0.0f}, localScale{1.0f}, initialPos{0.0f};
        glm::quat localRot{1.0f, 0.0f, 0.0f, 0.0f}, initialRot{1.0f, 0.0f, 0.0f, 0.0f};
        bool quatChannels = false;
        bool moved = false, baked = false;
        glm::vec3 movePos{0.0f}, moveScale{1.0f};
        glm::quat moveRot{1.0f, 0.0f, 0.0f, 0.0f};
    };
    std::vector<TransformItem> transformItems;
    glm::vec3 transformPivot{0.0f};   // Middle of everything being moved

    // Several objects selected at once (Shift + click, dragging a box, A). selectedObjectId is the active one.
    std::vector<uint32_t> multiSelectedIds;
    bool boxSelectPending = false;    // Left button down on empty space
    bool boxSelecting = false;        // ... and dragged far enough to be a box
    glm::vec2 boxSelectStart{0.0f}, boxSelectEnd{0.0f};

    bool IsObjectSelected(uint32_t id) const {
        return id != 0 && (id == selectedObjectId || std::find(multiSelectedIds.begin(), multiSelectedIds.end(), id) != multiSelectedIds.end());
    }
    /// The active object first, then the others; only objects that still exist.
    std::vector<uint32_t> SelectedObjectIds() const {
        std::vector<uint32_t> ids;
        if (scene.FindById(selectedObjectId)) ids.push_back(selectedObjectId);
        for (uint32_t id : multiSelectedIds) {
            if (id != selectedObjectId && scene.FindById(id) && std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
        }
        return ids;
    }
    void SelectOnly(uint32_t id) {
        selectedObjectId = id;
        multiSelectedIds.clear();
    }
    void Deselect(uint32_t id) {
        multiSelectedIds.erase(std::remove(multiSelectedIds.begin(), multiSelectedIds.end(), id), multiSelectedIds.end());
        if (id == selectedObjectId) {
            selectedObjectId = multiSelectedIds.empty() ? 0 : multiSelectedIds.back();
            if (!multiSelectedIds.empty()) multiSelectedIds.pop_back();
        }
    }
    /// Shift + click: adds it, makes it the active one, or takes it out if it already was.
    void ToggleSelected(uint32_t id) {
        if (id == 0) return;
        auto it = std::find(multiSelectedIds.begin(), multiSelectedIds.end(), id);
        if (id == selectedObjectId) {
            selectedObjectId = multiSelectedIds.empty() ? 0 : multiSelectedIds.back();
            if (!multiSelectedIds.empty()) multiSelectedIds.pop_back();
        } else {
            if (it != multiSelectedIds.end()) multiSelectedIds.erase(it);
            if (selectedObjectId != 0) multiSelectedIds.push_back(selectedObjectId);
            selectedObjectId = id;
        }
    }

    // Click-through overlapping 3D selection cycle state
    double lastPickMouseX = -1000.0;
    double lastPickMouseY = -1000.0;
    std::vector<uint32_t> lastPickStackIds;
    size_t lastPickCycleIndex = 0;

    // Blender-style 3D Navigation Gizmo smooth camera tween state
    bool camTweenActive = false;
    float camTweenTime = 0.0f;
    float camTweenStartYaw = 0.0f;
    float camTweenStartPitch = 0.0f;
    float camTweenTargetYaw = 0.0f;
    float camTweenTargetPitch = 0.0f;
    // Blender "Auto Perspective": axis views (gizmo click / Numpad 1-3-7) end in an orthographic view;
    // orbiting returns to perspective. Numpad 5 toggles it by hand (then orbiting keeps it).
    bool camTweenToOrtho = false;
    bool orthoIsAuto = false;

    struct UndoCharClipMeta {
        uint32_t id = 0;
        oge::CharacterAnimRole role = oge::CharacterAnimRole::Custom;
        oge::CharacterKeyBinding binding;
        bool loop = true;
        bool upperBodyOnly = false;
        bool hasHoldPoint = false;
        float holdFrame = 0.0f;
        float releaseEndFrame = 0.0f;
        float speedScale = 1.0f;
    };

    struct UndoCharMeta {
        uint32_t id = 0;
        bool characterPhysicsApplied = false;
        float walkSpeed = 2.6f;
        float runSpeed = 5.6f;
        float crouchSpeed = 1.6f;
        float swimSpeed = 2.4f;
        float jumpSpeed = 5.8f;
        bool enableFootIK = true;
        bool enableWallHandIK = true;
        std::vector<UndoCharClipMeta> clips;
    };

    struct UndoEntry {
        std::string label;
        std::vector<oge::SceneObject> objects;
        oge::TimelineState timeline;
        oge::PegoGlobalSettings pegoGlobal;
        oge::ZegoGlobalSettings zegoGlobal;
        oge::Ps2RainSettings rain;
        oge::TerrainSettings terrain;
        oge::CitySettings city;
        std::vector<oge::AnimExtra> animExtras;
        oge::OgreRenderSettings ogreSettings;
        oge::NogeSettings noge;
        bool fegoSimulationActive = true;
        oge::ThirdPersonCameraConfig thirdPersonCamera;
        oge::OgreMaterialLibrary materials;
        oge::RenderMode renderMode = oge::RenderMode::Normal;
        bool materialEditorOpen = false;
        float ogreBloomIntensity = 0.35f;
        float ogreBlurIntensity = 0.25f;
        uint32_t selectedObjectId = 0;
        uint32_t lastActiveTriggerId = 0;
        std::vector<UndoCharMeta> charMeta;
        std::vector<oge::Cinematic> cinematics;
        int32_t startCinematicNumber = 0;
        bool hasFullStructuralAssets = false;
        std::vector<oge::MeshAsset> meshAssets;
        std::vector<oge::CharacterAsset> characterAssets;
        std::shared_ptr<const oge::AssetBase> landBase, cityBase, extrasBase;
    };

    static constexpr size_t kMaxUndoEntries = 30;
    std::deque<UndoEntry> undoStack;
    UndoEntry pendingTransformUndo;
    bool hasPendingTransformUndo = false;
    UndoEntry uiDragStartUndo;
    bool uiDragTracking = false;

    // Copies the ZEGO bake state into the panel status shown by the ZEGO tab.
    void UpdateZegoPanelStatus() {
        zegoBaker.RefreshSolver(scene.zegoGlobal.solverPath);
        oge::ZegoPanelStatus& st = ui.zegoStatus;
        st.solverFound = zegoBaker.SolverFound();
        st.solverDir = zegoBaker.SolverDir();
        st.running = zegoBaker.IsRunning();
        st.stage = zegoBaker.Stage();
        st.currentFrame = zegoBaker.CurrentFrame();
        st.totalFrames = zegoBaker.TotalFrames();
        st.elapsedSeconds = zegoBaker.ElapsedSeconds();
        st.remainingSeconds = zegoBaker.EstimatedRemainingSeconds();
        st.lastMessage = zegoBaker.LastMessage();
        st.lastIsError = zegoBaker.LastMessageIsError();
    }

    UndoEntry CaptureUndoEntry(const std::string& label, bool captureHeavyAssets = false) const {
        UndoEntry e;
        e.label = label;
        e.objects = scene.objects;
        for (auto& obj : e.objects) {
            obj.skinnedCharacterVertices.clear();
            obj.softBodyDeformedVertices.clear();
            obj.fluidRenderVertices.clear();
            obj.fluidSplashPoints.clear();
            obj.grass.clusters.clear();
            obj.grass.rebuildDirty = true;
            obj.physicsBodyId = 0xFFFFFFFFu;
        }
        e.timeline = scene.timeline;
        e.pegoGlobal = scene.pegoGlobal;
        e.zegoGlobal = scene.zegoGlobal;
        e.rain = scene.rain;
        e.terrain = scene.terrain;
        e.city = scene.city;
        e.animExtras = scene.animExtras;
        e.ogreSettings = scene.ogreSettings;
        e.noge = scene.noge;
        e.fegoSimulationActive = scene.fegoSimulationActive;
        e.thirdPersonCamera = scene.thirdPersonCamera;
        e.materials = materials;
        e.renderMode = renderMode;
        e.materialEditorOpen = materialEditorOpen;
        e.ogreBloomIntensity = ogreBloomIntensity;
        e.ogreBlurIntensity = ogreBlurIntensity;
        e.selectedObjectId = selectedObjectId;
        e.lastActiveTriggerId = lastActiveTriggerId;
        e.cinematics = scene.cinematics;
        e.startCinematicNumber = scene.startCinematicNumber;
        for (const auto& ca : scene.characterAssets) {
            UndoCharMeta cm;
            cm.id = ca.id;
            cm.characterPhysicsApplied = ca.characterPhysicsApplied;
            cm.walkSpeed = ca.walkSpeed;
            cm.runSpeed = ca.runSpeed;
            cm.crouchSpeed = ca.crouchSpeed;
            cm.swimSpeed = ca.swimSpeed;
            cm.jumpSpeed = ca.jumpSpeed;
            cm.enableFootIK = ca.enableFootIK;
            cm.enableWallHandIK = ca.enableWallHandIK;
            for (const auto& cl : ca.animations) {
                cm.clips.push_back({
                    cl.id, cl.role, cl.binding, cl.loop, cl.upperBodyOnly,
                    cl.hasHoldPoint, cl.holdFrame, cl.releaseEndFrame, cl.speedScale
                });
            }
            e.charMeta.push_back(std::move(cm));
        }
        if (captureHeavyAssets) {
            e.hasFullStructuralAssets = true;
            e.meshAssets = scene.meshAssets;
            e.characterAssets = scene.characterAssets;
            e.landBase = scene.landBase;
            e.cityBase = scene.cityBase;
            e.extrasBase = scene.extrasBase;
        }
        return e;
    }

    static bool UndoEntriesDiffer(const UndoEntry& a, const UndoEntry& b) {
        if (a.hasFullStructuralAssets || b.hasFullStructuralAssets) return true;
        if (a.objects.size() != b.objects.size()) return true;
        if (a.startCinematicNumber != b.startCinematicNumber || a.cinematics.size() != b.cinematics.size()) return true;
        for (size_t i = 0; i < a.cinematics.size(); ++i) {
            if (a.cinematics[i].number != b.cinematics[i].number || a.cinematics[i].revision != b.cinematics[i].revision) return true;
        }
        if (a.renderMode != b.renderMode ||
            a.materialEditorOpen != b.materialEditorOpen ||
            std::abs(a.ogreBloomIntensity - b.ogreBloomIntensity) > 1e-4f ||
            std::abs(a.ogreBlurIntensity - b.ogreBlurIntensity) > 1e-4f ||
            std::abs(a.timeline.currentFrame - b.timeline.currentFrame) > 1e-3f ||
            std::abs(a.pegoGlobal.gravityZ - b.pegoGlobal.gravityZ) > 1e-4f ||
            a.pegoGlobal.simulationActive != b.pegoGlobal.simulationActive ||
            a.pegoGlobal.solverSubsteps != b.pegoGlobal.solverSubsteps ||
            a.zegoGlobal.quality != b.zegoGlobal.quality ||
            std::abs(a.zegoGlobal.windSpeed - b.zegoGlobal.windSpeed) > 1e-4f ||
            std::abs(a.zegoGlobal.windAngleDeg - b.zegoGlobal.windAngleDeg) > 1e-3f ||
            std::abs(a.zegoGlobal.airDensity - b.zegoGlobal.airDensity) > 1e-6f ||
            a.zegoGlobal.sceneColliders != b.zegoGlobal.sceneColliders ||
            a.zegoGlobal.invisibleFloor != b.zegoGlobal.invisibleFloor ||
            a.zegoGlobal.floorAuto != b.zegoGlobal.floorAuto ||
            std::abs(a.zegoGlobal.floorZ - b.zegoGlobal.floorZ) > 1e-4f ||
            a.zegoGlobal.liveQuality != b.zegoGlobal.liveQuality ||
            a.zegoGlobal.liveMaxActive != b.zegoGlobal.liveMaxActive ||
            std::abs(a.zegoGlobal.liveMaxDistance - b.zegoGlobal.liveMaxDistance) > 1e-3f ||
            a.zegoGlobal.livePresettle != b.zegoGlobal.livePresettle ||
            !(a.terrain == b.terrain) ||
            !(a.city == b.city) ||
            a.animExtras != b.animExtras ||
            a.rain.enabled != b.rain.enabled ||
            std::abs(a.rain.intensity - b.rain.intensity) > 1e-3f ||
            std::abs(a.rain.fallSpeed - b.rain.fallSpeed) > 1e-2f ||
            glm::length(a.rain.windXY - b.rain.windXY) > 1e-3f ||
            std::abs(a.rain.fogInfluence - b.rain.fogInfluence) > 1e-3f ||
            a.ogreSettings.preset != b.ogreSettings.preset ||
            !(a.noge == b.noge) ||
            a.ogreSettings.gsResolution != b.ogreSettings.gsResolution ||
            a.ogreSettings.textureFilter != b.ogreSettings.textureFilter ||
            a.ogreSettings.clutPaletteQuantize != b.ogreSettings.clutPaletteQuantize ||
            std::abs(a.ogreSettings.exposure - b.ogreSettings.exposure) > 1e-3f ||
            std::abs(a.ogreSettings.motionBlurAmount - b.ogreSettings.motionBlurAmount) > 1e-3f ||
            std::abs(a.ogreSettings.surfaceMicroGrit - b.ogreSettings.surfaceMicroGrit) > 1e-3f ||
            a.fegoSimulationActive != b.fegoSimulationActive ||
            a.thirdPersonCamera.enabled != b.thirdPersonCamera.enabled ||
            a.thirdPersonCamera.cameraCullingEnabled != b.thirdPersonCamera.cameraCullingEnabled ||
            std::abs(a.thirdPersonCamera.cullingMarginMeters - b.thirdPersonCamera.cullingMarginMeters) > 1e-4f ||
            std::abs(a.thirdPersonCamera.distanceMeters - b.thirdPersonCamera.distanceMeters) > 1e-4f ||
            std::abs(a.thirdPersonCamera.heightOffsetMeters - b.thirdPersonCamera.heightOffsetMeters) > 1e-4f ||
            std::abs(a.thirdPersonCamera.shoulderOffsetMeters - b.thirdPersonCamera.shoulderOffsetMeters) > 1e-4f) {
            return true;
        }
        for (size_t i = 0; i < a.objects.size(); ++i) {
            const auto& oa = a.objects[i];
            const auto& ob = b.objects[i];
            if (oa.id != ob.id || oa.shape != ob.shape || oa.motion != ob.motion ||
                oa.physicsEnabled != ob.physicsEnabled || oa.pegoType != ob.pegoType ||
                oa.pegoPreset != ob.pegoPreset || oa.collisionShape != ob.collisionShape ||
                oa.materialId != ob.materialId ||
                glm::length(oa.position - ob.position) > 1e-4f ||
                glm::length(oa.initialPosition - ob.initialPosition) > 1e-4f ||
                glm::length(oa.scale - ob.scale) > 1e-4f ||
                oa.ogeMoved != ob.ogeMoved ||
                glm::length(oa.ogeMovePos - ob.ogeMovePos) > 1e-4f ||
                glm::length(oa.ogeMoveScale - ob.ogeMoveScale) > 1e-4f ||
                std::abs(glm::dot(oa.ogeMoveRot, ob.ogeMoveRot)) < 0.9999f ||
                std::abs(glm::dot(oa.rotation, ob.rotation)) < 0.9999f ||
                glm::length(oa.uvOffset - ob.uvOffset) > 1e-4f ||
                glm::length(oa.uvScale - ob.uvScale) > 1e-4f ||
                std::abs(oa.uvRotationRad - ob.uvRotationRad) > 1e-4f ||
                std::abs(oa.material.massKg - ob.material.massKg) > 1e-3f ||
                std::abs(oa.material.friction - ob.material.friction) > 1e-3f ||
                std::abs(oa.material.restitution - ob.material.restitution) > 1e-3f ||
                std::abs(oa.material.gravityFactor - ob.material.gravityFactor) > 1e-3f ||
                std::abs(oa.light.intensity - ob.light.intensity) > 1e-3f ||
                glm::length(oa.light.color - ob.light.color) > 1e-3f ||
                oa.trigger.action != ob.trigger.action ||
                std::abs(oa.trigger.strength - ob.trigger.strength) > 1e-3f ||
                oa.trigger.targetObjectId != ob.trigger.targetObjectId ||
                oa.trigger.interactPlayMode != ob.trigger.interactPlayMode ||
                oa.trigger.playVideoOnInteract != ob.trigger.playVideoOnInteract ||
                oa.trigger.animTriggerLoop != ob.trigger.animTriggerLoop ||
                oa.trigger.audioActivation != ob.trigger.audioActivation ||
                oa.trigger.cinematicNumber != ob.trigger.cinematicNumber ||
                oa.trigger.cinematicOnce != ob.trigger.cinematicOnce ||
                oa.trigger.lockedToObject != ob.trigger.lockedToObject ||
                glm::length(oa.trigger.lockedLocalOffset - ob.trigger.lockedLocalOffset) > 1e-4f ||
                oa.audio.spatialMode != ob.audio.spatialMode ||
                std::abs(oa.audio.volume - ob.audio.volume) > 1e-3f ||
                oa.audio.audioAssetId != ob.audio.audioAssetId ||
                oa.audio.playOnTriggerOnly != ob.audio.playOnTriggerOnly ||
                oa.audio.playOncePerTrigger != ob.audio.playOncePerTrigger ||
                oa.audio.linkedTriggerId != ob.audio.linkedTriggerId ||
                oa.grass.enabled != ob.grass.enabled ||
                oa.grass.objectCullingEnabled != ob.grass.objectCullingEnabled ||
                std::abs(oa.grass.heightMeters - ob.grass.heightMeters) > 1e-3f ||
                std::abs(oa.grass.densityPerSqM - ob.grass.densityPerSqM) > 1e-2f ||
                oa.grass.paintMask.size() != ob.grass.paintMask.size() ||
                oa.fluid.role != ob.fluid.role ||
                oa.fluid.preset != ob.fluid.preset ||
                oa.fluid.followCharacter != ob.fluid.followCharacter ||
                oa.fluid.bakedFlowmap != ob.fluid.bakedFlowmap ||
                oa.interactsWithFluid != ob.interactsWithFluid ||
                std::abs(oa.fluid.sizeX - ob.fluid.sizeX) > 1e-3f ||
                std::abs(oa.fluid.sizeY - ob.fluid.sizeY) > 1e-3f ||
                std::abs(oa.fluid.maxDepth - ob.fluid.maxDepth) > 1e-3f ||
                std::abs(oa.fluid.emitRateMetersPerSec - ob.fluid.emitRateMetersPerSec) > 1e-3f ||
                oa.zego.enabled != ob.zego.enabled ||
                oa.zego.preset != ob.zego.preset ||
                oa.zego.pinMode != ob.zego.pinMode ||
                oa.zego.bake != ob.zego.bake ||
                std::abs(oa.zego.densityKgM2 - ob.zego.densityKgM2) > 1e-5f ||
                std::abs(oa.zego.stiffness - ob.zego.stiffness) > 1e-3f ||
                std::abs(oa.zego.poissonRatio - ob.zego.poissonRatio) > 1e-5f ||
                std::abs(oa.zego.bendStiffness - ob.zego.bendStiffness) > 1e-4f ||
                std::abs(oa.zego.strainLimit - ob.zego.strainLimit) > 1e-5f ||
                std::abs(oa.zego.friction - ob.zego.friction) > 1e-4f ||
                std::abs(oa.zego.thicknessMm - ob.zego.thicknessMm) > 1e-4f ||
                oa.zego.liveInteraction != ob.zego.liveInteraction ||
                std::abs(oa.zego.liveFollow - ob.zego.liveFollow) > 1e-4f ||
                oa.boge.enabled != ob.boge.enabled ||
                oa.boge.complexity != ob.boge.complexity ||
                oa.boge.fragmentCount != ob.boge.fragmentCount ||
                std::abs(oa.boge.bondStrength - ob.boge.bondStrength) > 1e-3f ||
                std::abs(oa.boge.impactThreshold - ob.boge.impactThreshold) > 1e-3f ||
                std::abs(oa.boge.damageRadiusMeters - ob.boge.damageRadiusMeters) > 1e-3f ||
                std::abs(oa.boge.scatterImpulse - ob.boge.scatterImpulse) > 1e-3f ||
                std::abs(oa.boge.fragmentMassScale - ob.boge.fragmentMassScale) > 1e-3f ||
                oa.boge.supportAnchoredBase != ob.boge.supportAnchoredBase ||
                oa.boge.prebakedDebrisFadeOut != ob.boge.prebakedDebrisFadeOut ||
                glm::length(oa.boge.interiorColor - ob.boge.interiorColor) > 1e-3f ||
                oa.boge.randomSeed != ob.boge.randomSeed ||
                oa.boge.destroyActions.size() != ob.boge.destroyActions.size() ||
                oa.godRay.intensity != ob.godRay.intensity ||
                oa.godRay.beamDensity != ob.godRay.beamDensity ||
                oa.godRay.beamPitchDeg != ob.godRay.beamPitchDeg ||
                oa.godRay.beamYawDeg != ob.godRay.beamYawDeg ||
                oa.godRay.edgeSoftness != ob.godRay.edgeSoftness ||
                oa.godRay.dustSpeed != ob.godRay.dustSpeed ||
                oa.godRay.alignToSunLight != ob.godRay.alignToSunLight ||
                glm::length(oa.godRay.color - ob.godRay.color) > 1e-3f ||
                oa.npc.characterAssetId != ob.npc.characterAssetId ||
                oa.npc.enabled != ob.npc.enabled ||
                std::abs(oa.npc.followDistanceMeters - ob.npc.followDistanceMeters) > 1e-3f ||
                std::abs(oa.npc.leadAheadRatio - ob.npc.leadAheadRatio) > 1e-3f ||
                std::abs(oa.npc.walkSpeed - ob.npc.walkSpeed) > 1e-3f ||
                std::abs(oa.npc.runSpeed - ob.npc.runSpeed) > 1e-3f ||
                oa.animationChannels.size() != ob.animationChannels.size()) {
                return true;
            }
        }
        if (a.charMeta.size() != b.charMeta.size()) return true;
        for (size_t i = 0; i < a.charMeta.size(); ++i) {
            const auto& ca = a.charMeta[i];
            const auto& cb = b.charMeta[i];
            if (ca.characterPhysicsApplied != cb.characterPhysicsApplied ||
                std::abs(ca.walkSpeed - cb.walkSpeed) > 1e-3f ||
                std::abs(ca.runSpeed - cb.runSpeed) > 1e-3f ||
                std::abs(ca.swimSpeed - cb.swimSpeed) > 1e-3f ||
                std::abs(ca.jumpSpeed - cb.jumpSpeed) > 1e-3f ||
                ca.enableFootIK != cb.enableFootIK ||
                ca.enableWallHandIK != cb.enableWallHandIK ||
                ca.clips.size() != cb.clips.size()) {
                return true;
            }
            for (size_t k = 0; k < ca.clips.size(); ++k) {
                if (ca.clips[k].binding.kind != cb.clips[k].binding.kind ||
                    ca.clips[k].binding.primaryKey != cb.clips[k].binding.primaryKey ||
                    ca.clips[k].binding.modifierMask != cb.clips[k].binding.modifierMask) {
                    return true;
                }
            }
        }
        if (a.materials.Graphs().size() != b.materials.Graphs().size() ||
            a.materials.GetEnvironmentGraph().nodes.size() != b.materials.GetEnvironmentGraph().nodes.size() ||
            a.materials.GetEnvironmentGraph().links.size() != b.materials.GetEnvironmentGraph().links.size()) {
            return true;
        }
        for (const auto& [mid, ga] : a.materials.Graphs()) {
            const auto* gb = b.materials.FindGraph(mid);
            if (!gb || ga.name != gb->name || ga.nodes.size() != gb->nodes.size() || ga.links.size() != gb->links.size()) return true;
            for (size_t ni = 0; ni < ga.nodes.size(); ++ni) {
                const auto& na = ga.nodes[ni];
                const auto& nb = gb->nodes[ni];
                if (na.id != nb.id ||
                    glm::length(na.canvasPos - nb.canvasPos) > 0.5f ||
                    glm::length(na.baseColor - nb.baseColor) > 1e-3f ||
                    std::abs(na.alpha - nb.alpha) > 1e-3f ||
                    std::abs(na.roughness - nb.roughness) > 1e-3f ||
                    std::abs(na.metallic - nb.metallic) > 1e-3f ||
                    na.textureId != nb.textureId ||
                    na.envTextureId != nb.envTextureId) {
                    return true;
                }
            }
        }
        return false;
    }

    void PushUndoSnapshot(UndoEntry entry) {
        if (!undoStack.empty() && !UndoEntriesDiffer(undoStack.back(), entry)) {
            return;
        }
        undoStack.push_back(std::move(entry));
        if (undoStack.size() > kMaxUndoEntries) {
            undoStack.pop_front();
        }
    }

    void PushCurrentUndoSnapshot(const std::string& label, bool captureHeavy = false) {
        PushUndoSnapshot(CaptureUndoEntry(label, captureHeavy));
    }

    bool PerformUndo(bool rebuildGpuAndPhysics = true) {
        if (playMode) return false;
        if (transformMode != Transform3DMode::None) {
            CancelTransform();
        }
        if (undoStack.empty()) {
            statusMessage = "Nada que deshacer (Ctrl+Z)";
            statusIsError = false;
            return false;
        }

        UndoEntry e = std::move(undoStack.back());
        undoStack.pop_back();

        if (e.hasFullStructuralAssets) {
            scene.meshAssets = std::move(e.meshAssets);
            scene.characterAssets = std::move(e.characterAssets);
            scene.landBase = e.landBase;
            scene.cityBase = e.cityBase;
            scene.extrasBase = e.extrasBase;
        } else {
            for (const auto& cm : e.charMeta) {
                if (auto* ca = scene.FindCharacterAsset(cm.id)) {
                    ca->characterPhysicsApplied = cm.characterPhysicsApplied;
                    ca->walkSpeed = cm.walkSpeed;
                    ca->runSpeed = cm.runSpeed;
                    ca->crouchSpeed = cm.crouchSpeed;
                    ca->swimSpeed = cm.swimSpeed;
                    ca->jumpSpeed = cm.jumpSpeed;
                    ca->enableFootIK = cm.enableFootIK;
                    ca->enableWallHandIK = cm.enableWallHandIK;
                    for (const auto& clMeta : cm.clips) {
                        for (auto& cl : ca->animations) {
                            if (cl.id == clMeta.id) {
                                cl.role = clMeta.role;
                                cl.binding = clMeta.binding;
                                cl.loop = clMeta.loop;
                                cl.upperBodyOnly = clMeta.upperBodyOnly;
                                cl.hasHoldPoint = clMeta.hasHoldPoint;
                                cl.holdFrame = clMeta.holdFrame;
                                cl.releaseEndFrame = clMeta.releaseEndFrame;
                                cl.speedScale = clMeta.speedScale;
                                break;
                            }
                        }
                    }
                }
            }
        }

        scene.objects = std::move(e.objects);
        for (auto& obj : scene.objects) {
            if (obj.shape == oge::ShapeType::Character || obj.shape == oge::ShapeType::Npc) {
                if (const auto* ca = scene.FindCharacterAsset(obj.characterAssetId)) {
                    obj.skinnedCharacterVertices.resize(ca->bindVertices.size());
                    for (size_t vi = 0; vi < ca->bindVertices.size(); ++vi) {
                        obj.skinnedCharacterVertices[vi].position = ca->bindVertices[vi].position;
                        obj.skinnedCharacterVertices[vi].normal = ca->bindVertices[vi].normal;
                        obj.skinnedCharacterVertices[vi].color = ca->bindVertices[vi].color;
                    }
                }
            }
        }
        scene.timeline = e.timeline;
        scene.pegoGlobal = e.pegoGlobal;
        scene.zegoGlobal = e.zegoGlobal;
        scene.rain = e.rain;
        scene.terrain = e.terrain;
        scene.city = e.city;
        scene.animExtras = e.animExtras;
        scene.ogreSettings = e.ogreSettings;
        scene.noge = e.noge;
        scene.fegoSimulationActive = e.fegoSimulationActive;
        scene.thirdPersonCamera = e.thirdPersonCamera;
        for (auto& obj : scene.objects) {
            obj.grass.rebuildDirty = true;
        }
        scene.thirdPersonCamera.initialized = false;
        materials = std::move(e.materials);
        renderMode = e.renderMode;
        materialEditorOpen = e.materialEditorOpen;
        ogreBloomIntensity = e.ogreBloomIntensity;
        ogreBlurIntensity = e.ogreBlurIntensity;
        selectedObjectId = e.selectedObjectId;
        lastActiveTriggerId = e.lastActiveTriggerId;
        scene.cinematics = std::move(e.cinematics);
        scene.startCinematicNumber = e.startCinematicNumber;

        oge::EvaluateSceneAtFrame(scene, scene.timeline.currentFrame);
        if (rebuildGpuAndPhysics) {
            textures.ApplyGsTextureSettings(
                static_cast<int>(scene.ogreSettings.textureFilter),
                scene.ogreSettings.clutPaletteQuantize,
                scene.ogreSettings.clutColorLevels
            );
            if (e.hasFullStructuralAssets) {
                renderer.UploadSceneAssets(scene);
                ResetBlendWatcher();
            }
            oge::SyncBakedLightsForScene(animatedBakedLights, scene.timeline.currentFrame, renderer);
            bogeBlast.Clear(&physics);
            physics.BuildFromScene(scene);
            bogeBlast.BuildFromScene(scene, physics);
            fegoFluids.BuildFromScene(scene, &physics);
            characterSession.Reset(scene);
        }
        statusMessage = "Deshecho: " + e.label;
        statusIsError = false;
        return true;
    }

    // Background non-blocking FBX importer state (prevents Windows AppHang while Blender parses large FBX batches)
    struct AsyncFbxJob {
        enum class Kind { None, Character, Animations, Npc, NpcAnimations };
        std::thread worker;
        std::atomic<bool> active{false};
        std::atomic<bool> completed{false};
        Kind kind = Kind::None;
        bool ok = false;
        std::string errorMsg;
        oge::CharacterAsset resultChar;
        int importedAnimCount = 0;

        void JoinIfNeeded() {
            if (worker.joinable()) {
                worker.join();
            }
            active = false;
            completed = false;
            kind = Kind::None;
        }
    } fbxJob;

    struct AsyncBlendSyncJob {
        std::thread worker;
        std::atomic<bool> active{false};
        std::atomic<bool> completed{false};
        bool ok = false;
        bool manualTrigger = false;
        std::string errorMsg;
        std::string sourcePath;
        oge::Scene resultScene;

        void JoinIfNeeded() {
            if (worker.joinable()) {
                worker.join();
            }
            active = false;
            completed = false;
        }
    } blendSyncJob;

    std::string watchedBlendPath;
    std::filesystem::file_time_type lastWatchedBlendWriteTime{};
    bool hasWatchedBlendTimestamp = false;
    double blendSyncPollCooldown = 0.0;
    bool blendSyncPendingChange = false;
    double blendSyncDebounceTimer = 0.0;
    std::filesystem::file_time_type pendingBlendWriteTime{};

    void ResetBlendWatcher() {
        blendSyncPendingChange = false;
        blendSyncDebounceTimer = 0.0;
        blendSyncPollCooldown = 0.6;
        watchedBlendPath = scene.linkedBlendPath;
        hasWatchedBlendTimestamp = false;
        if (!watchedBlendPath.empty()) {
            std::error_code ec;
            const std::filesystem::path bp(std::u8string(watchedBlendPath.begin(), watchedBlendPath.end()));
            if (std::filesystem::exists(bp, ec)) {
                lastWatchedBlendWriteTime = std::filesystem::last_write_time(bp, ec);
                hasWatchedBlendTimestamp = !ec;
            }
        }
    }

    int MergeSyncedBlendScene(
        oge::Scene&& blendScene,
        int& outAdded,
        int& outUpdated,
        int& outRemoved,
        bool uploadToGpu = true
    ) {
        outAdded = 0;
        outUpdated = 0;
        outRemoved = 0;

        PushCurrentUndoSnapshot("Sincronizar .blend", true);

        std::unordered_map<uint32_t, const oge::MeshAsset*> oldAssetMap;
        for (const auto& ma : scene.meshAssets) oldAssetMap[ma.id] = &ma;

        std::unordered_map<uint32_t, const oge::MeshAsset*> blendAssetMap;
        for (const auto& ma : blendScene.meshAssets) blendAssetMap[ma.id] = &ma;

        uint32_t nextAssetId = 1;
        for (const auto& ma : scene.meshAssets) nextAssetId = std::max(nextAssetId, ma.id + 1);

        std::unordered_map<uint64_t, uint32_t> blendToOgeAssetId; // (Blender asset, cube projected in OGE) -> OGE asset
        std::vector<oge::MeshAsset> nextMeshAssets;
        // UVs made in OGE with U live in the mesh: Blender's fresh copy must get them again
        auto hasOgeUvs = [&](const oge::SceneObject& o) {
            auto flagged = [&](uint32_t aid) {
                auto it = oldAssetMap.find(aid);
                return it != oldAssetMap.end() && it->second->cubeProjectedUvs;
            };
            if (flagged(o.meshAssetId)) return true;
            for (const auto& mf : o.meshFrames) {
                if (flagged(mf.meshAssetId)) return true;
            }
            return false;
        };

        // First match existing objects against blendScene.objects by name
        std::vector<bool> blendMatched(blendScene.objects.size(), false);
        std::vector<bool> oldMatched(scene.objects.size(), false);
        std::vector<size_t> oldToBlendIdx(scene.objects.size(), SIZE_MAX);

        auto findBestBlendIdx = [&](const std::string& name) -> size_t {
            for (size_t bi = 0; bi < blendScene.objects.size(); ++bi) {
                if (!blendMatched[bi] && blendScene.objects[bi].name == name) {
                    return bi;
                }
            }
            return SIZE_MAX;
        };

        // Pass 1: match objects already flagged as fromBlendSource first
        for (size_t oi = 0; oi < scene.objects.size(); ++oi) {
            if (!scene.objects[oi].fromBlendSource) continue;
            const size_t bi = findBestBlendIdx(scene.objects[oi].name);
            if (bi != SIZE_MAX) {
                blendMatched[bi] = true;
                oldMatched[oi] = true;
                oldToBlendIdx[oi] = bi;
            }
        }
        // Pass 2: fallback match non-helper meshes/lights by name (handles legacy .oge imported before v15)
        for (size_t oi = 0; oi < scene.objects.size(); ++oi) {
            if (oldMatched[oi]) continue;
            const auto sh = scene.objects[oi].shape;
            if (sh == oge::ShapeType::Trigger || sh == oge::ShapeType::Audio ||
                sh == oge::ShapeType::Fluid || sh == oge::ShapeType::Character ||
                sh == oge::ShapeType::GodRay || sh == oge::ShapeType::Npc) {
                continue;
            }
            const size_t bi = findBestBlendIdx(scene.objects[oi].name);
            if (bi != SIZE_MAX) {
                blendMatched[bi] = true;
                oldMatched[oi] = true;
                oldToBlendIdx[oi] = bi;
            }
        }

        auto ensureBlendAssetRemapped = [&](uint32_t blendAid, bool cubeUvs = false) -> uint32_t {
            if (blendAid == 0) return 0;
            const uint64_t key = (static_cast<uint64_t>(blendAid) << 1) | (cubeUvs ? 1u : 0u);
            auto it = blendToOgeAssetId.find(key);
            if (it != blendToOgeAssetId.end()) return it->second;
            auto bIt = blendAssetMap.find(blendAid);
            if (bIt == blendAssetMap.end()) return 0;
            oge::MeshAsset copy = *bIt->second;
            copy.id = nextAssetId++;
            if (cubeUvs && copy.vertices.size() >= 3) oge::CubeProjectMeshUvs(copy);
            blendToOgeAssetId[key] = copy.id;
            nextMeshAssets.push_back(std::move(copy));
            return blendToOgeAssetId[key];
        };

        // Keep existing mesh assets needed by OGE-created (unmatched non-blend) objects
        std::unordered_map<uint32_t, uint32_t> keptOldAssets;
        auto keepOldAsset = [&](uint32_t oldAid) -> uint32_t {
            if (oldAid == 0) return 0;
            auto it = keptOldAssets.find(oldAid);
            if (it != keptOldAssets.end()) return it->second;
            auto oIt = oldAssetMap.find(oldAid);
            if (oIt == oldAssetMap.end()) return 0;
            oge::MeshAsset copy = *oIt->second;
            nextMeshAssets.push_back(std::move(copy));
            keptOldAssets[oldAid] = oldAid;
            return oldAid;
        };

        uint32_t nextObjId = 1;
        for (const auto& o : scene.objects) nextObjId = std::max(nextObjId, o.id + 1);
        uint32_t nextMatId = AllocateUniqueMaterialId();

        std::unordered_map<uint32_t, uint32_t> blendObjToOgeObj;
        std::vector<oge::SceneObject> mergedObjects;
        mergedObjects.reserve(scene.objects.size() + blendScene.objects.size());

        // Apply updates & retain OGE-exclusive objects
        for (size_t oi = 0; oi < scene.objects.size(); ++oi) {
            oge::SceneObject& cur = scene.objects[oi];
            if (oldMatched[oi]) {
                const oge::SceneObject& src = blendScene.objects[oldToBlendIdx[oi]];
                const bool ogeUvs = hasOgeUvs(cur);
                cur.fromBlendSource = true;
                cur.shape = src.shape;
                cur.halfExtents = src.halfExtents;
                cur.meshAssetId = ensureBlendAssetRemapped(src.meshAssetId, ogeUvs);
                cur.parentInverse = src.parentInverse;
                cur.localPosition = src.localPosition;
                cur.localEulerXYZ = src.localEulerXYZ;
                cur.localRotation = src.localRotation;
                cur.localScale = src.localScale;
                cur.hasQuaternionChannels = src.hasQuaternionChannels;
                cur.initialPosition = src.initialPosition;
                cur.initialRotation = src.initialRotation;
                cur.position = src.position;
                cur.rotation = src.rotation;
                cur.scale = src.scale;
                cur.initialColor = src.initialColor;
                cur.color = src.color;
                cur.animationChannels = src.animationChannels;
                cur.drivers = src.drivers;
                cur.pathDuration = src.pathDuration;
                cur.initialPathEvalTime = src.initialPathEvalTime;
                cur.meshFrames = src.meshFrames;
                for (auto& mf : cur.meshFrames) mf.meshAssetId = ensureBlendAssetRemapped(mf.meshAssetId, ogeUvs);
                cur.instanceFrames = src.instanceFrames;
                for (auto& inf : cur.instanceFrames) inf.prototypeAssetId = ensureBlendAssetRemapped(inf.prototypeAssetId);
                if (src.shape == oge::ShapeType::Light) {
                    cur.light = src.light;
                }
                if (cur.ogeMoved) { // What was moved in OGE stays moved, wherever Blender puts it now
                    cur.ogeMoveBaked = !src.HasLivePlacement();
                    if (cur.ogeMoveBaked) {
                        const glm::quat q = glm::normalize(cur.ogeMoveRot);
                        cur.position = cur.initialPosition = cur.localPosition = src.position + cur.ogeMovePos;
                        cur.rotation = cur.initialRotation = cur.localRotation = glm::normalize(q * src.rotation);
                        cur.scale = cur.localScale = src.scale * cur.ogeMoveScale;
                        cur.localEulerXYZ = oge::QuaternionToEulerXYZ(cur.rotation);
                        cur.hasQuaternionChannels = true;
                    }
                }
                cur.grass.rebuildDirty = true;
                cur.physicsBodyId = 0xFFFFFFFFu;
                if (cur.boge.enabled) {
                    cur.boge.runtimeFractured = false;
                    cur.boge.renderChunks.clear();
                    ++cur.boge.geometryRevision;
                }
                blendObjToOgeObj[src.id] = cur.id;
                mergedObjects.push_back(std::move(cur));
                ++outUpdated;
            } else if (cur.fromBlendSource) {
                if (selectedObjectId == cur.id) selectedObjectId = 0;
                ++outRemoved;
            } else {
                keepOldAsset(cur.meshAssetId);
                for (const auto& mf : cur.meshFrames) keepOldAsset(mf.meshAssetId);
                for (const auto& inf : cur.instanceFrames) keepOldAsset(inf.prototypeAssetId);
                cur.physicsBodyId = 0xFFFFFFFFu;
                mergedObjects.push_back(std::move(cur));
            }
        }

        // Append newly added Blender objects
        std::vector<size_t> newObjIndicesInMerged;
        for (size_t bi = 0; bi < blendScene.objects.size(); ++bi) {
            if (blendMatched[bi]) continue;
            oge::SceneObject added = blendScene.objects[bi];
            const uint32_t origBlendId = added.id;
            added.id = nextObjId++;
            added.materialId = nextMatId++;
            added.fromBlendSource = true;
            added.meshAssetId = ensureBlendAssetRemapped(added.meshAssetId);
            for (auto& mf : added.meshFrames) mf.meshAssetId = ensureBlendAssetRemapped(mf.meshAssetId);
            for (auto& inf : added.instanceFrames) inf.prototypeAssetId = ensureBlendAssetRemapped(inf.prototypeAssetId);
            blendObjToOgeObj[origBlendId] = added.id;
            newObjIndicesInMerged.push_back(mergedObjects.size());
            mergedObjects.push_back(std::move(added));
            ++outAdded;
        }

        // Remap parentId & constraints for matched and new Blender objects using blendScene hierarchy
        for (size_t bi = 0; bi < blendScene.objects.size(); ++bi) {
            const auto& bSrc = blendScene.objects[bi];
            auto ogeIt = blendObjToOgeObj.find(bSrc.id);
            if (ogeIt == blendObjToOgeObj.end()) continue;
            const uint32_t targetOgeId = ogeIt->second;
            for (auto& mo : mergedObjects) {
                if (mo.id != targetOgeId) continue;
                if (bSrc.parentId != 0) {
                    auto pIt = blendObjToOgeObj.find(bSrc.parentId);
                    mo.parentId = (pIt != blendObjToOgeObj.end()) ? pIt->second : 0;
                } else {
                    mo.parentId = 0;
                }
                mo.constraints = bSrc.constraints;
                for (auto& con : mo.constraints) {
                    if (con.targetId != 0) {
                        auto cIt = blendObjToOgeObj.find(con.targetId);
                        if (cIt != blendObjToOgeObj.end()) con.targetId = cIt->second;
                    }
                }
                break;
            }
        }

        scene.meshAssets = std::move(nextMeshAssets);
        scene.objects = std::move(mergedObjects);
        if (!blendScene.linkedBlendPath.empty()) {
            scene.linkedBlendPath = blendScene.linkedBlendPath;
        }
        if (blendScene.linkedBlendMtimeTicks != 0) {
            scene.linkedBlendMtimeTicks = blendScene.linkedBlendMtimeTicks;
        } else if (!scene.linkedBlendPath.empty()) {
            std::error_code mEc;
            const std::filesystem::path bp(std::u8string(scene.linkedBlendPath.begin(), scene.linkedBlendPath.end()));
            const auto mt = std::filesystem::last_write_time(bp, mEc);
            if (!mEc) scene.linkedBlendMtimeTicks = static_cast<int64_t>(mt.time_since_epoch().count());
        }

        if (uploadToGpu) {
            renderer.UploadSceneAssets(scene);
            SyncBakedLightsForScene(animatedBakedLights, scene.timeline.currentFrame, renderer);
        }
        oge::EvaluateSceneAtFrame(scene, scene.timeline.currentFrame);
        RebuildPhysicsAndBoge();
        fegoFluids.BuildFromScene(scene, &physics);
        return outAdded + outUpdated + outRemoved;
    }

    void StartBlendSync(bool manual) {
        if (blendSyncJob.active.load() || scene.linkedBlendPath.empty()) return;
        blendSyncJob.JoinIfNeeded();
        blendSyncJob.sourcePath = scene.linkedBlendPath;
        blendSyncJob.manualTrigger = manual;
        blendSyncJob.ok = false;
        blendSyncJob.errorMsg.clear();
        blendSyncJob.resultScene = oge::Scene{};
        blendSyncJob.active = true;
        blendSyncJob.completed = false;

        const std::string pathCopy = blendSyncJob.sourcePath;
        blendSyncJob.worker = std::thread([this, pathCopy]() {
            std::string err;
            oge::Scene parsed;
            const bool ok = oge::ImportBlendScene(pathCopy, parsed, &err);
            blendSyncJob.ok = ok;
            blendSyncJob.errorMsg = std::move(err);
            if (ok) {
                blendSyncJob.resultScene = std::move(parsed);
            }
            blendSyncJob.completed = true;
            blendSyncJob.active = false;
        });
    }

    void PollBlendFileWatcherAndSync(float dt) {
        if (blendSyncJob.completed.load()) {
            if (blendSyncJob.worker.joinable()) blendSyncJob.worker.join();
            const bool ok = blendSyncJob.ok;
            const bool manual = blendSyncJob.manualTrigger;
            const std::string err = blendSyncJob.errorMsg;
            oge::Scene parsed = std::move(blendSyncJob.resultScene);
            blendSyncJob.JoinIfNeeded();

            if (ok) {
                int added = 0, updated = 0, removed = 0;
                MergeSyncedBlendScene(std::move(parsed), added, updated, removed);
                statusMessage = "Blender sincronizado (~" + std::to_string(updated) +
                                " actualizados, +" + std::to_string(added) +
                                " nuevos, -" + std::to_string(removed) + " eliminados)";
                statusIsError = false;
            } else if (manual) {
                statusMessage = err.empty() ? "No se pudo sincronizar el archivo .blend." : err;
                statusIsError = true;
            }
            return;
        }

        if (playMode || blendSyncJob.active.load() || fbxJob.active.load() ||
            transformMode != Transform3DMode::None || scene.linkedBlendPath.empty()) {
            return;
        }

        if (watchedBlendPath != scene.linkedBlendPath) {
            ResetBlendWatcher();
        }

        std::error_code ec;
        const std::filesystem::path bp(std::u8string(watchedBlendPath.begin(), watchedBlendPath.end()));

        if (blendSyncPendingChange) {
            blendSyncDebounceTimer -= static_cast<double>(dt);
            if (blendSyncDebounceTimer <= 0.0) {
                if (std::filesystem::exists(bp, ec)) {
                    const auto curMtime = std::filesystem::last_write_time(bp, ec);
                    if (!ec && curMtime != pendingBlendWriteTime) {
                        // Still being written by Blender; wait briefly until stable
                        pendingBlendWriteTime = curMtime;
                        blendSyncDebounceTimer = 0.45;
                        return;
                    }
                    if (!ec) {
                        lastWatchedBlendWriteTime = curMtime;
                        hasWatchedBlendTimestamp = true;
                    }
                    blendSyncPendingChange = false;
                    StartBlendSync(false);
                } else {
                    blendSyncPendingChange = false;
                }
            }
            return;
        }

        blendSyncPollCooldown -= static_cast<double>(dt);
        if (blendSyncPollCooldown > 0.0) return;
        blendSyncPollCooldown = 0.80;

        if (!std::filesystem::exists(bp, ec)) return;
        const auto curMtime = std::filesystem::last_write_time(bp, ec);
        if (ec) return;
        if (!hasWatchedBlendTimestamp) {
            lastWatchedBlendWriteTime = curMtime;
            hasWatchedBlendTimestamp = true;
        } else if (curMtime != lastWatchedBlendWriteTime) {
            pendingBlendWriteTime = curMtime;
            blendSyncPendingChange = true;
            blendSyncDebounceTimer = 0.45;
        }
    }

    bool FinalizeCompletedFbxJob() {
        if (!fbxJob.completed.load()) return false;
        if (fbxJob.worker.joinable()) {
            fbxJob.worker.join();
        }
        const auto finishedKind = fbxJob.kind;
        const bool ok = fbxJob.ok;
        const std::string err = fbxJob.errorMsg;
        const int animCount = fbxJob.importedAnimCount;
        oge::CharacterAsset doneChar = std::move(fbxJob.resultChar);
        fbxJob.JoinIfNeeded();

        auto initImportedCharacterVisuals = [&](oge::SceneObject& targetObj, const oge::CharacterAsset& ref) {
            targetObj.skinnedCharacterVertices.clear();
            if (ref.submeshes.empty()) {
                targetObj.skinnedCharacterVertices.resize(ref.bindVertices.size());
                for (size_t vi = 0; vi < ref.bindVertices.size(); ++vi) {
                    targetObj.skinnedCharacterVertices[vi] = {
                        ref.bindVertices[vi].position,
                        ref.bindVertices[vi].normal,
                        ref.bindVertices[vi].color,
                        ref.bindVertices[vi].uv
                    };
                }
            } else {
                for (const auto& sm : ref.submeshes) {
                    if (!sm.visible) continue;
                    const size_t end = std::min<size_t>(sm.vertexStart + sm.vertexCount, ref.bindVertices.size());
                    for (size_t vi = sm.vertexStart; vi < end; ++vi) {
                        targetObj.skinnedCharacterVertices.push_back({
                            ref.bindVertices[vi].position,
                            ref.bindVertices[vi].normal,
                            ref.bindVertices[vi].color,
                            ref.bindVertices[vi].uv
                        });
                    }
                }
            }
            if (window != nullptr && !ref.sourceTexturePath.empty() && std::filesystem::exists(ref.sourceTexturePath)) {
                int tw = 0, th = 0;
                std::vector<uint8_t> tRgba;
                if (oge::TextureManager::LoadImageRgba8Cpu(ref.sourceTexturePath, tw, th, tRgba)) {
                    uint32_t texId = 0;
                    texId = textures.CreateOrUpdateDynamicRgbaTexture(texId, tw, th, tRgba, "CharTex_" + ref.name);
                    if (texId != 0) {
                        auto& g = materials.GetOrCreateGraph(targetObj.materialId);
                        g.name = "Textura " + ref.name;
                        const uint32_t bId = g.AddNode(oge::OgreNodeType::Base, {0.0f, 0.0f});
                        const uint32_t tId = g.AddNode(oge::OgreNodeType::TextureImage, {-230.0f, 0.0f});
                        if (auto* bn = g.FindNode(bId)) bn->baseColor = glm::vec3(1.0f);
                        if (auto* tn = g.FindNode(tId)) tn->textureId = texId;
                        g.AddOrReplaceLink(tId, 0, bId, 0);
                        g.AddOrReplaceLink(bId, 0, 1, 0);
                    }
                }
            }
        };

        if (finishedKind == AsyncFbxJob::Kind::Character) {
            if (ok) {
                PushCurrentUndoSnapshot("Importar Personaje (.fbx)", true);
                uint32_t maxCharId = 0;
                for (const auto& ca : scene.characterAssets) maxCharId = std::max(maxCharId, ca.id);
                doneChar.id = maxCharId + 1;
                scene.characterAssets.push_back(std::move(doneChar));
                const oge::CharacterAsset& ref = scene.characterAssets.back();

                oge::SceneObject charObj;
                charObj.id = scene.NextObjectId();
                charObj.name = ref.name.empty() ? ("Personaje " + std::to_string(charObj.id)) : ref.name;
                charObj.shape = oge::ShapeType::Character;
                charObj.characterAssetId = ref.id;
                charObj.halfExtents = glm::vec3(ref.radiusMeters, ref.radiusMeters, ref.heightMeters * 0.5f);
                charObj.pegoType = oge::PegoPhysicsType::None;
                charObj.physicsEnabled = false;
                charObj.localPosition = glm::vec3(0.0f, 0.0f, 0.0f);
                charObj.initialPosition = charObj.localPosition;
                charObj.position = charObj.localPosition;
                charObj.materialId = AllocateUniqueMaterialId();
                initImportedCharacterVisuals(charObj, ref);
                scene.objects.push_back(std::move(charObj));
                selectedObjectId = scene.objects.back().id;
                if (window != nullptr) {
                    renderer.UploadSceneAssets(scene);
                }
                characterSession.Reset(scene);
                statusMessage = "Personaje '" + ref.name + "' importado (" + std::to_string(ref.bones.size()) + " huesos)";
                statusIsError = false;
            } else {
                statusMessage = err.empty() ? "Error al importar el personaje FBX." : err;
                statusIsError = true;
            }
        } else if (finishedKind == AsyncFbxJob::Kind::Animations) {
            if (oge::CharacterAsset* chPtr = (ok ? scene.FindPlayableCharacterAsset() : nullptr)) {
                PushCurrentUndoSnapshot("Importar Animaciones (.fbx)", true);
                chPtr->animations = std::move(doneChar.animations);
                chPtr->nextAnimId = doneChar.nextAnimId;
                characterSession.Reset(scene);
                statusMessage = std::to_string(animCount) + " animaciones importadas y asignadas al rig";
                statusIsError = false;
            } else {
                statusMessage = err.empty() ? "No se pudieron importar animaciones FBX." : err;
                statusIsError = true;
            }
        } else if (finishedKind == AsyncFbxJob::Kind::Npc) {
            if (ok) {
                PushCurrentUndoSnapshot("Importar Companero NPC (.fbx)", true);
                uint32_t maxCharId = 0;
                for (const auto& ca : scene.characterAssets) maxCharId = std::max(maxCharId, ca.id);
                doneChar.id = maxCharId + 1;
                doneChar.characterPhysicsApplied = true;
                doneChar.enableFootIK = true;
                doneChar.enableWallHandIK = true;
                scene.characterAssets.push_back(std::move(doneChar));
                const oge::CharacterAsset& ref = scene.characterAssets.back();

                oge::SceneObject npcObj;
                npcObj.id = scene.NextObjectId();
                npcObj.name = ref.name.empty() ? ("Companero " + std::to_string(npcObj.id)) : ("Companero - " + ref.name);
                npcObj.shape = oge::ShapeType::Npc;
                npcObj.characterAssetId = ref.id;
                npcObj.npc.characterAssetId = ref.id;
                npcObj.npc.enabled = true;
                npcObj.halfExtents = glm::vec3(ref.radiusMeters, ref.radiusMeters, ref.heightMeters * 0.5f);
                npcObj.pegoType = oge::PegoPhysicsType::Kinematic;
                npcObj.motion = oge::MotionType::Kinematic;
                npcObj.physicsEnabled = true;
                glm::vec3 spawnPos(1.8f, 0.0f, 0.0f);
                if (const oge::SceneObject* pl = scene.FindCharacterObject()) {
                    spawnPos = pl->position + glm::vec3(1.8f, 0.0f, 0.0f);
                }
                npcObj.localPosition = spawnPos;
                npcObj.initialPosition = spawnPos;
                npcObj.position = spawnPos;
                npcObj.materialId = AllocateUniqueMaterialId();
                initImportedCharacterVisuals(npcObj, ref);
                scene.objects.push_back(std::move(npcObj));
                selectedObjectId = scene.objects.back().id;
                if (window != nullptr) {
                    renderer.UploadSceneAssets(scene);
                }
                RebuildPhysicsAndBoge();
                characterSession.Reset(scene);
                statusMessage = "Companero '" + ref.name + "' importado con Jolt y Mixamo IK";
                statusIsError = false;
            } else {
                statusMessage = err.empty() ? "Error al importar el companero FBX." : err;
                statusIsError = true;
            }
        } else if (finishedKind == AsyncFbxJob::Kind::NpcAnimations) {
            if (oge::CharacterAsset* npcCharPtr = (ok ? scene.FindNpcCharacterAsset() : nullptr)) {
                PushCurrentUndoSnapshot("Importar Animaciones Companero (.fbx)", true);
                npcCharPtr->animations = std::move(doneChar.animations);
                npcCharPtr->nextAnimId = doneChar.nextAnimId;
                characterSession.Reset(scene);
                statusMessage = std::to_string(animCount) + " animaciones asignadas al Companero (60% seguir / 40% extras)";
                statusIsError = false;
            } else {
                statusMessage = err.empty() ? "No se pudieron importar animaciones del Companero." : err;
                statusIsError = true;
            }
        }
        return true;
    }

    // Play Mode (P = Enter, Escape = Exit) state snapshot
    GLFWwindow* window = nullptr;
    oge::PlayCharacterSession characterSession;
    oge::CinematicPlayer cinematicPlayer;
    CinematicEditor cinematicEditor;
    ExtrasPreview extrasPreview;
    uint32_t extraPreviewObject = 0, extraPreviewClip = 0;
    bool playMode = false;
    bool thirdPersonMouseCaptured = false;
    bool playPrevLmb = false;
    bool playPrevRmb = false;
    bool playPrevSpace = false;
    bool playPrevInteract = false;
    float playMouseDx = 0.0f;
    float playMouseDy = 0.0f;
    std::vector<oge::SceneObject> playSavedObjects;
    oge::TimelineState playSavedTimeline;
    oge::ThirdPersonCameraConfig playSavedThirdPersonCam;
    uint32_t playSavedSelectedId = 0;
    bool playSavedMaterialEditorOpen = false;
    glm::vec3 playSavedCamTarget{0.0f};
    float playSavedCamDist = 7.5f;
    float playSavedCamYaw = -0.95f;
    float playSavedCamPitch = 0.45f;
    bool playSavedCamOrtho = false;

    void ClearMaterialAssignMode() {
        materialAssignObjectId = 0;
        materialAssignSelectedFaces.clear();
        materialAssignHoverFace = -1;
        materialAssignDragging = false;
        matAssignBoxSelecting = false;
        materialAssignDragMode = MatAssignDragMode::None;
    }

    uint32_t ActiveMaterialId() const {
        const oge::SceneObject* sel = scene.FindById(selectedObjectId);
        if (sel && sel->shape != oge::ShapeType::Light) {
            return sel->GetSlotMaterialId(static_cast<size_t>(std::max(activeMaterialSlotIdx, 0)));
        }
        return 1;
    }

    void RebuildPhysicsAndBoge() {
        bogeBlast.Clear(&physics);
        physics.BuildFromScene(scene);
        bogeBlast.BuildFromScene(scene, physics);
    }

    uint32_t AllocateUniqueMaterialId() const {
        uint32_t maxId = 1;
        for (const auto& obj : scene.objects) {
            maxId = std::max(maxId, obj.materialId);
            for (uint32_t sid : obj.materialSlots) {
                maxId = std::max(maxId, sid);
            }
        }
        for (const auto& kv : materials.Graphs()) {
            maxId = std::max(maxId, kv.first);
        }
        return maxId + 1;
    }

    void ResolveAndAutoSyncBlendOnOpen(const std::string& ogeSavePath) {
        auto toFsPath = [](const std::string& u8) {
            return std::filesystem::path(std::u8string(u8.begin(), u8.end()));
        };
        auto toU8 = [](const std::filesystem::path& p) {
            const auto u8s = p.u8string();
            return std::string(u8s.begin(), u8s.end());
        };
        auto isExistingBlend = [&](const std::filesystem::path& p) {
            std::error_code ec;
            if (!std::filesystem::exists(p, ec) || !std::filesystem::is_regular_file(p, ec)) return false;
            std::string ext = p.extension().string();
            for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return ext == ".blend";
        };

        std::error_code ec;
        if (scene.linkedBlendPath.empty() && !scene.sourcePath.empty()) {
            const auto srcP = toFsPath(scene.sourcePath);
            if (isExistingBlend(srcP)) {
                scene.linkedBlendPath = scene.sourcePath;
            }
        }
        if (scene.linkedBlendPath.empty() && !ogeSavePath.empty()) {
            const auto ogeP = toFsPath(ogeSavePath);
            const auto ogeDir = ogeP.parent_path();
            const std::filesystem::path stemBlend = ogeP.stem().string() + ".blend";
            const std::filesystem::path sceneBlend = scene.name.empty() ? std::filesystem::path() : std::filesystem::path(scene.name + ".blend");

            std::vector<std::filesystem::path> candidates;
            if (!ogeDir.empty()) {
                candidates.push_back(ogeDir / stemBlend);
                if (!sceneBlend.empty()) candidates.push_back(ogeDir / sceneBlend);
                const auto parentDir = ogeDir.parent_path();
                if (!parentDir.empty()) {
                    candidates.push_back(parentDir / stemBlend);
                    if (!sceneBlend.empty()) candidates.push_back(parentDir / sceneBlend);
                }
            }
            for (const auto& cand : candidates) {
                if (!cand.empty() && isExistingBlend(cand)) {
                    scene.linkedBlendPath = toU8(cand);
                    break;
                }
            }
            if (scene.linkedBlendPath.empty() && !ogeDir.empty() && std::filesystem::exists(ogeDir, ec)) {
                std::vector<std::filesystem::path> foundBlends;
                for (const auto& entry : std::filesystem::directory_iterator(ogeDir, ec)) {
                    if (isExistingBlend(entry.path())) {
                        foundBlends.push_back(entry.path());
                    }
                }
                if (foundBlends.size() == 1) {
                    scene.linkedBlendPath = toU8(foundBlends.front());
                }
            }
        }

        ResetBlendWatcher();

        if (!scene.linkedBlendPath.empty()) {
            const auto bp = toFsPath(scene.linkedBlendPath);
            if (isExistingBlend(bp)) {
                const auto blendMtime = std::filesystem::last_write_time(bp, ec);
                if (!ec) {
                    const int64_t curTicks = static_cast<int64_t>(blendMtime.time_since_epoch().count());
                    bool needsSync = false;
                    if (scene.linkedBlendMtimeTicks != 0) {
                        needsSync = (curTicks != scene.linkedBlendMtimeTicks);
                    } else if (!ogeSavePath.empty()) {
                        const auto ogeP = toFsPath(ogeSavePath);
                        if (std::filesystem::exists(ogeP, ec)) {
                            const auto ogeMtime = std::filesystem::last_write_time(ogeP, ec);
                            if (!ec && blendMtime > ogeMtime) {
                                needsSync = true;
                            }
                        }
                    }
                    if (needsSync) {
                        statusMessage = "Sincronizando cambios recientes desde Blender...";
                        statusIsError = false;
                        StartBlendSync(false);
                    }
                }
            }
        }
    }

    void LoadSceneIntoEngine(oge::Scene&& newScene, bool autoPlayTimeline, const std::string& ogeSavePath) {
        fbxJob.JoinIfNeeded();
        blendSyncJob.JoinIfNeeded();
        scene = std::move(newScene);
        activeOgeFilePath = ogeSavePath;
        SelectOnly(0);
        lastActiveTriggerId = 0;
        lastPickStackIds.clear();
        lastPickCycleIndex = 0;
        uvEditMode = false;
        grassPaintObjectId = 0;
        grassBrushHoverValid = false;
        transformMode = Transform3DMode::None;
        animatedBakedLights.clear();
        statusMessage.clear();
        statusIsError = false;

        bool hasAnimations = false;
        std::unordered_set<uint32_t> usedNonHelperMatIds;
        for (const auto& obj : scene.objects) {
            if (obj.materialId != 0 &&
                obj.shape != oge::ShapeType::Trigger &&
                obj.shape != oge::ShapeType::Audio &&
                obj.shape != oge::ShapeType::Fluid &&
                obj.shape != oge::ShapeType::Light &&
                obj.pegoType != oge::PegoPhysicsType::WaterVolume) {
                usedNonHelperMatIds.insert(obj.materialId);
            }
        }
        for (auto& obj : scene.objects) {
            const bool isHelperVol =
                obj.shape == oge::ShapeType::Trigger ||
                obj.shape == oge::ShapeType::Audio ||
                obj.shape == oge::ShapeType::Fluid ||
                obj.shape == oge::ShapeType::Light ||
                obj.pegoType == oge::PegoPhysicsType::WaterVolume;
            if (obj.materialId == 0) {
                obj.materialId = AllocateUniqueMaterialId();
            } else if (isHelperVol && usedNonHelperMatIds.count(obj.materialId) > 0) {
                obj.materialId = AllocateUniqueMaterialId();
            }
            obj.grass.rebuildDirty = true;
            if (!obj.animationChannels.empty() || !obj.drivers.empty() ||
                !obj.instanceFrames.empty() || !obj.meshFrames.empty()) {
                hasAnimations = true;
            }
        }
        scene.timeline.isPlaying = autoPlayTimeline && hasAnimations;

        textures.ApplyGsTextureSettings(
            static_cast<int>(scene.ogreSettings.textureFilter),
            scene.ogreSettings.clutPaletteQuantize,
            scene.ogreSettings.clutColorLevels
        );
        ogreBloomIntensity = scene.ogreSettings.bloomIntensity;
        ogreBlurIntensity = scene.ogreSettings.defocusBlur;

        renderer.UploadSceneAssets(scene);
        ResolveAndAutoSyncBlendOnOpen(ogeSavePath);
        oge::EvaluateSceneAtFrame(scene, scene.timeline.currentFrame);
        bogeBlast.Clear(&physics);
        physics.BuildFromScene(scene);
        bogeBlast.BuildFromScene(scene, physics);
        fegoFluids.BuildFromScene(scene, &physics);
        textures.ResetAllVideosToStart();
        audio.ResetPlaySessionAudio(scene);
        characterSession.Reset(scene);

        camera.FrameScene(
            scene.cameraTarget,
            scene.cameraDistance,
            scene.cameraYaw,
            scene.cameraPitch
        );
    }

    void LoadProjectIntoEngine(oge::GameBundle&& project, const std::string& ogeSavePath) {
        renderMode = project.renderMode;
        ogreBloomIntensity = project.ogreBloomIntensity;
        ogreBlurIntensity = project.ogreBlurIntensity;
        materials = std::move(project.materials);

        textures.Shutdown();
        for (const auto& pt : project.packedTextures) {
            textures.InsertPackedTexture(pt);
        }

        audio.Shutdown();
        audio.Initialize();
        for (const auto& aa : project.packedAudioAssets) {
            audio.InsertPackedAsset(aa);
        }

        LoadSceneIntoEngine(std::move(project.scene), false, ogeSavePath);
        ogreBloomIntensity = project.ogreBloomIntensity;
        ogreBlurIntensity = project.ogreBlurIntensity;
        scene.ogreSettings.bloomIntensity = project.ogreBloomIntensity;
        scene.ogreSettings.defocusBlur = project.ogreBlurIntensity;
        animatedBakedLights = std::move(project.animatedBakedLights);
        oge::SyncBakedLightsForScene(animatedBakedLights, scene.timeline.currentFrame, renderer);
    }

    void ConfirmTransform() {
        if (transformMode == Transform3DMode::None) return;
        bool rebuildPhysics = false;
        if (hasPendingTransformUndo) {
            UndoEntry cur = CaptureUndoEntry(pendingTransformUndo.label, false);
            if (UndoEntriesDiffer(pendingTransformUndo, cur)) {
                PushUndoSnapshot(std::move(pendingTransformUndo));
            }
            hasPendingTransformUndo = false;
        }
        if (uvEditMode) {
            transformMode = Transform3DMode::None;
            transformAxis = -1;
            return;
        }
        // Positions, local values and OGE moves were already written while the mouse moved
        bool refreshFluidTerrain = false;
        for (const TransformItem& item : transformItems) {
            oge::SceneObject* obj = scene.FindById(item.id);
            if (!obj) continue;
            if (obj->shape == oge::ShapeType::Trigger || obj->shape == oge::ShapeType::Character ||
                obj->shape == oge::ShapeType::Npc || obj->physicsEnabled || obj->boge.enabled ||
                obj->pegoType != oge::PegoPhysicsType::None) {
                rebuildPhysics = true;
            }
            if (obj->shape == oge::ShapeType::Trigger && obj->trigger.lockedToObject && obj->trigger.targetObjectId != 0) {
                if (const oge::SceneObject* tgt = scene.FindById(obj->trigger.targetObjectId)) {
                    obj->trigger.lockedLocalOffset = glm::inverse(glm::normalize(tgt->rotation)) * (obj->position - tgt->position);
                }
            }
            for (const auto& trigCheck : scene.objects) {
                if (trigCheck.shape == oge::ShapeType::Trigger &&
                    trigCheck.trigger.lockedToObject &&
                    trigCheck.trigger.targetObjectId == obj->id) {
                    rebuildPhysics = true;
                }
            }
            if (obj->shape == oge::ShapeType::Fluid) {
                if (obj->fluid.role == oge::FegoFluidRole::Container) {
                    obj->fluid.resetRequested = true;
                }
            } else if (obj->interactsWithFluid) {
                refreshFluidTerrain = true;
            }
        }
        oge::SyncLockedTriggersToObjects(scene);
        if (refreshFluidTerrain) fegoFluids.RefreshTerrainFromScene(scene);
        transformMode = Transform3DMode::None;
        transformAxis = -1;
        transformItems.clear();
        if (rebuildPhysics) {
            bogeBlast.Clear(&physics);
            physics.BuildFromScene(scene);
            bogeBlast.BuildFromScene(scene, physics);
        }
        for (auto& o : scene.objects) {
            if (o.grass.enabled) o.grass.rebuildDirty = true;
        }
    }

    void CancelTransform() {
        if (transformMode == Transform3DMode::None) return;
        hasPendingTransformUndo = false;
        bool reevaluate = false;
        if (uvEditMode) {
            if (oge::SceneObject* obj = scene.FindById(selectedObjectId)) {
                obj->uvOffset = transformOrigUvOffset;
                obj->uvScale = transformOrigUvScale;
                obj->uvRotationRad = transformOrigUvRot;
            }
        } else {
            for (const TransformItem& item : transformItems) {
                oge::SceneObject* obj = scene.FindById(item.id);
                if (!obj) continue;
                obj->position = item.pos;
                obj->rotation = item.rot;
                obj->scale = item.scale;
                obj->localPosition = item.localPos;
                obj->localRotation = item.localRot;
                obj->localEulerXYZ = item.localEuler;
                obj->localScale = item.localScale;
                obj->initialPosition = item.initialPos;
                obj->initialRotation = item.initialRot;
                obj->hasQuaternionChannels = item.quatChannels;
                obj->ogeMoved = item.moved;
                obj->ogeMoveBaked = item.baked;
                obj->ogeMovePos = item.movePos;
                obj->ogeMoveRot = item.moveRot;
                obj->ogeMoveScale = item.moveScale;
                reevaluate |= item.live;
            }
        }
        transformMode = Transform3DMode::None;
        transformAxis = -1;
        transformItems.clear();
        if (reevaluate) oge::EvaluateSceneAtFrame(scene, scene.timeline.currentFrame);
    }

    void EnterPlayMode() {
        if (playMode) return;
        if (fbxJob.active.load()) {
            statusMessage = "Espera a que termine la importacion FBX...";
            statusIsError = true;
            return;
        }
        CancelTransform();
        uvEditMode = false;
        ClearMaterialAssignMode();
        grassPaintObjectId = 0;
        grassBrushHoverValid = false;
        audioEyedropperSourceId = 0;
        if (window) glfwSetCursor(window, nullptr);
        playSavedObjects = scene.objects;
        playSavedTimeline = scene.timeline;
        playSavedThirdPersonCam = scene.thirdPersonCamera;
        playSavedSelectedId = selectedObjectId;
        playSavedMaterialEditorOpen = materialEditorOpen;
        playSavedCamTarget = camera.Target();
        playSavedCamDist = camera.Distance();
        playSavedCamYaw = camera.Yaw();
        playSavedCamPitch = camera.Pitch();
        playSavedCamOrtho = camera.IsOrthographic();
        camera.SetOrthographic(false); // The game always uses the perspective camera
        camTweenActive = false;
        camTweenToOrtho = false;

        playMode = true;
        materialEditorOpen = false;
        SelectOnly(0);
        requestContextMenu = false;
        requestNodeAddMenu = false;
        middleDragging = false;
        playMouseDx = 0.0f;
        playMouseDy = 0.0f;
        playPrevLmb = false;
        playPrevRmb = false;
        playPrevSpace = false;
        playPrevInteract = false;

        if (scene.thirdPersonCamera.enabled && !scene.characterAssets.empty() && window) {
            thirdPersonMouseCaptured = true;
            firstDragSample = true;
            glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
        } else {
            thirdPersonMouseCaptured = false;
        }

        scene.timeline.currentFrame = scene.timeline.frameStart;
        scene.timeline.isPlaying = oge::SceneHasAnimatedPlayback(scene);
        oge::PrepareInteractTriggerAnimations(scene);
        oge::EvaluateSceneAtFrame(scene, scene.timeline.currentFrame);
        oge::SyncBakedLightsForScene(animatedBakedLights, scene.timeline.currentFrame, renderer);
        bogeBlast.Clear(&physics);
        physics.BuildFromScene(scene);
        bogeBlast.BuildFromScene(scene, physics);
        fegoFluids.BuildFromScene(scene, &physics);
        textures.ResetAllVideosToStart();
        audio.ResetPlaySessionAudio(scene);
        characterSession.Reset(scene);
        zegoLive.Clear();
        cinematicPlayer.BeginSession(scene, camera);
        statusMessage.clear();
    }

    void ExitPlayMode() {
        if (!playMode) return;
        playMode = false;
        ClearMaterialAssignMode();
        middleDragging = false;
        if (thirdPersonMouseCaptured && window) {
            glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
        }
        thirdPersonMouseCaptured = false;
        scene.objects = std::move(playSavedObjects);
        playSavedObjects.clear();
        scene.timeline = playSavedTimeline;
        scene.thirdPersonCamera = playSavedThirdPersonCam;
        scene.thirdPersonCamera.initialized = false;
        selectedObjectId = playSavedSelectedId;
        materialEditorOpen = playSavedMaterialEditorOpen;

        camera.FrameScene(playSavedCamTarget, playSavedCamDist, playSavedCamYaw, playSavedCamPitch);
        camera.SetOrthographic(playSavedCamOrtho);
        oge::EvaluateSceneAtFrame(scene, scene.timeline.currentFrame);
        oge::SyncBakedLightsForScene(animatedBakedLights, scene.timeline.currentFrame, renderer);
        bogeBlast.Clear(&physics);
        physics.BuildFromScene(scene);
        bogeBlast.BuildFromScene(scene, physics);
        fegoFluids.BuildFromScene(scene, &physics);
        textures.ResetAllVideosToStart();
        audio.ResetPlaySessionAudio(scene);
        characterSession.Reset(scene);
        zegoLive.Clear();
        cinematicPlayer.Clear();

        statusMessage = "Modo Prueba finalizado";
        statusIsError = false;
    }

    bool DeleteSelectedRemovableObject() {
        const oge::SceneObject* sel = scene.FindById(selectedObjectId);
        if (!sel) return false;
        const bool isWaterVol = (sel->pegoType == oge::PegoPhysicsType::WaterVolume);
        if (sel->shape != oge::ShapeType::Trigger &&
            sel->shape != oge::ShapeType::Fluid &&
            sel->shape != oge::ShapeType::Audio &&
            sel->shape != oge::ShapeType::GodRay &&
            sel->shape != oge::ShapeType::Npc &&
            !isWaterVol) {
            return false;
        }
        const oge::ShapeType delShape = sel->shape;
        const char* undoLabel = isWaterVol
            ? "Eliminar Volumen de Agua"
            : ((delShape == oge::ShapeType::Trigger)
                ? "Eliminar Trigger"
                : (delShape == oge::ShapeType::Audio ? "Eliminar Fuente de Audio"
                    : (delShape == oge::ShapeType::GodRay ? "Eliminar GodRay Volumetrico"
                        : (delShape == oge::ShapeType::Npc ? "Eliminar NPC Companero" : "Eliminar Objeto FEGO"))));
        PushCurrentUndoSnapshot(undoLabel);
        const uint32_t delId = sel->id;
        const std::string delName = sel->name;
        scene.objects.erase(std::remove_if(scene.objects.begin(), scene.objects.end(), [delId](const oge::SceneObject& o) {
            return o.id == delId;
        }), scene.objects.end());
        for (auto& o : scene.objects) {
            if (delShape == oge::ShapeType::Audio) {
                if (o.trigger.targetAudioObjectId == delId) o.trigger.targetAudioObjectId = 0;
                if (o.trigger.targetObjectId == delId) o.trigger.targetObjectId = 0;
            } else if (delShape == oge::ShapeType::Trigger) {
                if (o.audio.linkedTriggerId == delId) {
                    o.audio.linkedTriggerId = 0;
                    o.audio.hasTriggeredOnce = false;
                }
            }
        }
        SelectOnly(0);
        if (lastActiveTriggerId == delId) {
            lastActiveTriggerId = 0;
        }
        if (audioEyedropperSourceId == delId) {
            audioEyedropperSourceId = 0;
            if (window) glfwSetCursor(window, nullptr);
        }
        if (delShape == oge::ShapeType::Trigger || delShape == oge::ShapeType::Npc || isWaterVol) {
            bogeBlast.Clear(&physics);
            physics.BuildFromScene(scene);
            bogeBlast.BuildFromScene(scene, physics);
        } else if (delShape == oge::ShapeType::Fluid) {
            fegoFluids.BuildFromScene(scene, &physics);
        } else if (delShape == oge::ShapeType::Audio) {
            audio.ResetPlaySessionAudio(scene);
        }
        statusMessage = delName + " eliminado (Ctrl+Z para deshacer)";
        statusIsError = false;
        return true;
    }
};

} // namespace oge_editor
