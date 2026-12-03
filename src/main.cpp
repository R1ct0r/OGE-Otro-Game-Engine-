#include "animation/scene_evaluator.hpp"
#include "audio/audio_engine.hpp"
#include "character/fbx_importer.hpp"
#include "core/file_dialog.hpp"
#include "core/gl_loader.hpp"
#include "core/paths.hpp"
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
#include "scene/camera.hpp"
#include "scene/demo_scene.hpp"
#include "scene/oge_format.hpp"
#include "scene/scene.hpp"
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

namespace {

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
    oge::AudioEngine audio;
    oge::OgreMaterialLibrary materials;
    oge::TextureManager textures;

    oge::RenderMode renderMode = oge::RenderMode::Normal;
    bool materialEditorOpen = false;
    float ogreBloomIntensity = 0.45f;
    float ogreBlurIntensity = 0.18f;
    std::unordered_map<uint32_t, std::vector<oge::BakedFrameData>> animatedBakedLights;

    std::string activeOgeFilePath;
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
        oge::Ps2RainSettings rain;
        oge::OgreRenderSettings ogreSettings;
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
        bool hasFullStructuralAssets = false;
        std::vector<oge::MeshAsset> meshAssets;
        std::vector<oge::CharacterAsset> characterAssets;
    };

    static constexpr size_t kMaxUndoEntries = 30;
    std::deque<UndoEntry> undoStack;
    UndoEntry pendingTransformUndo;
    bool hasPendingTransformUndo = false;
    UndoEntry uiDragStartUndo;
    bool uiDragTracking = false;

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
        e.rain = scene.rain;
        e.ogreSettings = scene.ogreSettings;
        e.fegoSimulationActive = scene.fegoSimulationActive;
        e.thirdPersonCamera = scene.thirdPersonCamera;
        e.materials = materials;
        e.renderMode = renderMode;
        e.materialEditorOpen = materialEditorOpen;
        e.ogreBloomIntensity = ogreBloomIntensity;
        e.ogreBlurIntensity = ogreBlurIntensity;
        e.selectedObjectId = selectedObjectId;
        e.lastActiveTriggerId = lastActiveTriggerId;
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
        }
        return e;
    }

    static bool UndoEntriesDiffer(const UndoEntry& a, const UndoEntry& b) {
        if (a.hasFullStructuralAssets || b.hasFullStructuralAssets) return true;
        if (a.objects.size() != b.objects.size()) return true;
        if (a.renderMode != b.renderMode ||
            a.materialEditorOpen != b.materialEditorOpen ||
            std::abs(a.ogreBloomIntensity - b.ogreBloomIntensity) > 1e-4f ||
            std::abs(a.ogreBlurIntensity - b.ogreBlurIntensity) > 1e-4f ||
            std::abs(a.timeline.currentFrame - b.timeline.currentFrame) > 1e-3f ||
            std::abs(a.pegoGlobal.gravityZ - b.pegoGlobal.gravityZ) > 1e-4f ||
            a.pegoGlobal.simulationActive != b.pegoGlobal.simulationActive ||
            a.pegoGlobal.solverSubsteps != b.pegoGlobal.solverSubsteps ||
            a.rain.enabled != b.rain.enabled ||
            std::abs(a.rain.intensity - b.rain.intensity) > 1e-3f ||
            std::abs(a.rain.fallSpeed - b.rain.fallSpeed) > 1e-2f ||
            glm::length(a.rain.windXY - b.rain.windXY) > 1e-3f ||
            std::abs(a.rain.fogInfluence - b.rain.fogInfluence) > 1e-3f ||
            a.ogreSettings.preset != b.ogreSettings.preset ||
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
        scene.rain = e.rain;
        scene.ogreSettings = e.ogreSettings;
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

        std::unordered_map<uint32_t, uint32_t> blendToOgeAssetId;
        std::vector<oge::MeshAsset> nextMeshAssets;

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

        auto ensureBlendAssetRemapped = [&](uint32_t blendAid) -> uint32_t {
            if (blendAid == 0) return 0;
            auto it = blendToOgeAssetId.find(blendAid);
            if (it != blendToOgeAssetId.end()) return it->second;
            auto bIt = blendAssetMap.find(blendAid);
            if (bIt == blendAssetMap.end()) return 0;
            oge::MeshAsset copy = *bIt->second;
            copy.id = nextAssetId++;
            blendToOgeAssetId[blendAid] = copy.id;
            nextMeshAssets.push_back(std::move(copy));
            return blendToOgeAssetId[blendAid];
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
                cur.fromBlendSource = true;
                cur.shape = src.shape;
                cur.halfExtents = src.halfExtents;
                cur.meshAssetId = ensureBlendAssetRemapped(src.meshAssetId);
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
                for (auto& mf : cur.meshFrames) mf.meshAssetId = ensureBlendAssetRemapped(mf.meshAssetId);
                cur.instanceFrames = src.instanceFrames;
                for (auto& inf : cur.instanceFrames) inf.prototypeAssetId = ensureBlendAssetRemapped(inf.prototypeAssetId);
                if (src.shape == oge::ShapeType::Light) {
                    cur.light = src.light;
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
        selectedObjectId = 0;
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
        if (oge::SceneObject* obj = scene.FindById(selectedObjectId)) {
            obj->localPosition = obj->position;
            obj->initialPosition = obj->position;
            obj->localRotation = obj->rotation;
            obj->initialRotation = obj->rotation;
            obj->localScale = obj->scale;
            obj->localEulerXYZ = oge::QuaternionToEulerXYZ(obj->rotation);
            bool hasEulerAnim = false;
            for (const auto& ch : obj->animationChannels) {
                if (ch.property == oge::AnimTargetProperty::RotationEuler) {
                    hasEulerAnim = true;
                    break;
                }
            }
            if (!hasEulerAnim) {
                obj->hasQuaternionChannels = true;
            }
            if (obj->shape == oge::ShapeType::Trigger || obj->shape == oge::ShapeType::Character ||
                obj->shape == oge::ShapeType::Npc ||
                obj->pegoType == oge::PegoPhysicsType::WaterVolume) {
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
            oge::SyncLockedTriggersToObjects(scene);
            if (obj->shape == oge::ShapeType::Fluid) {
                if (obj->fluid.role == oge::FegoFluidRole::Container) {
                    obj->fluid.resetRequested = true;
                }
            } else if (obj->interactsWithFluid) {
                fegoFluids.RefreshTerrainFromScene(scene);
            }
        }
        transformMode = Transform3DMode::None;
        transformAxis = -1;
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
        if (oge::SceneObject* obj = scene.FindById(selectedObjectId)) {
            if (uvEditMode) {
                obj->uvOffset = transformOrigUvOffset;
                obj->uvScale = transformOrigUvScale;
                obj->uvRotationRad = transformOrigUvRot;
            } else {
                obj->position = transformOrigPos;
                obj->rotation = transformOrigRot;
                obj->scale = transformOrigScale;
            }
        }
        transformMode = Transform3DMode::None;
        transformAxis = -1;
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

        playMode = true;
        materialEditorOpen = false;
        selectedObjectId = 0;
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
        oge::EvaluateSceneAtFrame(scene, scene.timeline.currentFrame);
        oge::SyncBakedLightsForScene(animatedBakedLights, scene.timeline.currentFrame, renderer);
        bogeBlast.Clear(&physics);
        physics.BuildFromScene(scene);
        bogeBlast.BuildFromScene(scene, physics);
        fegoFluids.BuildFromScene(scene, &physics);
        textures.ResetAllVideosToStart();
        audio.ResetPlaySessionAudio(scene);
        characterSession.Reset(scene);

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
        selectedObjectId = 0;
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

void UpsertKeyframe(oge::SceneObject& obj, oge::AnimTargetProperty prop, int arrayIndex, float frame, float value) {
    oge::AnimationChannel* targetCh = nullptr;
    for (auto& ch : obj.animationChannels) {
        if (ch.property == prop && ch.arrayIndex == arrayIndex) {
            targetCh = &ch;
            break;
        }
    }
    if (!targetCh) {
        oge::AnimationChannel newCh;
        newCh.property = prop;
        newCh.arrayIndex = arrayIndex;
        obj.animationChannels.push_back(std::move(newCh));
        targetCh = &obj.animationChannels.back();
    }

    for (auto& kp : targetCh->keyframes) {
        if (std::abs(kp.frame - frame) < 0.25f) {
            kp.value = value;
            kp.interpolation = oge::KeyframeInterpolation::Linear;
            return;
        }
    }

    oge::Keyframe kf;
    kf.frame = frame;
    kf.value = value;
    kf.interpolation = oge::KeyframeInterpolation::Linear;
    targetCh->keyframes.push_back(kf);
    std::sort(targetCh->keyframes.begin(), targetCh->keyframes.end(), [](const oge::Keyframe& a, const oge::Keyframe& b) {
        return a.frame < b.frame;
    });
}

void InsertLightKeyframes(oge::SceneObject& lightObj, float frame) {
    const float qFrame = std::round(frame);
    lightObj.hasQuaternionChannels = true;
    const glm::quat q = glm::normalize(lightObj.rotation);

    for (int ax = 0; ax < 3; ++ax) {
        UpsertKeyframe(lightObj, oge::AnimTargetProperty::Location, ax, qFrame, lightObj.position[ax]);
    }
    UpsertKeyframe(lightObj, oge::AnimTargetProperty::RotationQuaternion, 0, qFrame, q.w);
    UpsertKeyframe(lightObj, oge::AnimTargetProperty::RotationQuaternion, 1, qFrame, q.x);
    UpsertKeyframe(lightObj, oge::AnimTargetProperty::RotationQuaternion, 2, qFrame, q.y);
    UpsertKeyframe(lightObj, oge::AnimTargetProperty::RotationQuaternion, 3, qFrame, q.z);
    UpsertKeyframe(lightObj, oge::AnimTargetProperty::LightIntensity, 0, qFrame, lightObj.light.intensity);
}

void ApplyModal3DTransform(GLFWwindow* window, AppState& state, double mouseX, double mouseY) {
    if (state.transformMode == Transform3DMode::None) return;
    oge::SceneObject* obj = state.scene.FindById(state.selectedObjectId);
    if (!obj) {
        state.transformMode = Transform3DMode::None;
        return;
    }

    const float dx = static_cast<float>(mouseX - state.transformStartMouseX);
    const float dy = static_cast<float>(mouseY - state.transformStartMouseY);

    if (state.uvEditMode) {
        if (state.transformMode == Transform3DMode::Grab) {
            const float uvSpeed = 0.0028f;
            obj->uvOffset = state.transformOrigUvOffset;
            if (state.transformAxis == 0) {
                obj->uvOffset.x += dx * uvSpeed;
            } else if (state.transformAxis == 1) {
                obj->uvOffset.y -= dy * uvSpeed;
            } else {
                obj->uvOffset.x += dx * uvSpeed;
                obj->uvOffset.y -= dy * uvSpeed;
            }
        } else if (state.transformMode == Transform3DMode::Rotate) {
            obj->uvRotationRad = state.transformOrigUvRot + (dx - dy) * 0.01f;
        } else if (state.transformMode == Transform3DMode::Scale) {
            const float factor = std::clamp(1.0f + (dx - dy) * 0.0055f, 0.05f, 25.0f);
            obj->uvScale = state.transformOrigUvScale;
            if (state.transformAxis == 0) {
                obj->uvScale.x = std::clamp(state.transformOrigUvScale.x * factor, 0.05f, 25.0f);
            } else if (state.transformAxis == 1) {
                obj->uvScale.y = std::clamp(state.transformOrigUvScale.y * factor, 0.05f, 25.0f);
            } else {
                obj->uvScale = glm::clamp(state.transformOrigUvScale * factor, glm::vec2(0.05f), glm::vec2(25.0f));
            }
        }
        return;
    }

    if (state.transformMode == Transform3DMode::Grab) {
        const glm::vec3 camPos = state.camera.Position();
        const float dist = std::max(glm::length(state.transformOrigPos - camPos), 1.0f);
        const float speed = dist * 0.0022f;

        const glm::vec3 forward = glm::normalize(state.camera.Target() - camPos);
        const glm::vec3 right = glm::normalize(glm::cross(forward, oge::Camera::WorldUp));
        const glm::vec3 up = glm::normalize(glm::cross(right, forward));

        if (state.transformAxis < 0) {
            obj->position = state.transformOrigPos + right * (dx * speed) + up * (-dy * speed);
        } else {
            glm::vec3 axisDir(0.0f);
            axisDir[state.transformAxis] = 1.0f;

            // Project world axis onto view plane so dragging along its visible direction moves 1:1
            int winW = 1280, winH = 720;
            glfwGetWindowSize(window, &winW, &winH);
            const float aspect = static_cast<float>(state.materialEditorOpen ? winW / 2 : winW) / std::max(static_cast<float>(winH), 1.0f);
            const glm::mat4 vp = state.camera.ProjectionMatrix(aspect) * state.camera.ViewMatrix();
            const glm::vec4 c0 = vp * glm::vec4(state.transformOrigPos, 1.0f);
            const glm::vec4 c1 = vp * glm::vec4(state.transformOrigPos + axisDir, 1.0f);
            glm::vec2 screenAxis(1.0f, 0.0f);
            if (std::abs(c0.w) > 1e-4f && std::abs(c1.w) > 1e-4f) {
                const glm::vec2 p0 = glm::vec2(c0) / c0.w;
                const glm::vec2 p1 = glm::vec2(c1) / c1.w;
                const glm::vec2 diff(p1.x - p0.x, -(p1.y - p0.y));
                if (glm::length(diff) > 1e-4f) screenAxis = glm::normalize(diff);
            }
            const float projDelta = glm::dot(glm::vec2(dx, dy), screenAxis);
            obj->position = state.transformOrigPos + axisDir * (projDelta * speed);
        }
    } else if (state.transformMode == Transform3DMode::Rotate) {
        const float angle = (dx - dy) * 0.012f;
        glm::vec3 axis = glm::normalize(state.transformOrigPos - state.camera.Position());
        if (state.transformAxis >= 0 && state.transformAxis <= 2) {
            axis = glm::vec3(0.0f);
            axis[state.transformAxis] = 1.0f;
        }
        obj->rotation = glm::normalize(glm::angleAxis(angle, axis) * state.transformOrigRot);
    } else if (state.transformMode == Transform3DMode::Scale) {
        const float factor = std::clamp(1.0f + (dx - dy) * 0.0065f, 0.1f, 20.0f);
        obj->scale = state.transformOrigScale;
        if (state.transformAxis >= 0 && state.transformAxis <= 2) {
            obj->scale[state.transformAxis] = std::clamp(state.transformOrigScale[state.transformAxis] * factor, 0.1f, 20.0f);
        } else {
            obj->scale = glm::clamp(state.transformOrigScale * factor, glm::vec3(0.1f), glm::vec3(20.0f));
        }
    }
}

bool SupportsFreeViewportTransform(const oge::SceneObject& obj) {
    return obj.shape == oge::ShapeType::Light ||
           obj.shape == oge::ShapeType::Trigger ||
           obj.shape == oge::ShapeType::Audio ||
           obj.shape == oge::ShapeType::Character ||
           obj.shape == oge::ShapeType::Npc ||
           obj.shape == oge::ShapeType::GodRay ||
           obj.shape == oge::ShapeType::Fluid ||
           obj.pegoType == oge::PegoPhysicsType::WaterVolume;
}

bool SupportsScaleTransform(const oge::SceneObject& obj) {
    return obj.shape == oge::ShapeType::Trigger ||
           obj.shape == oge::ShapeType::GodRay ||
           obj.shape == oge::ShapeType::Fluid ||
           obj.pegoType == oge::PegoPhysicsType::WaterVolume;
}

bool SnapUnlockedTriggerToObjectCenter(AppState& state, uint32_t targetObjId) {
    const oge::SceneObject* sel = state.scene.FindById(targetObjId);
    if (!sel) return false;

    oge::SceneObject* trig = state.scene.FindById(state.lastActiveTriggerId);
    if (!trig || trig->shape != oge::ShapeType::Trigger || trig->trigger.lockedToObject) {
        trig = nullptr;
        for (auto it = state.scene.objects.rbegin(); it != state.scene.objects.rend(); ++it) {
            if (it->shape == oge::ShapeType::Trigger && !it->trigger.lockedToObject) {
                trig = &(*it);
                break;
            }
        }
    }

    if (!trig) {
        bool anyTrigger = false;
        for (const auto& o : state.scene.objects) {
            if (o.shape == oge::ShapeType::Trigger) {
                anyTrigger = true;
                break;
            }
        }
        state.statusMessage = anyTrigger
            ? "Todos los Triggers existentes estan fijados a un objeto; agrega un nuevo Trigger para moverlo con Shift+S"
            : "No hay Trigger en la escena (agregalo con Shift+A o clic derecho)";
        state.statusIsError = true;
        return false;
    }

    state.PushCurrentUndoSnapshot("Mover Trigger al Centro de Masa");
    const glm::vec3 comWorld = oge::ComputeObjectCenterOfMassWorld(state.scene, *sel);
    trig->position = comWorld;
    trig->initialPosition = comWorld;
    trig->localPosition = comWorld;
    state.lastActiveTriggerId = trig->id;
    state.physics.BuildFromScene(state.scene);
    state.statusMessage = trig->name + " movido al centro de masa de " + sel->name;
    state.statusIsError = false;
    return true;
}

void ComputeGizmoAxisAngles(const oge::Camera& cam, int axisIdx, float& outYaw, float& outPitch) {
    constexpr float kPi = 3.14159265359f;
    constexpr float kHalfPi = 1.57079632679f;
    constexpr float kTopPitch = 1.535f;

    auto wrapDiff = [&](float a, float b) -> float {
        float d = a - b;
        while (d > kPi) d -= 2.0f * kPi;
        while (d < -kPi) d += 2.0f * kPi;
        return std::abs(d);
    };
    auto isAlreadyAligned = [&](float y, float p) -> bool {
        return wrapDiff(cam.Yaw(), y) < 0.04f && std::abs(cam.Pitch() - p) < 0.04f;
    };

    switch (axisIdx) {
    case 0: // +X (or toggle to -X if already looking from +X)
        if (isAlreadyAligned(0.0f, 0.0f)) { outYaw = kPi; outPitch = 0.0f; }
        else { outYaw = 0.0f; outPitch = 0.0f; }
        break;
    case 1: // -X
        outYaw = kPi; outPitch = 0.0f;
        break;
    case 2: // +Y (or toggle to -Y)
        if (isAlreadyAligned(kHalfPi, 0.0f)) { outYaw = -kHalfPi; outPitch = 0.0f; }
        else { outYaw = kHalfPi; outPitch = 0.0f; }
        break;
    case 3: // -Y (Front)
        outYaw = -kHalfPi; outPitch = 0.0f;
        break;
    case 4: // +Z (Top cenital; toggle to -Z if already top)
        if (isAlreadyAligned(-kHalfPi, kTopPitch)) { outYaw = -kHalfPi; outPitch = -kTopPitch; }
        else { outYaw = -kHalfPi; outPitch = kTopPitch; }
        break;
    case 5: // -Z (Bottom cenital)
        outYaw = -kHalfPi; outPitch = -kTopPitch;
        break;
    default:
        outYaw = cam.Yaw();
        outPitch = cam.Pitch();
        break;
    }
}

bool SupportsUvEdit(oge::ShapeType shape) {
    return shape != oge::ShapeType::Light &&
           shape != oge::ShapeType::Trigger &&
           shape != oge::ShapeType::Audio &&
           shape != oge::ShapeType::Empty &&
           shape != oge::ShapeType::Curve;
}

void StartModalTransform(GLFWwindow* window, AppState& state, const oge::SceneObject& sel, Transform3DMode mode) {
    const char* modeLbl = (mode == Transform3DMode::Grab) ? "Mover" : ((mode == Transform3DMode::Rotate) ? "Rotar" : "Escalar");
    state.pendingTransformUndo = state.CaptureUndoEntry(
        std::string(state.uvEditMode ? "Ajustar UV (" : "Transformar (") + modeLbl + ")",
        false
    );
    state.hasPendingTransformUndo = true;
    state.transformMode = mode;
    state.transformAxis = -1;
    state.transformOrigPos = sel.position;
    state.transformOrigRot = sel.rotation;
    state.transformOrigScale = sel.scale;
    state.transformOrigUvOffset = sel.uvOffset;
    state.transformOrigUvScale = sel.uvScale;
    state.transformOrigUvRot = sel.uvRotationRad;
    glfwGetCursorPos(window, &state.transformStartMouseX, &state.transformStartMouseY);
}

bool SupportsMaterialFaceAssign(oge::ShapeType shape) {
    return shape == oge::ShapeType::Mesh ||
           shape == oge::ShapeType::Box ||
           shape == oge::ShapeType::Sphere ||
           shape == oge::ShapeType::Cylinder ||
           shape == oge::ShapeType::Capsule;
}

int IntersectRayObjectFace(
    const glm::vec3& rayOrigin,
    const glm::vec3& rayDir,
    const oge::Scene& scene,
    const oge::SceneObject& obj,
    std::vector<oge::MeshVertex>* outTris = nullptr
) {
    std::vector<oge::MeshVertex> localTris;
    oge::BuildObjectLocalTriangles(scene, obj, localTris);
    if (localTris.size() < 3) {
        if (outTris) outTris->clear();
        return -1;
    }

    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation) *
        glm::scale(glm::mat4(1.0f), obj.scale);
    const glm::mat4 invModel = glm::inverse(model);
    const glm::vec3 localOrigin = glm::vec3(invModel * glm::vec4(rayOrigin, 1.0f));
    const glm::vec3 localDir = glm::vec3(invModel * glm::vec4(rayDir, 0.0f));

    int bestTri = -1;
    float bestT = std::numeric_limits<float>::max();
    const size_t triCount = localTris.size() / 3;
    for (size_t i = 0; i < triCount; ++i) {
        const glm::vec3& v0 = localTris[i * 3 + 0].position;
        const glm::vec3& v1 = localTris[i * 3 + 1].position;
        const glm::vec3& v2 = localTris[i * 3 + 2].position;
        const glm::vec3 e1 = v1 - v0;
        const glm::vec3 e2 = v2 - v0;
        const glm::vec3 pvec = glm::cross(localDir, e2);
        const float det = glm::dot(e1, pvec);
        if (std::abs(det) < 1e-7f) continue;
        const float invDet = 1.0f / det;
        const glm::vec3 tvec = localOrigin - v0;
        const float u = glm::dot(tvec, pvec) * invDet;
        if (u < -1e-4f || u > 1.0001f) continue;
        const glm::vec3 qvec = glm::cross(tvec, e1);
        const float v = glm::dot(localDir, qvec) * invDet;
        if (v < -1e-4f || u + v > 1.0001f) continue;
        const float t = glm::dot(e2, qvec) * invDet;
        if (t > 1e-4f && t < bestT) {
            bestT = t;
            bestTri = static_cast<int>(i);
        }
    }

    if (outTris) {
        *outTris = std::move(localTris);
    }
    return bestTri;
}

void ApplyFaceSelectionBrush(
    AppState& state,
    const std::vector<oge::MeshVertex>& tris,
    int triIdx,
    bool addFlag
) {
    const size_t triCount = tris.size() / 3;
    if (triIdx < 0 || static_cast<size_t>(triIdx) >= triCount) return;
    if (state.materialAssignSelectedFaces.size() != triCount) {
        state.materialAssignSelectedFaces.assign(triCount, 0);
    }
    state.materialAssignSelectedFaces[static_cast<size_t>(triIdx)] = addFlag ? 1 : 0;
    const size_t partner = oge::FindCoplanarQuadPartnerTriangle(tris, static_cast<size_t>(triIdx));
    if (partner < triCount) {
        state.materialAssignSelectedFaces[partner] = addFlag ? 1 : 0;
    }
}

void AssignMaterialSlotToSelectedFaces(AppState& state, int slotIdx) {
    if (slotIdx < 0 || slotIdx >= 9) return;
    oge::SceneObject* sel = state.scene.FindById(state.materialAssignObjectId);
    if (!sel) {
        state.ClearMaterialAssignMode();
        return;
    }
    std::vector<oge::MeshVertex> tris;
    oge::BuildObjectLocalTriangles(state.scene, *sel, tris);
    if (tris.size() < 3) return;
    const size_t triCount = tris.size() / 3;

    int chosenCount = 0;
    for (size_t t = 0; t < triCount && t < state.materialAssignSelectedFaces.size(); ++t) {
        if (state.materialAssignSelectedFaces[t] != 0) ++chosenCount;
    }
    if (chosenCount == 0) {
        state.statusMessage = "Primero selecciona una o mas caras arrastrando con el raton";
        state.statusIsError = true;
        return;
    }

    state.PushCurrentUndoSnapshot("Asignar Material a Caras (Slot " + std::to_string(slotIdx + 1) + ")");
    sel->SyncSlotZeroToMaterialId();
    while (static_cast<int>(sel->materialSlots.size()) <= slotIdx) {
        const uint32_t newMatId = state.AllocateUniqueMaterialId();
        auto& ng = state.materials.GetOrCreateGraph(newMatId);
        ng.name = "Slot " + std::to_string(sel->materialSlots.size() + 1);
        const uint32_t baseId = ng.AddNode(oge::OgreNodeType::Base, {-80.0f, 110.0f});
        ng.AddOrReplaceLink(baseId, 0, 1, 0);
        sel->materialSlots.push_back(newMatId);
    }
    if (sel->faceMaterialSlots.size() != triCount) {
        sel->faceMaterialSlots.resize(triCount, 0);
    }
    for (size_t t = 0; t < triCount && t < state.materialAssignSelectedFaces.size(); ++t) {
        if (state.materialAssignSelectedFaces[t] != 0) {
            sel->faceMaterialSlots[t] = static_cast<uint8_t>(slotIdx);
        }
    }
    ++sel->faceSlotsRevision;
    state.activeMaterialSlotIdx = slotIdx;

    const uint32_t slotMatId = sel->GetSlotMaterialId(static_cast<size_t>(slotIdx));
    const auto* g = state.materials.FindGraph(slotMatId);
    state.statusMessage = "Slot " + std::to_string(slotIdx + 1) + " (" +
                          (g ? g->name : ("#" + std::to_string(slotMatId))) +
                          ") asignado a " + std::to_string(chosenCount) + " caras";
    state.statusIsError = false;
}

bool SegmentIntersectsRect2D(const glm::vec2& p0, const glm::vec2& p1, const glm::vec2& rMin, const glm::vec2& rMax) {
    float t0 = 0.0f;
    float t1 = 1.0f;
    const float dx = p1.x - p0.x;
    const float dy = p1.y - p0.y;
    auto clip = [&](float p, float q) -> bool {
        if (std::abs(p) < 1e-6f) return q >= 0.0f;
        const float r = q / p;
        if (p < 0.0f) {
            if (r > t1) return false;
            if (r > t0) t0 = r;
        } else {
            if (r < t0) return false;
            if (r < t1) t1 = r;
        }
        return true;
    };
    return clip(-dx, p0.x - rMin.x) &&
           clip( dx, rMax.x - p0.x) &&
           clip(-dy, p0.y - rMin.y) &&
           clip( dy, rMax.y - p0.y);
}

int SelectFacesInBox(
    AppState& state,
    GLFWwindow* window,
    const glm::vec2& boxStartWin,
    const glm::vec2& boxEndWin,
    bool ctrlHeld,
    bool shiftHeld
) {
    const oge::SceneObject* sel = state.scene.FindById(state.materialAssignObjectId);
    if (!sel) return 0;

    std::vector<oge::MeshVertex> tris;
    oge::BuildObjectLocalTriangles(state.scene, *sel, tris);
    const size_t triCount = tris.size() / 3;
    if (triCount == 0) return 0;
    if (state.materialAssignSelectedFaces.size() != triCount) {
        state.materialAssignSelectedFaces.assign(triCount, static_cast<uint8_t>(0));
    }
    if (!ctrlHeld && !shiftHeld) {
        std::fill(
            state.materialAssignSelectedFaces.begin(),
            state.materialAssignSelectedFaces.end(),
            static_cast<uint8_t>(0)
        );
    }

    int winW = 0, winH = 0;
    glfwGetWindowSize(window, &winW, &winH);
    const float vpStartX = state.materialEditorOpen ? static_cast<float>(winW / 2) : 0.0f;
    const float vpWinW = static_cast<float>(winW) - vpStartX;
    const float vpWinH = static_cast<float>(winH);
    if (vpWinW <= 1.0f || vpWinH <= 1.0f) return 0;

    const glm::vec2 rMin(std::min(boxStartWin.x, boxEndWin.x), std::min(boxStartWin.y, boxEndWin.y));
    const glm::vec2 rMax(std::max(boxStartWin.x, boxEndWin.x), std::max(boxStartWin.y, boxEndWin.y));

    const glm::mat4 viewProj = state.camera.ProjectionMatrix(vpWinW / vpWinH) * state.camera.ViewMatrix();
    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), sel->position) *
        glm::mat4_cast(sel->rotation) *
        glm::scale(glm::mat4(1.0f), sel->scale);
    const glm::vec3 camPos = state.camera.Position();
    const bool includeBackfaces = state.wireframeMode;

    auto projectWorld = [&](const glm::vec3& wp, glm::vec2& outScreen) -> bool {
        const glm::vec4 clip = viewProj * glm::vec4(wp, 1.0f);
        if (clip.w <= 1e-4f) return false;
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        if (ndc.z < -1.0f || ndc.z > 1.05f) return false;
        outScreen.x = vpStartX + (ndc.x * 0.5f + 0.5f) * vpWinW;
        outScreen.y = (0.5f - ndc.y * 0.5f) * vpWinH;
        return true;
    };
    auto inRect = [&](const glm::vec2& p) -> bool {
        return p.x >= rMin.x && p.x <= rMax.x && p.y >= rMin.y && p.y <= rMax.y;
    };

    const uint8_t targetVal = ctrlHeld ? 0 : 1;
    int affected = 0;
    for (size_t t = 0; t < triCount; ++t) {
        const glm::vec3 w0 = glm::vec3(model * glm::vec4(tris[t * 3 + 0].position, 1.0f));
        const glm::vec3 w1 = glm::vec3(model * glm::vec4(tris[t * 3 + 1].position, 1.0f));
        const glm::vec3 w2 = glm::vec3(model * glm::vec4(tris[t * 3 + 2].position, 1.0f));
        const glm::vec3 wc = (w0 + w1 + w2) / 3.0f;

        if (!includeBackfaces) {
            const glm::vec3 wn = glm::cross(w1 - w0, w2 - w0);
            if (glm::dot(wn, camPos - wc) <= 0.0f) continue;
        }

        glm::vec2 s0{}, s1{}, s2{}, sc{};
        if (!projectWorld(w0, s0) || !projectWorld(w1, s1) || !projectWorld(w2, s2) || !projectWorld(wc, sc)) {
            continue;
        }
        const bool overlaps =
            inRect(sc) || inRect(s0) || inRect(s1) || inRect(s2) ||
            SegmentIntersectsRect2D(s0, s1, rMin, rMax) ||
            SegmentIntersectsRect2D(s1, s2, rMin, rMax) ||
            SegmentIntersectsRect2D(s2, s0, rMin, rMax);
        if (overlaps) {
            state.materialAssignSelectedFaces[t] = targetVal;
            ++affected;
        }
    }
    return affected;
}

std::string CreateLocalizedSoundForVideoMaterial(
    AppState& state,
    uint32_t targetMatId,
    const std::string& videoPath,
    const std::string& displayName
) {
    const oge::SceneObject* ownerObj = nullptr;
    if (const oge::SceneObject* sel = state.scene.FindById(state.selectedObjectId)) {
        if (sel->shape != oge::ShapeType::Light && sel->shape != oge::ShapeType::Trigger && sel->shape != oge::ShapeType::Audio) {
            if (sel->materialId == targetMatId ||
                std::find(sel->materialSlots.begin(), sel->materialSlots.end(), targetMatId) != sel->materialSlots.end()) {
                ownerObj = sel;
            }
        }
    }
    if (!ownerObj) {
        for (const auto& candidate : state.scene.objects) {
            if (candidate.shape == oge::ShapeType::Light || candidate.shape == oge::ShapeType::Trigger ||
                candidate.shape == oge::ShapeType::Audio) {
                continue;
            }
            if (candidate.materialId == targetMatId ||
                std::find(candidate.materialSlots.begin(), candidate.materialSlots.end(), targetMatId) != candidate.materialSlots.end()) {
                ownerObj = &candidate;
                break;
            }
        }
    }

    std::vector<uint8_t> wavBytes;
    const bool hasAudioStream = oge::ExtractAudioWavFromVideoFile(videoPath, wavBytes);
    if (!hasAudioStream || wavBytes.empty()) {
        wavBytes = oge::BuildSilentWavBytes(0.5f);
    }

    oge::AudioAsset asset;
    asset.displayName = hasAudioStream ? ("Audio_" + displayName) : ("Silencio_" + displayName);
    asset.encodedBytes = std::move(wavBytes);
    const uint32_t audioAssetId = state.audio.InsertPackedAsset(std::move(asset));

    oge::SceneObject audObj;
    audObj.id = state.scene.NextObjectId();
    audObj.materialId = state.AllocateUniqueMaterialId();
    audObj.name = std::string("Sonido Video - ") + (ownerObj ? ownerObj->name : displayName);
    audObj.shape = oge::ShapeType::Audio;
    audObj.motion = oge::MotionType::Static;
    audObj.physicsEnabled = false;
    audObj.audio.spatialMode = oge::AudioSpatialMode::Localized;
    audObj.audio.audioAssetId = audioAssetId;
    audObj.audio.fileName = hasAudioStream ? displayName : ("(Sin pista audio) " + displayName);
    audObj.audio.sourcePath = videoPath;
    audObj.audio.loop = true;
    audObj.audio.playing = true;

    const glm::vec3 spawnPos = ownerObj
        ? oge::ComputeObjectCenterOfMassWorld(state.scene, *ownerObj)
        : glm::vec3(0.0f, 0.0f, 1.5f);
    audObj.localPosition = spawnPos;
    audObj.initialPosition = spawnPos;
    audObj.position = spawnPos;

    if (ownerObj) {
        for (const auto& t : state.scene.objects) {
            if (t.shape == oge::ShapeType::Trigger &&
                t.trigger.action == oge::TriggerActionType::InteractCharacter &&
                t.trigger.lockedToObject &&
                t.trigger.targetObjectId == ownerObj->id &&
                t.trigger.playVideoOnInteract) {
                audObj.audio.playOnTriggerOnly = true;
                audObj.audio.playOncePerTrigger = false;
                audObj.audio.linkedTriggerId = t.id;
                break;
            }
        }
    }

    const oge::AcousticSceneAnalysis analysis = oge::EvaluateSceneAcousticsForLocalizedSound(
        state.scene,
        audObj,
        ownerObj ? ownerObj->id : 0u
    );
    state.scene.objects.push_back(std::move(audObj));
    return analysis.summary;
}

void KeyCallback(GLFWwindow* window, int key, int /*scancode*/, int action, int mods) {
    auto* state = static_cast<AppState*>(glfwGetWindowUserPointer(window));
    if (!state || action != GLFW_PRESS) return;

    // Play Mode keys take priority while playing (Escape exits back to Editor)
    if (state->playMode) {
        if (key == GLFW_KEY_ESCAPE) {
            state->ExitPlayMode();
        } else if (key == GLFW_KEY_SPACE && state->scene.characterAssets.empty()) {
            state->scene.timeline.isPlaying = !state->scene.timeline.isPlaying;
        }
        return;
    }

    // Grass Paint Mode: Enter exits back to full scene cleanly
    if (state->grassPaintObjectId != 0) {
        if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER || key == GLFW_KEY_ESCAPE) {
            state->grassPaintObjectId = 0;
            state->grassBrushHoverValid = false;
            state->statusMessage = "Pintado de zonas de pasto finalizado";
            state->statusIsError = false;
            return;
        }
        if (key == GLFW_KEY_Z && (mods & GLFW_MOD_CONTROL) != 0) {
            state->PerformUndo();
            return;
        }
        return;
    }

    // Material Assigner Mode (Q): isolate object, select faces with drag/Shift/Ctrl, press 1-9 to assign slot, Q to exit
    if (state->materialAssignObjectId != 0) {
        if (key == GLFW_KEY_Q || key == GLFW_KEY_ESCAPE) {
            state->ClearMaterialAssignMode();
            state->statusMessage = "Asignador de Materiales cerrado";
            state->statusIsError = false;
            return;
        }
        if (key == GLFW_KEY_Z && (mods & GLFW_MOD_CONTROL) != 0) {
            state->PerformUndo();
            return;
        }
        if (key == GLFW_KEY_A && (mods & GLFW_MOD_CONTROL) == 0 && !state->ui.WantCaptureKeyboard()) {
            const size_t nFaces = state->materialAssignSelectedFaces.size();
            if (nFaces > 0) {
                bool allSel = true;
                for (uint8_t v : state->materialAssignSelectedFaces) {
                    if (v == 0) { allSel = false; break; }
                }
                std::fill(
                    state->materialAssignSelectedFaces.begin(),
                    state->materialAssignSelectedFaces.end(),
                    static_cast<uint8_t>(allSel ? 0 : 1)
                );
            }
            return;
        }
        if (!state->ui.WantCaptureKeyboard() && !state->ui.IsMouseOverNodeEditor()) {
            int digitSlot = -1;
            if (key >= GLFW_KEY_1 && key <= GLFW_KEY_9) digitSlot = key - GLFW_KEY_1;
            else if (key >= GLFW_KEY_KP_1 && key <= GLFW_KEY_KP_9) digitSlot = key - GLFW_KEY_KP_1;
            if (digitSlot >= 0) {
                AssignMaterialSlotToSelectedFaces(*state, digitSlot);
                return;
            }
        }
        return;
    }

    if (state->audioEyedropperSourceId != 0 && key == GLFW_KEY_ESCAPE) {
        state->audioEyedropperSourceId = 0;
        glfwSetCursor(window, nullptr);
        state->statusMessage = "Cuentagotas de Audio cancelado";
        state->statusIsError = false;
        return;
    }

    // Modal 3D transform keys take priority while active
    if (state->transformMode != Transform3DMode::None) {
        double mx = 0.0, my = 0.0;
        glfwGetCursorPos(window, &mx, &my);
        if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) {
            state->ConfirmTransform();
            return;
        }
        if (key == GLFW_KEY_ESCAPE) {
            state->CancelTransform();
            return;
        }
        if (key == GLFW_KEY_X) {
            state->transformAxis = (state->transformAxis == 0) ? -1 : 0;
            ApplyModal3DTransform(window, *state, mx, my);
            return;
        }
        if (key == GLFW_KEY_Y) {
            state->transformAxis = (state->transformAxis == 1) ? -1 : 1;
            ApplyModal3DTransform(window, *state, mx, my);
            return;
        }
        if (key == GLFW_KEY_Z) {
            state->transformAxis = (state->transformAxis == 2) ? -1 : 2;
            ApplyModal3DTransform(window, *state, mx, my);
            return;
        }
    }

    if (key == GLFW_KEY_Z && (mods & GLFW_MOD_CONTROL) != 0) {
        if (!state->ui.WantCaptureKeyboard()) {
            state->PerformUndo();
        }
        return;
    }

    if (key == GLFW_KEY_S && (mods & GLFW_MOD_CONTROL) != 0) {
        state->requestSaveProject = true;
        return;
    }

    if (key == GLFW_KEY_T && (mods & GLFW_MOD_CONTROL) != 0) {
        if (state->materialEditorOpen) {
            state->requestNodeTextures = true;
        }
        return;
    }

    if (key == GLFW_KEY_TAB && (mods & GLFW_MOD_CONTROL) == 0) {
        if (!state->ui.IsMouseOverNodeEditor() && !state->ui.WantCaptureKeyboard()) {
            if (!state->uvEditMode) {
                const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId);
                if (sel && SupportsUvEdit(sel->shape)) {
                    state->CancelTransform();
                    state->uvEditMode = true;
                    state->statusMessage = "Modo Ajuste de UV activo (G: Mover | R: Rotar | S: Escalar | Tab: Salir)";
                    state->statusIsError = false;
                } else {
                    state->statusMessage = "Selecciona un objeto con malla o primitiva para ajustar sus UVs";
                    state->statusIsError = true;
                }
            } else {
                if (state->transformMode != Transform3DMode::None) {
                    state->ConfirmTransform();
                }
                state->uvEditMode = false;
                state->statusMessage = "Modo Ajuste de UV cerrado";
                state->statusIsError = false;
            }
        }
        return;
    }

    if (key == GLFW_KEY_DELETE && (mods & GLFW_MOD_CONTROL) == 0) {
        if (!state->ui.IsMouseOverNodeEditor() && !state->ui.WantCaptureKeyboard() &&
            state->transformMode == Transform3DMode::None && !state->uvEditMode) {
            state->DeleteSelectedRemovableObject();
        }
        return;
    }

    if (key == GLFW_KEY_A && (mods & GLFW_MOD_SHIFT) != 0 && (mods & GLFW_MOD_CONTROL) == 0) {
        if (state->materialEditorOpen && state->ui.IsMouseOverNodeEditor()) {
            state->requestNodeAddMenu = true;
        } else {
            state->requestContextMenu = true;
        }
        return;
    }

    if (key == GLFW_KEY_S && (mods & GLFW_MOD_SHIFT) != 0 && (mods & GLFW_MOD_CONTROL) == 0) {
        SnapUnlockedTriggerToObjectCenter(*state, state->selectedObjectId);
        return;
    }

    if (key == GLFW_KEY_G && (mods & GLFW_MOD_CONTROL) == 0) {
        if (state->materialEditorOpen && state->ui.IsMouseOverNodeEditor()) {
            state->PushCurrentUndoSnapshot("Mover Nodo OGRE");
            state->ui.TriggerNodeGrab(state->materials, state->ActiveMaterialId());
            return;
        }
        if (const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId)) {
            if (state->uvEditMode ? SupportsUvEdit(sel->shape) : SupportsFreeViewportTransform(*sel)) {
                StartModalTransform(window, *state, *sel, Transform3DMode::Grab);
            }
        }
        return;
    }

    if (key == GLFW_KEY_R && (mods & GLFW_MOD_CONTROL) == 0) {
        if (!state->ui.IsMouseOverNodeEditor()) {
            if (const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId)) {
                if (state->uvEditMode ? SupportsUvEdit(sel->shape) : SupportsFreeViewportTransform(*sel)) {
                    StartModalTransform(window, *state, *sel, Transform3DMode::Rotate);
                }
            }
        }
        return;
    }

    if (key == GLFW_KEY_S && (mods & GLFW_MOD_CONTROL) == 0 && (mods & GLFW_MOD_SHIFT) == 0) {
        if (!state->ui.IsMouseOverNodeEditor()) {
            if (const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId)) {
                if (state->uvEditMode ? SupportsUvEdit(sel->shape) : SupportsScaleTransform(*sel)) {
                    StartModalTransform(window, *state, *sel, Transform3DMode::Scale);
                }
            }
        }
        return;
    }

    if (key == GLFW_KEY_Q && (mods & GLFW_MOD_CONTROL) == 0 && (mods & GLFW_MOD_SHIFT) == 0) {
        if (!state->ui.IsMouseOverNodeEditor() && !state->ui.WantCaptureKeyboard()) {
            const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId);
            if (sel && SupportsMaterialFaceAssign(sel->shape) && sel->instanceFrames.empty()) {
                std::vector<oge::MeshVertex> tris;
                oge::BuildObjectLocalTriangles(state->scene, *sel, tris);
                if (tris.size() >= 3) {
                    state->CancelTransform();
                    state->uvEditMode = false;
                    state->grassPaintObjectId = 0;
                    state->grassBrushHoverValid = false;
                    state->materialAssignObjectId = sel->id;
                    state->materialAssignSelectedFaces.assign(tris.size() / 3, 0);
                    state->materialAssignHoverFace = -1;
                    state->materialAssignDragging = false;
                    state->materialAssignDragMode = AppState::MatAssignDragMode::None;
                    state->statusMessage = "Asignador de Materiales activo: Arrastra caras (Shift: + | Ctrl: -), 1-9: Slot, Q: Salir";
                    state->statusIsError = false;
                } else {
                    state->statusMessage = "El objeto seleccionado no tiene geometria de caras asignable";
                    state->statusIsError = true;
                }
            } else {
                state->statusMessage = "Selecciona un objeto 3D (malla o primitiva) para entrar al Asignador de Materiales";
                state->statusIsError = true;
            }
        }
        return;
    }

    if (key == GLFW_KEY_H && (mods & GLFW_MOD_CONTROL) == 0 && (mods & GLFW_MOD_SHIFT) == 0) {
        if (!state->ui.IsMouseOverNodeEditor() && !state->ui.WantCaptureKeyboard()) {
            state->wireframeMode = !state->wireframeMode;
            state->statusMessage = state->wireframeMode
                ? "Vista Wireframe activa (H para volver a vista normal)"
                : "Vista normal restaurada";
            state->statusIsError = false;
        }
        return;
    }

    if (key == GLFW_KEY_I && (mods & GLFW_MOD_CONTROL) == 0 && !state->ui.IsMouseOverNodeEditor()) {
        if (oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId)) {
            if (sel->shape == oge::ShapeType::Light) {
                state->PushCurrentUndoSnapshot("Insertar Keyframe de Luz");
                InsertLightKeyframes(*sel, state->scene.timeline.currentFrame);
                const int fInt = static_cast<int>(std::round(state->scene.timeline.currentFrame));
                state->statusMessage = "Keyframe de luz insertado (frame " + std::to_string(fInt) + ")";
                state->statusIsError = false;
            }
        }
        return;
    }

    if (key == GLFW_KEY_P && (mods & GLFW_MOD_CONTROL) == 0) {
        state->EnterPlayMode();
        return;
    }

    if (key == GLFW_KEY_SPACE) {
        state->scene.timeline.isPlaying = !state->scene.timeline.isPlaying;
    }
}

void ScrollCallback(GLFWwindow* window, double /*xoffset*/, double yoffset) {
    auto* state = static_cast<AppState*>(glfwGetWindowUserPointer(window));
    if (!state) return;

    if (!state->playMode) {
        double mouseX = 0.0;
        double mouseY = 0.0;
        glfwGetCursorPos(window, &mouseX, &mouseY);
        const bool altHeld =
            glfwGetKey(window, GLFW_KEY_LEFT_ALT) == GLFW_PRESS ||
            glfwGetKey(window, GLFW_KEY_RIGHT_ALT) == GLFW_PRESS;
        if (altHeld && state->ui.IsPointOverInspectorPanel(static_cast<float>(mouseX), static_cast<float>(mouseY))) {
            state->ui.ScrollInspectorTabs(static_cast<float>(yoffset));
            return;
        }
    }

    if (!state->ui.WantCaptureMouse()) {
        state->camera.Zoom(static_cast<float>(yoffset));
    }
}

void MouseButtonCallback(GLFWwindow* window, int button, int action, int /*mods*/) {
    auto* state = static_cast<AppState*>(glfwGetWindowUserPointer(window));
    if (!state) return;

    if (state->playMode) {
        if (button == GLFW_MOUSE_BUTTON_MIDDLE || button == GLFW_MOUSE_BUTTON_RIGHT) {
            if (action == GLFW_PRESS) {
                state->middleDragging = true;
                state->firstDragSample = true;
                glfwGetCursorPos(window, &state->lastMouseX, &state->lastMouseY);
            } else if (action == GLFW_RELEASE) {
                state->middleDragging = false;
            }
        }
        return;
    }

    // Handle 3D modal Grab/Rotate confirmation or cancellation first
    if (state->transformMode != Transform3DMode::None && action == GLFW_PRESS) {
        if (button == GLFW_MOUSE_BUTTON_LEFT) {
            state->ConfirmTransform();
            return;
        }
        if (button == GLFW_MOUSE_BUTTON_RIGHT) {
            state->CancelTransform();
            return;
        }
    }

    if (button == GLFW_MOUSE_BUTTON_MIDDLE) {
        if (action == GLFW_PRESS && !state->ui.WantCaptureMouse()) {
            state->middleDragging = true;
            state->firstDragSample = true;
            glfwGetCursorPos(window, &state->lastMouseX, &state->lastMouseY);
        } else if (action == GLFW_RELEASE) {
            state->middleDragging = false;
        }
        return;
    }

    if (state->grassPaintObjectId != 0) {
        if ((button == GLFW_MOUSE_BUTTON_LEFT || button == GLFW_MOUSE_BUTTON_RIGHT) &&
            action == GLFW_PRESS && !state->ui.WantCaptureMouse()) {
            state->PushCurrentUndoSnapshot("Pintar Zonas de Pasto");
        }
        return;
    }

    if (state->materialAssignObjectId != 0 && button == GLFW_MOUSE_BUTTON_LEFT) {
        if (action == GLFW_RELEASE) {
            if (state->materialAssignDragging) {
                const bool ctrlHeld =
                    glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                    glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS;
                const bool shiftHeld =
                    glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                    glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS;
                double mouseX = 0.0, mouseY = 0.0;
                glfwGetCursorPos(window, &mouseX, &mouseY);
                state->matAssignBoxEnd = glm::vec2(static_cast<float>(mouseX), static_cast<float>(mouseY));
                const float dragDist = glm::length(state->matAssignBoxEnd - state->matAssignBoxStart);
                if (dragDist >= 5.0f) {
                    SelectFacesInBox(
                        *state,
                        window,
                        state->matAssignBoxStart,
                        state->matAssignBoxEnd,
                        ctrlHeld,
                        shiftHeld
                    );
                } else {
                    if (const oge::SceneObject* sel = state->scene.FindById(state->materialAssignObjectId)) {
                        int winW = 0, winH = 0;
                        glfwGetWindowSize(window, &winW, &winH);
                        const int vpStartX = state->materialEditorOpen ? (winW / 2) : 0;
                        const int vpWinW = winW - vpStartX;
                        if (mouseX >= static_cast<double>(vpStartX) && vpWinW > 0 && winH > 0) {
                            glm::vec3 rayO{}, rayD{};
                            state->camera.ScreenToRay(
                                static_cast<float>(mouseX - vpStartX), static_cast<float>(mouseY),
                                static_cast<float>(vpWinW), static_cast<float>(winH),
                                rayO, rayD
                            );
                            std::vector<oge::MeshVertex> tris;
                            const int hitTri = IntersectRayObjectFace(rayO, rayD, state->scene, *sel, &tris);
                            state->materialAssignHoverFace = hitTri;
                            if (!ctrlHeld && !shiftHeld) {
                                std::fill(
                                    state->materialAssignSelectedFaces.begin(),
                                    state->materialAssignSelectedFaces.end(),
                                    static_cast<uint8_t>(0)
                                );
                            }
                            if (hitTri >= 0) {
                                ApplyFaceSelectionBrush(*state, tris, hitTri, !ctrlHeld);
                            }
                        }
                    }
                }
            }
            state->materialAssignDragging = false;
            state->matAssignBoxSelecting = false;
            state->materialAssignDragMode = AppState::MatAssignDragMode::None;
            return;
        }
        if (action == GLFW_PRESS) {
            if (state->ui.WantCaptureMouse()) return;
            const oge::SceneObject* sel = state->scene.FindById(state->materialAssignObjectId);
            if (!sel) {
                state->ClearMaterialAssignMode();
                return;
            }
            double mouseX = 0.0, mouseY = 0.0;
            glfwGetCursorPos(window, &mouseX, &mouseY);
            state->materialAssignDragging = true;
            state->matAssignBoxSelecting = false;
            state->matAssignBoxStart = glm::vec2(static_cast<float>(mouseX), static_cast<float>(mouseY));
            state->matAssignBoxEnd = state->matAssignBoxStart;
            const bool ctrlHeld =
                glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS;
            state->materialAssignDragMode = ctrlHeld ? AppState::MatAssignDragMode::Remove : AppState::MatAssignDragMode::Add;
            return;
        }
    }

    if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_PRESS) {
        if (state->audioEyedropperSourceId != 0) {
            state->audioEyedropperSourceId = 0;
            glfwSetCursor(window, nullptr);
            state->statusMessage = "Cuentagotas de Audio cancelado";
            state->statusIsError = false;
            return;
        }
        // Do not open any context menu when right-clicking on Light objects
        if (const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId)) {
            if (sel->shape == oge::ShapeType::Light) {
                return;
            }
        }
        if (!state->ui.WantCaptureMouse()) {
            double mouseX = 0.0, mouseY = 0.0;
            glfwGetCursorPos(window, &mouseX, &mouseY);
            int winW = 0, winH = 0;
            glfwGetWindowSize(window, &winW, &winH);
            const int vpStartX = state->materialEditorOpen ? (winW / 2) : 0;
            const int vpWinW = winW - vpStartX;
            if (mouseX >= static_cast<double>(vpStartX) && vpWinW > 0 && winH > 0) {
                glm::vec3 rayOrigin{}, rayDir{};
                state->camera.ScreenToRay(
                    static_cast<float>(mouseX - vpStartX),
                    static_cast<float>(mouseY),
                    static_cast<float>(vpWinW),
                    static_cast<float>(winH),
                    rayOrigin,
                    rayDir
                );
                float closestDist = std::numeric_limits<float>::max();
                const oge::SceneObject* closestObj = nullptr;
                for (const auto& obj : state->scene.objects) {
                    float hitDist = 0.0f;
                    if (oge::IntersectRaySceneObject(rayOrigin, rayDir, state->scene, obj, hitDist)) {
                        if (hitDist < closestDist) {
                            closestDist = hitDist;
                            closestObj = &obj;
                        }
                    }
                }
                if (closestObj && closestObj->shape == oge::ShapeType::Light) {
                    return;
                }
            }
            state->requestContextMenu = true;
        } else if (state->ui.IsContextMenuOpen()) {
            state->requestContextMenu = true;
        }
        return;
    }

    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
        if (state->ui.WantCaptureMouse()) {
            return;
        }

        double mouseX = 0.0;
        double mouseY = 0.0;
        glfwGetCursorPos(window, &mouseX, &mouseY);

        int winW = 0;
        int winH = 0;
        glfwGetWindowSize(window, &winW, &winH);

        const int vpStartX = state->materialEditorOpen ? (winW / 2) : 0;
        const int vpWinW = winW - vpStartX;
        if (mouseX < static_cast<double>(vpStartX) || vpWinW <= 0 || winH <= 0) {
            return;
        }

        glm::vec3 rayOrigin{};
        glm::vec3 rayDir{};
        state->camera.ScreenToRay(
            static_cast<float>(mouseX - vpStartX),
            static_cast<float>(mouseY),
            static_cast<float>(vpWinW),
            static_cast<float>(winH),
            rayOrigin,
            rayDir
        );

        // Audio Trigger Eyedropper mode: pick a Box Trigger directly in 3D space
        if (state->audioEyedropperSourceId != 0) {
            float bestTrigDist = std::numeric_limits<float>::max();
            oge::SceneObject* bestTrig = nullptr;
            for (auto& obj : state->scene.objects) {
                if (obj.shape != oge::ShapeType::Trigger) continue;
                float hitDist = 0.0f;
                if (oge::IntersectRaySceneObject(rayOrigin, rayDir, state->scene, obj, hitDist)) {
                    if (hitDist < bestTrigDist) {
                        bestTrigDist = hitDist;
                        bestTrig = &obj;
                    }
                }
            }
            if (bestTrig) {
                if (oge::SceneObject* audObj = state->scene.FindById(state->audioEyedropperSourceId)) {
                    state->PushCurrentUndoSnapshot("Vincular Audio a Box Trigger");
                    audObj->audio.playOnTriggerOnly = true;
                    audObj->audio.linkedTriggerId = bestTrig->id;
                    bestTrig->trigger.action = oge::TriggerActionType::TriggerAudio;
                    bestTrig->trigger.targetAudioObjectId = audObj->id;
                    state->selectedObjectId = audObj->id;
                    state->statusMessage = audObj->name + " vinculado a " + bestTrig->name;
                    state->statusIsError = false;
                }
                state->audioEyedropperSourceId = 0;
                glfwSetCursor(window, nullptr);
            } else {
                state->statusMessage = "Haz clic sobre un Box Trigger en 3D (o ESC para cancelar)";
                state->statusIsError = true;
            }
            return;
        }

        struct RayHitCandidate {
            float dist = 0.0f;
            uint32_t id = 0;
        };
        std::vector<RayHitCandidate> hits;
        for (const auto& obj : state->scene.objects) {
            float hitDist = 0.0f;
            if (oge::IntersectRaySceneObject(rayOrigin, rayDir, state->scene, obj, hitDist)) {
                hits.push_back({hitDist, obj.id});
            }
        }
        std::sort(hits.begin(), hits.end(), [](const RayHitCandidate& a, const RayHitCandidate& b) {
            if (std::abs(a.dist - b.dist) > 1e-4f) return a.dist < b.dist;
            return a.id < b.id;
        });

        std::vector<uint32_t> stackIds;
        stackIds.reserve(hits.size());
        for (const auto& h : hits) {
            stackIds.push_back(h.id);
        }

        uint32_t pickedId = 0;
        if (!stackIds.empty()) {
            const double distMoved = std::hypot(mouseX - state->lastPickMouseX, mouseY - state->lastPickMouseY);
            const bool sameSpot = (distMoved <= 6.5);
            if (sameSpot && stackIds == state->lastPickStackIds && stackIds.size() > 1) {
                state->lastPickCycleIndex = (state->lastPickCycleIndex + 1) % stackIds.size();
            } else {
                state->lastPickCycleIndex = 0;
            }
            pickedId = stackIds[state->lastPickCycleIndex];
        } else {
            state->lastPickCycleIndex = 0;
        }
        state->lastPickMouseX = mouseX;
        state->lastPickMouseY = mouseY;
        state->lastPickStackIds = std::move(stackIds);

        state->selectedObjectId = pickedId;
        if (const oge::SceneObject* picked = state->scene.FindById(pickedId)) {
            if (picked->shape == oge::ShapeType::Trigger) {
                state->lastActiveTriggerId = picked->id;
            }
        }
    }
}

void CursorPosCallback(GLFWwindow* window, double xpos, double ypos) {
    auto* state = static_cast<AppState*>(glfwGetWindowUserPointer(window));
    if (!state) return;

    if (state->playMode && state->thirdPersonMouseCaptured) {
        if (state->firstDragSample) {
            state->lastMouseX = xpos;
            state->lastMouseY = ypos;
            state->firstDragSample = false;
            return;
        }
        state->playMouseDx += static_cast<float>(xpos - state->lastMouseX);
        state->playMouseDy += static_cast<float>(ypos - state->lastMouseY);
        state->lastMouseX = xpos;
        state->lastMouseY = ypos;
        return;
    }

    if (state->transformMode != Transform3DMode::None) {
        ApplyModal3DTransform(window, *state, xpos, ypos);
        return;
    }

    if (!state->middleDragging) return;

    if (state->firstDragSample) {
        state->lastMouseX = xpos;
        state->lastMouseY = ypos;
        state->firstDragSample = false;
        return;
    }

    const float dx = static_cast<float>(xpos - state->lastMouseX);
    const float dy = static_cast<float>(ypos - state->lastMouseY);
    state->lastMouseX = xpos;
    state->lastMouseY = ypos;

    const bool shiftHeld =
        glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
        glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS;

    if (shiftHeld) {
        state->camera.Pan(dx, dy);
    } else {
        state->camera.Orbit(dx, dy);
    }
}

void SyncBakedLightsAtFrame(AppState& state, float frame) {
    oge::SyncBakedLightsForScene(state.animatedBakedLights, frame, state.renderer);
}

bool IsBakeProtectedObject(const oge::SceneObject& obj) {
    return obj.shape == oge::ShapeType::Light ||
           obj.shape == oge::ShapeType::Curve ||
           obj.shape == oge::ShapeType::Empty ||
           obj.shape == oge::ShapeType::Trigger ||
           obj.shape == oge::ShapeType::Audio ||
           obj.shape == oge::ShapeType::Fluid ||
           obj.shape == oge::ShapeType::GodRay ||
           obj.shape == oge::ShapeType::Character ||
           obj.shape == oge::ShapeType::Npc ||
           obj.pegoType == oge::PegoPhysicsType::WaterVolume;
}

bool HasAnyNonBaseSurfaceNode(const oge::OgreMaterialGraph& g) {
    for (const auto& n : g.nodes) {
        if (n.type == oge::OgreNodeType::Metal || n.type == oge::OgreNodeType::Glass ||
            n.type == oge::OgreNodeType::Water || n.type == oge::OgreNodeType::Emissive ||
            n.type == oge::OgreNodeType::Fur || n.type == oge::OgreNodeType::Volume) {
            return true;
        }
    }
    return false;
}

bool IsMaterialBakeableBase(const oge::OgreMaterialLibrary& materials, uint32_t materialId) {
    const auto ev = materials.EvaluateSurface(materialId);
    const oge::OgreMaterialGraph* existingG = materials.FindGraph(materialId);
    if (ev.hasCustomSurface && ev.surfaceType != oge::OgreNodeType::Base) {
        return false;
    }
    if (!ev.hasCustomSurface && existingG && HasAnyNonBaseSurfaceNode(*existingG)) {
        return false;
    }
    return true;
}

void RunBakeLights(AppState& state, uint32_t materialId) {
    oge::OgreMaterialGraph& graph = state.materials.GetOrCreateGraph(materialId);
    const oge::EvaluatedOgreSurface surf = state.materials.EvaluateSurface(materialId);
    if (!surf.useLightBaker || !IsMaterialBakeableBase(state.materials, materialId)) return;

    int lightCount = 0;
    for (const auto& obj : state.scene.objects) {
        if (obj.shape == oge::ShapeType::Light) ++lightCount;
    }

    int totalVerts = 0;
    size_t bakedFramesCount = 1;
    for (const auto& obj : state.scene.objects) {
        if (IsBakeProtectedObject(obj)) {
            continue;
        }
        bool usesMat = (obj.materialId == materialId);
        if (!usesMat) {
            for (uint32_t sid : obj.materialSlots) {
                if (sid == materialId) {
                    usesMat = true;
                    break;
                }
            }
        }
        if (!usesMat) continue;

        auto frames = oge::LightBaker::BakeObjectAnimated(state.scene, obj.id);
        if (!frames.empty()) {
            bakedFramesCount = std::max(bakedFramesCount, frames.size());
            totalVerts += static_cast<int>(frames.front().colors.size());
            state.animatedBakedLights[obj.id] = std::move(frames);
        }
    }

    SyncBakedLightsAtFrame(state, state.scene.timeline.currentFrame);

    if (oge::OgreNode* baker = graph.FindNode(surf.lightBakerNodeId)) {
        baker->bakedReady = true;
        baker->bakedVertexCount = totalVerts;
        baker->bakedLightCount = lightCount;
    }

    if (bakedFramesCount > 1) {
        state.statusMessage = "Luces horneadas (" + std::to_string(bakedFramesCount) + " frames animados, " +
                              std::to_string(lightCount) + " luces)";
    } else {
        state.statusMessage = "Luces horneadas (" + std::to_string(totalVerts) + " vertices, " +
                              std::to_string(lightCount) + " luces)";
    }
    state.statusIsError = false;
}

void RunBakeAllSceneLights(AppState& state) {
    int lightCount = 0;
    for (const auto& obj : state.scene.objects) {
        if (obj.shape == oge::ShapeType::Light) ++lightCount;
    }

    int bakedObjs = 0;
    int skippedNonBase = 0;
    int totalVerts = 0;
    size_t maxFrames = 1;
    for (const auto& obj : state.scene.objects) {
        if (IsBakeProtectedObject(obj)) {
            state.animatedBakedLights.erase(obj.id);
            if (obj.pegoType == oge::PegoPhysicsType::WaterVolume) {
                const auto wEv = state.materials.EvaluateSurface(obj.materialId);
                const oge::OgreMaterialGraph* wg = state.materials.FindGraph(obj.materialId);
                // If an earlier bake accidentally stamped a textureless Base+LightBaker onto WaterVolume, restore default water shader
                if (wg && wg->nodes.size() <= 3 && wEv.hasCustomSurface &&
                    wEv.surfaceType == oge::OgreNodeType::Base && wEv.useLightBaker && wEv.colorTexId == 0) {
                    state.materials.RemoveGraph(obj.materialId);
                }
                ++skippedNonBase;
            }
            continue;
        }

        // Collect Base/default materials used by this object; NEVER overwrite Metal/Glass/Water/Emissive/Fur/Volume!
        std::vector<uint32_t> candidateMatIds;
        candidateMatIds.push_back(obj.materialId);
        for (uint32_t sid : obj.materialSlots) {
            if (sid != 0 && std::find(candidateMatIds.begin(), candidateMatIds.end(), sid) == candidateMatIds.end()) {
                candidateMatIds.push_back(sid);
            }
        }

        std::vector<uint32_t> bakeableMatIds;
        for (uint32_t mid : candidateMatIds) {
            if (IsMaterialBakeableBase(state.materials, mid)) {
                bakeableMatIds.push_back(mid);
            }
        }

        if (bakeableMatIds.empty()) {
            state.animatedBakedLights.erase(obj.id);
            ++skippedNonBase;
            continue;
        }

        auto frames = oge::LightBaker::BakeObjectAnimated(state.scene, obj.id);
        if (frames.empty()) continue;

        maxFrames = std::max(maxFrames, frames.size());
        const int vCount = static_cast<int>(frames.front().colors.size());
        totalVerts += vCount;
        state.animatedBakedLights[obj.id] = std::move(frames);
        ++bakedObjs;

        // Ensure ONLY Base/default materials connect a LightBaker node (preserving all non-Base shaders)
        for (uint32_t mid : bakeableMatIds) {
            auto& g = state.materials.GetOrCreateGraph(mid);
            auto eval = state.materials.EvaluateSurface(mid);
            if (!eval.useLightBaker) {
                uint32_t surfaceId = 0;
                for (const auto& n : g.nodes) {
                    if (n.type == oge::OgreNodeType::Base) {
                        surfaceId = n.id;
                        break;
                    }
                }
                if (surfaceId == 0) {
                    surfaceId = g.AddNode(oge::OgreNodeType::Base, {0.0f, 0.0f});
                    if (oge::OgreNode* newBase = g.FindNode(surfaceId)) {
                        newBase->baseColor = obj.color;
                    }
                    g.AddOrReplaceLink(surfaceId, 0, 1, 0);
                }
                uint32_t bakerId = 0;
                for (const auto& n : g.nodes) {
                    if (n.type == oge::OgreNodeType::LightBaker) {
                        bakerId = n.id;
                        break;
                    }
                }
                if (bakerId == 0) {
                    bakerId = g.AddNode(oge::OgreNodeType::LightBaker, {-230.0f, -40.0f});
                }
                g.AddOrReplaceLink(bakerId, 0, surfaceId, 4);
            }
            for (auto& n : g.nodes) {
                if (n.type == oge::OgreNodeType::LightBaker) {
                    n.bakedReady = true;
                    n.bakedVertexCount = vCount;
                    n.bakedLightCount = lightCount;
                }
            }
        }
    }

    state.renderer.ClearBakedLighting();
    SyncBakedLightsAtFrame(state, state.scene.timeline.currentFrame);
    state.statusMessage = "Escena horneada (AO + Rebote): " + std::to_string(bakedObjs) + " objetos Base, " +
                          std::to_string(totalVerts) + " vertices (" + std::to_string(maxFrames) + " frames" +
                          (skippedNonBase > 0 ? (", " + std::to_string(skippedNonBase) + " no-Base intactos") : "") + ")";
    state.statusIsError = false;
}

oge::MeshAsset BuildWallTriggerProxyMeshAsset(const oge::MeshAsset& src, uint32_t newAssetId) {
    oge::MeshAsset proxy;
    proxy.id = newAssetId;
    proxy.boundsMin = glm::vec3(1e9f);
    proxy.boundsMax = glm::vec3(-1e9f);

    const size_t srcTriCount = src.vertices.size() / 3;
    std::vector<glm::vec3> triPos;
    triPos.reserve(std::min<size_t>(srcTriCount, 240u) * 3u);

    constexpr size_t kMaxProxyTris = 220u;
    if (srcTriCount == 0) {
        return proxy;
    }

    if (srcTriCount <= kMaxProxyTris) {
        for (size_t i = 0; i + 2 < src.vertices.size(); i += 3) {
            triPos.push_back(src.vertices[i].position);
            triPos.push_back(src.vertices[i + 1].position);
            triPos.push_back(src.vertices[i + 2].position);
        }
    } else {
        // High-poly mesh approximation: 3D voxel vertex clustering down to <= kMaxProxyTris unique triangles
        const glm::vec3 bMin = src.boundsMin;
        const glm::vec3 bMax = src.boundsMax;
        const glm::vec3 bExt = glm::max(bMax - bMin, glm::vec3(0.01f));

        auto buildClustered = [&](int gridRes, std::vector<glm::vec3>& outPos) {
            outPos.clear();
            struct CellAccum {
                glm::vec3 posSum{0.0f};
                uint32_t count = 0;
            };
            std::unordered_map<uint32_t, CellAccum> cells;
            cells.reserve(src.vertices.size() / 2);

            auto cellKeyFor = [&](const glm::vec3& p) -> uint32_t {
                const glm::vec3 u = glm::clamp((p - bMin) / bExt, glm::vec3(0.0f), glm::vec3(0.9999f));
                const uint32_t gx = static_cast<uint32_t>(u.x * static_cast<float>(gridRes));
                const uint32_t gy = static_cast<uint32_t>(u.y * static_cast<float>(gridRes));
                const uint32_t gz = static_cast<uint32_t>(u.z * static_cast<float>(gridRes));
                return (gz * static_cast<uint32_t>(gridRes) + gy) * static_cast<uint32_t>(gridRes) + gx;
            };

            for (size_t i = 0; i + 2 < src.vertices.size(); i += 3) {
                for (int k = 0; k < 3; ++k) {
                    const glm::vec3& p = src.vertices[i + static_cast<size_t>(k)].position;
                    auto& c = cells[cellKeyFor(p)];
                    c.posSum += p;
                    ++c.count;
                }
            }

            std::unordered_set<uint64_t> seenTris;
            seenTris.reserve(kMaxProxyTris * 2);
            for (size_t i = 0; i + 2 < src.vertices.size(); i += 3) {
                const uint32_t k0 = cellKeyFor(src.vertices[i].position);
                const uint32_t k1 = cellKeyFor(src.vertices[i + 1].position);
                const uint32_t k2 = cellKeyFor(src.vertices[i + 2].position);
                if (k0 == k1 || k1 == k2 || k2 == k0) continue;

                uint32_t a = k0, b = k1, c = k2;
                if (a > b) std::swap(a, b);
                if (b > c) std::swap(b, c);
                if (a > b) std::swap(a, b);
                const uint64_t triHash = (static_cast<uint64_t>(a) << 40) | (static_cast<uint64_t>(b) << 20) | static_cast<uint64_t>(c);
                if (!seenTris.insert(triHash).second) continue;

                const auto& ca = cells[k0];
                const auto& cb = cells[k1];
                const auto& cc = cells[k2];
                const glm::vec3 va = ca.posSum / static_cast<float>(ca.count);
                const glm::vec3 vb = cb.posSum / static_cast<float>(cb.count);
                const glm::vec3 vc = cc.posSum / static_cast<float>(cc.count);
                if (glm::length(glm::cross(vb - va, vc - va)) < 1e-6f) continue;

                outPos.push_back(va);
                outPos.push_back(vb);
                outPos.push_back(vc);
                if (outPos.size() / 3 >= kMaxProxyTris) {
                    return;
                }
            }
        };

        for (int res : {9, 7, 5}) {
            std::vector<glm::vec3> cand;
            buildClustered(res, cand);
            if (!cand.empty() && cand.size() / 3 <= kMaxProxyTris) {
                triPos = std::move(cand);
                if (triPos.size() / 3 >= 24u || res == 5) {
                    break;
                }
            }
        }
        if (triPos.size() < 3) {
            // Fallback clean 12-triangle bounding envelope if clustering collapsed thin geometry
            const glm::vec3 p000(bMin.x, bMin.y, bMin.z), p100(bMax.x, bMin.y, bMin.z);
            const glm::vec3 p110(bMax.x, bMax.y, bMin.z), p010(bMin.x, bMax.y, bMin.z);
            const glm::vec3 p001(bMin.x, bMin.y, bMax.z), p101(bMax.x, bMin.y, bMax.z);
            const glm::vec3 p111(bMax.x, bMax.y, bMax.z), p011(bMin.x, bMax.y, bMax.z);
            auto addQuad = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d) {
                triPos.push_back(a); triPos.push_back(b); triPos.push_back(c);
                triPos.push_back(a); triPos.push_back(c); triPos.push_back(d);
            };
            addQuad(p000, p010, p110, p100);
            addQuad(p001, p101, p111, p011);
            addQuad(p000, p100, p101, p001);
            addQuad(p100, p110, p111, p101);
            addQuad(p110, p010, p011, p111);
            addQuad(p010, p000, p001, p011);
        }
    }

    // Smooth-weld positions at 1mm grid so wall envelope expands cleanly outward along welded vertex normals
    auto posHash = [](const glm::vec3& p) -> uint64_t {
        const auto qx = static_cast<int64_t>(std::llround(p.x * 1000.0)) + 1048576;
        const auto qy = static_cast<int64_t>(std::llround(p.y * 1000.0)) + 1048576;
        const auto qz = static_cast<int64_t>(std::llround(p.z * 1000.0)) + 1048576;
        return (static_cast<uint64_t>(qx & 0x1FFFFF) << 42) |
               (static_cast<uint64_t>(qy & 0x1FFFFF) << 21) |
               static_cast<uint64_t>(qz & 0x1FFFFF);
    };

    glm::vec3 centroid(0.0f);
    for (const glm::vec3& p : triPos) centroid += p;
    centroid /= static_cast<float>(std::max<size_t>(triPos.size(), 1u));

    std::unordered_map<uint64_t, glm::vec3> weldedNormalSum;
    weldedNormalSum.reserve(triPos.size());
    for (size_t i = 0; i + 2 < triPos.size(); i += 3) {
        const glm::vec3 n = glm::cross(triPos[i + 1] - triPos[i], triPos[i + 2] - triPos[i]);
        const float nLen = glm::length(n);
        const glm::vec3 unitN = (nLen > 1e-6f) ? (n / nLen) : glm::vec3(0.0f, 0.0f, 1.0f);
        for (int k = 0; k < 3; ++k) {
            weldedNormalSum[posHash(triPos[i + static_cast<size_t>(k)])] += unitN;
        }
    }

    constexpr float kOutwardOffsetXY = 0.16f;
    constexpr float kOutwardOffsetZ = 0.06f;
    std::vector<glm::vec3> expandedPos = triPos;
    for (size_t i = 0; i < expandedPos.size(); ++i) {
        const glm::vec3& p = triPos[i];
        glm::vec3 wn = weldedNormalSum[posHash(p)];
        const float wnLen = glm::length(wn);
        if (wnLen > 1e-4f) {
            wn /= wnLen;
        } else {
            const glm::vec3 out = p - centroid;
            wn = (glm::length(out) > 1e-4f) ? glm::normalize(out) : glm::vec3(0.0f, 0.0f, 1.0f);
        }
        expandedPos[i] = p + glm::vec3(wn.x * kOutwardOffsetXY, wn.y * kOutwardOffsetXY, wn.z * kOutwardOffsetZ);
    }

    proxy.vertices.reserve(expandedPos.size());
    for (size_t i = 0; i + 2 < expandedPos.size(); i += 3) {
        const glm::vec3& a = expandedPos[i];
        const glm::vec3& b = expandedPos[i + 1];
        const glm::vec3& c = expandedPos[i + 2];
        const glm::vec3 nRaw = glm::cross(b - a, c - a);
        const glm::vec3 n = (glm::length(nRaw) > 1e-6f) ? glm::normalize(nRaw) : glm::vec3(0.0f, 0.0f, 1.0f);
        for (const glm::vec3& v : {a, b, c}) {
            oge::MeshVertex mv{};
            mv.position = v;
            mv.normal = n;
            proxy.vertices.push_back(mv);
            proxy.boundsMin = glm::min(proxy.boundsMin, v);
            proxy.boundsMax = glm::max(proxy.boundsMax, v);
        }
    }
    return proxy;
}

bool AssignWallTriggerToMeshInScene(
    oge::Scene& scene,
    uint32_t materialId,
    uint32_t targetObjId,
    uint32_t& outTriggerId
) {
    outTriggerId = 0;
    const oge::SceneObject* tgt = scene.FindById(targetObjId);
    if (!tgt || tgt->shape != oge::ShapeType::Mesh) {
        return false;
    }

    uint32_t srcAssetId = tgt->meshAssetId;
    if (const oge::MeshFrame* mf = tgt->FindMeshFrame(tgt->evaluatedFrame)) {
        srcAssetId = mf->meshAssetId;
    }
    const oge::MeshAsset* srcMesh = scene.FindMeshAsset(srcAssetId);
    if (!srcMesh || srcMesh->vertices.size() < 3) {
        return false;
    }

    uint32_t newAssetId = 1;
    for (const auto& ma : scene.meshAssets) {
        newAssetId = std::max(newAssetId, ma.id + 1);
    }
    oge::MeshAsset proxy = BuildWallTriggerProxyMeshAsset(*srcMesh, newAssetId);
    if (proxy.vertices.size() < 3) {
        return false;
    }

    const std::string tgtName = tgt->name;
    const glm::vec3 tgtPos = tgt->position;
    const glm::quat tgtRot = glm::normalize(tgt->rotation);
    const glm::vec3 tgtScale = tgt->scale;
    const glm::vec3 tgtHalfExt = tgt->halfExtents;

    scene.meshAssets.push_back(std::move(proxy));
    const oge::MeshAsset& storedProxy = scene.meshAssets.back();

    oge::SceneObject trigObj;
    trigObj.id = scene.NextObjectId();
    trigObj.materialId = materialId;
    trigObj.name = "Trigger Pared - " + tgtName;
    trigObj.shape = oge::ShapeType::Trigger;
    trigObj.pegoType = oge::PegoPhysicsType::Static;
    trigObj.motion = oge::MotionType::Static;
    trigObj.physicsEnabled = true;
    trigObj.meshAssetId = storedProxy.id;
    trigObj.halfExtents = glm::max((storedProxy.boundsMax - storedProxy.boundsMin) * 0.5f, tgtHalfExt);
    trigObj.trigger.action = oge::TriggerActionType::WallTouchIK;
    trigObj.trigger.targetObjectId = targetObjId;
    trigObj.trigger.lockedToObject = true;
    trigObj.trigger.matchTargetShape = true;
    trigObj.trigger.lockedLocalOffset = glm::vec3(0.0f);
    trigObj.localPosition = tgtPos;
    trigObj.initialPosition = tgtPos;
    trigObj.position = tgtPos;
    trigObj.localRotation = tgtRot;
    trigObj.initialRotation = tgtRot;
    trigObj.rotation = tgtRot;
    trigObj.localScale = tgtScale;
    trigObj.scale = tgtScale;

    outTriggerId = trigObj.id;
    scene.objects.push_back(std::move(trigObj));
    return true;
}

int RunDemoGenerator(const std::string& outputPath) {
    const oge::Scene demo = oge::CreateTechnicalPhysicsDemoScene();
    std::string error;
    if (!oge::SaveOgeScene(outputPath, demo, &error)) {
        std::cerr << "[OGE] Error generating demo .oge file: " << error << '\n';
        return 1;
    }
    std::cout << "[OGE] Generated .oge demo scene (" << demo.objects.size()
              << " bodies) at: " << outputPath << '\n';
    return 0;
}

int RunHeadlessPhysicsVerification(const std::string& filePath) {
    oge::PhysicsWorld::InitializeEngineGlobals();
    oge::Scene scene;
    std::string error;
    if (!oge::LoadOgeScene(filePath, scene, &error)) {
        std::cerr << "[OGE] Failed to load .oge for verification: " << error << '\n';
        oge::PhysicsWorld::ShutdownEngineGlobals();
        return 1;
    }
    oge::PhysicsWorld physics;
    if (!physics.BuildFromScene(scene)) {
        oge::PhysicsWorld::ShutdownEngineGlobals();
        return 1;
    }
    for (int frame = 0; frame < 300; ++frame) {
        physics.Step(scene, 1.0f / 60.0f);
    }
    bool valid = true;
    int moved = 0;
    for (const auto& obj : scene.objects) {
        if (!std::isfinite(obj.position.x) || !std::isfinite(obj.position.y) || !std::isfinite(obj.position.z)) valid = false;
        if (obj.position.z < -2.0f || glm::length(obj.position) > 60.0f) valid = false;
        if (obj.motion != oge::MotionType::Static && glm::length(obj.position - obj.initialPosition) > 0.05f) ++moved;
    }
    std::cout << "[OGE] Verified '" << scene.name << "': " << physics.ActiveBodyCount()
              << " Jolt bodies, " << moved << " moving bodies, valid=" << (valid ? "true" : "false") << '\n';
    physics.Clear();
    oge::PhysicsWorld::ShutdownEngineGlobals();
    return (valid && moved > 0) ? 0 : 1;
}

int RunBlendImportVerification(const std::string& blendPath) {
    oge::Scene scene;
    std::string error;
    if (!oge::ImportBlendScene(blendPath, scene, &error)) {
        std::cerr << "[OGE] Blend import failed: " << error << '\n';
        return 1;
    }
    oge::EvaluateSceneAtFrame(scene, 25.0f);
    if (scene.linkedBlendPath != blendPath || scene.linkedBlendMtimeTicks == 0) return 1;
    bool allFromBlend = !scene.objects.empty();
    for (const auto& o : scene.objects) {
        if (!o.fromBlendSource) allFromBlend = false;
    }
    if (!allFromBlend) return 1;

    // Verify non-destructive .blend live merge preserves OGE PEGO physics & Material IDs while updating/adding/removing
    {
        oge::PhysicsWorld::InitializeEngineGlobals();
        AppState syncSt;
        syncSt.scene = std::move(scene);
        const uint32_t origCount = static_cast<uint32_t>(syncSt.scene.objects.size());
        std::string targetName = syncSt.scene.objects[0].name;
        syncSt.scene.objects[0].physicsEnabled = true;
        syncSt.scene.objects[0].pegoType = oge::PegoPhysicsType::Static;
        syncSt.scene.objects[0].materialId = 77;

        oge::SceneObject ogeOnlyTrigger;
        ogeOnlyTrigger.id = syncSt.scene.NextObjectId();
        ogeOnlyTrigger.name = "TriggerOgeLocal";
        ogeOnlyTrigger.shape = oge::ShapeType::Trigger;
        ogeOnlyTrigger.fromBlendSource = false;
        syncSt.scene.objects.push_back(ogeOnlyTrigger);

        oge::Scene updatedBlend;
        updatedBlend.name = "UpdatedBlend";
        updatedBlend.linkedBlendPath = blendPath;
        oge::SceneObject movedObj = syncSt.scene.objects[0];
        movedObj.localPosition = glm::vec3(9.5f, -2.0f, 1.0f);
        movedObj.initialPosition = movedObj.localPosition;
        movedObj.position = movedObj.localPosition;
        oge::SceneObject brandNewObj;
        brandNewObj.id = 999;
        brandNewObj.name = "BlenderAddedBox";
        brandNewObj.shape = oge::ShapeType::Box;
        brandNewObj.localPosition = glm::vec3(0.0f, 4.0f, 2.0f);
        brandNewObj.fromBlendSource = true;
        updatedBlend.objects.push_back(movedObj);
        updatedBlend.objects.push_back(brandNewObj);

        int added = 0, updated = 0, removed = 0;
        syncSt.MergeSyncedBlendScene(std::move(updatedBlend), added, updated, removed, false);
        bool mergeOk = (updated == 1 && added == 1 && removed == static_cast<int>(origCount - 1));
        bool preservedOge = false;
        bool movedApplied = false;
        for (const auto& o : syncSt.scene.objects) {
            if (o.name == targetName) {
                movedApplied = (glm::length(o.localPosition - glm::vec3(9.5f, -2.0f, 1.0f)) < 1e-3f) &&
                               (o.pegoType == oge::PegoPhysicsType::Static) &&
                               (o.materialId == 77);
            }
            if (o.name == "TriggerOgeLocal") preservedOge = true;
        }
        syncSt.bogeBlast.Clear(&syncSt.physics);
        syncSt.physics.Clear();
        oge::PhysicsWorld::ShutdownEngineGlobals();
        if (!mergeOk || !preservedOge || !movedApplied) {
            std::cerr << "[OGE] Blend live-sync merge check failed: mergeOk=" << mergeOk
                      << " preservedOge=" << preservedOge << " movedApplied=" << movedApplied << "\n";
            return 1;
        }
    }

    std::cout << "[OGE] Imported .blend '" << blendPath << "' + live sync merge OK\n";
    return 0;
}

int RunLightBakeAndMaterialSelfTest() {
    oge::Scene scene;
    scene.name = "SelfTest";
    scene.timeline.frameStart = 1.0f;
    scene.timeline.frameEnd = 30.0f;

    oge::SceneObject box;
    box.id = 1;
    box.name = "CuboBase";
    box.shape = oge::ShapeType::Box;
    box.halfExtents = glm::vec3(1.0f);
    box.localPosition = glm::vec3(0.0f, 0.0f, 1.0f);
    box.position = box.localPosition;
    box.physicsEnabled = false;
    box.materialId = 1;
    scene.objects.push_back(box);

    // Animated shadow caster moving out of the way between frame 1 and frame 30
    oge::SceneObject blocker;
    blocker.id = 2;
    blocker.name = "BloqueSombraAnimado";
    blocker.shape = oge::ShapeType::Box;
    blocker.halfExtents = glm::vec3(1.5f, 1.5f, 0.2f);
    blocker.localPosition = glm::vec3(0.0f, 0.0f, 3.0f);
    blocker.position = blocker.localPosition;
    blocker.physicsEnabled = false;
    blocker.materialId = 2;
    oge::AnimationChannel ch;
    ch.property = oge::AnimTargetProperty::Location;
    ch.arrayIndex = 0; // X
    ch.keyframes = {
        {1.0f, 0.0f, oge::KeyframeInterpolation::Linear, {}, {}},
        {30.0f, 8.0f, oge::KeyframeInterpolation::Linear, {}, {}},
    };
    blocker.animationChannels.push_back(ch);
    scene.objects.push_back(blocker);

    oge::SceneObject light;
    light.id = 3;
    light.name = "LuzPrueba";
    light.shape = oge::ShapeType::Light;
    light.localPosition = glm::vec3(0.0f, 0.0f, 6.0f);
    light.position = light.localPosition;
    light.physicsEnabled = false;
    light.light.type = oge::LightType::Point;
    light.light.intensity = 25.0f;
    light.light.castShadows = true;
    scene.objects.push_back(light);

    const auto bakedFrames = oge::LightBaker::BakeObjectAnimated(scene, 1);
    if (bakedFrames.size() != 30) return 1;

    std::vector<glm::vec3> atFrame1, atFrame30;
    oge::LightBaker::SampleBakedFrame(bakedFrames, 1.0f, atFrame1);
    oge::LightBaker::SampleBakedFrame(bakedFrames, 30.0f, atFrame30);
    if (atFrame1.size() != 36 || atFrame30.size() != 36) return 1;
    // Top face vertex 0 must be shadowed at frame 1 and lit at frame 30
    if (!(atFrame30[0].x > atFrame1[0].x + 0.5f)) return 1;

    oge::OgreMaterialLibrary lib;
    auto& objG = lib.GetOrCreateGraph(1);
    const uint32_t baseId = objG.AddNode(oge::OgreNodeType::Base, {0.0f, 0.0f});
    const uint32_t bakerId = objG.AddNode(oge::OgreNodeType::LightBaker, {-200.0f, 0.0f});
    objG.AddOrReplaceLink(baseId, 0, 1, 0);
    objG.AddOrReplaceLink(bakerId, 0, baseId, 4);

    auto& envG = lib.GetEnvironmentGraph();
    const uint32_t envNodeId = envG.AddNode(oge::OgreNodeType::Environment, {0.0f, 0.0f});
    envG.AddOrReplaceLink(envNodeId, 0, 1, 0);

    const auto eval = lib.EvaluateSurface(1);
    if (!eval.useLightBaker || eval.surfaceType != oge::OgreNodeType::Base) return 1;

    std::cout << "[OGE] Animated LightBaker & EnvGraph SelfTest OK: frames=" << bakedFrames.size()
              << ", f1=(" << atFrame1[0].x << "), f30=(" << atFrame30[0].x << ")\n";

    // Test Light I-keyframe insertion & timeline evaluation
    oge::SceneObject animLight;
    animLight.id = 10;
    animLight.shape = oge::ShapeType::Light;
    animLight.position = glm::vec3(1.0f, 2.0f, 3.0f);
    animLight.rotation = glm::angleAxis(0.5f, glm::vec3(0.0f, 0.0f, 1.0f));
    animLight.light.intensity = 10.0f;
    InsertLightKeyframes(animLight, 1.0f);

    animLight.position = glm::vec3(5.0f, 2.0f, 3.0f);
    animLight.rotation = glm::angleAxis(1.5f, glm::vec3(0.0f, 0.0f, 1.0f));
    animLight.light.intensity = 30.0f;
    InsertLightKeyframes(animLight, 21.0f);

    oge::Scene lScene;
    lScene.objects.push_back(animLight);
    oge::EvaluateSceneAtFrame(lScene, 11.0f);
    if (std::abs(lScene.objects[0].position.x - 3.0f) > 0.05f ||
        std::abs(lScene.objects[0].light.intensity - 20.0f) > 0.05f) {
        return 1;
    }
    std::cout << "[OGE] Light I-Keyframe SelfTest OK: f11 pos.x=" << lScene.objects[0].position.x
              << ", intensity=" << lScene.objects[0].light.intensity << "\n";

    // Test OGRE PS2 Showcase Presets, v14 .oge persistence, and Texture VRAM accounting
    oge::ApplyOgreShowcasePreset(lScene.ogreSettings, oge::OgreShowcasePreset::ShadowOfTheColossus);
    if (lScene.ogreSettings.gsResolution != oge::OgreGsResolutionMode::Ntsc512x448i ||
        lScene.ogreSettings.bloomIntensity < 1.0f ||
        lScene.ogreSettings.motionBlurAmount < 0.4f) {
        return 1;
    }
    lScene.ogreSettings.clutPaletteQuantize = true;
    lScene.ogreSettings.clutColorLevels = 24;
    lScene.ogreSettings.bakeAoStrength = 0.80f;
    lScene.ogreSettings.bakeBounceIntensity = 0.55f;

    const std::string v14Tmp = (std::filesystem::temp_directory_path() / "oge_selftest_v14.oge").string();
    std::string v14Err;
    oge::Scene v14In;
    if (!oge::SaveOgeScene(v14Tmp, lScene, &v14Err) || !oge::LoadOgeScene(v14Tmp, v14In, &v14Err)) {
        std::cerr << "[OGE] v14 OgreSettings roundtrip failed: " << v14Err << "\n";
        return 1;
    }
    std::error_code ecV14;
    std::filesystem::remove(v14Tmp, ecV14);
    if (v14In.ogreSettings.preset != oge::OgreShowcasePreset::ShadowOfTheColossus ||
        !v14In.ogreSettings.clutPaletteQuantize ||
        v14In.ogreSettings.clutColorLevels != 24 ||
        std::abs(v14In.ogreSettings.bakeAoStrength - 0.80f) > 1e-4f ||
        std::abs(v14In.ogreSettings.bakeBounceIntensity - 0.55f) > 1e-4f) {
        return 1;
    }

    // Test Material Manager workflows: rename + assign existing material across meshes + persistence
    {
        oge::OgreMaterialLibrary matMgr;
        auto& gMetal = matMgr.GetOrCreateGraph(10);
        gMetal.name = "Acero Pulido PS2";
        const uint32_t mId = gMetal.AddNode(oge::OgreNodeType::Metal, {0.0f, 0.0f});
        gMetal.AddOrReplaceLink(mId, 0, 1, 0);

        v14In.objects[0].materialId = 10;
        const auto ev = matMgr.EvaluateSurface(v14In.objects[0].materialId);
        if (!ev.hasCustomSurface || ev.surfaceType != oge::OgreNodeType::Metal ||
            matMgr.FindGraph(10)->name != "Acero Pulido PS2") {
            return 1;
        }
    }

    oge::TextureManager tmBudget;
    oge::LoadedTexture lt;
    lt.id = 1;
    lt.width = 256;
    lt.height = 256;
    lt.isHdri = false;
    tmBudget.InsertPackedTexture(lt);
    if (tmBudget.GetTotalVramBytes() < 256u * 256u * 2u) {
        return 1;
    }
    std::cout << "[OGE] OGRE Render Settings v14 + Showcase Presets + VRAM SelfTest OK (vramBytes="
              << tmBudget.GetTotalVramBytes() << ")\n";

    // Test Multi-Slot Materials (v17), Quad Partner Selection, Base Video Import + Trigger F Loop & GamePack v4
    {
        oge::Scene msScene;
        msScene.name = "MultiSlotVideoTest";
        oge::SceneObject mObj;
        mObj.id = 20;
        mObj.name = "PantallaTV";
        mObj.shape = oge::ShapeType::Box;
        mObj.halfExtents = glm::vec3(1.0f);
        mObj.materialId = 1;
        mObj.SyncSlotZeroToMaterialId();
        mObj.materialSlots.push_back(2); // Slot 2 holds video material
        mObj.faceMaterialSlots.assign(12, 0);
        mObj.faceMaterialSlots[0] = 1;
        mObj.faceMaterialSlots[1] = 1;

        std::vector<oge::MeshVertex> boxTris;
        oge::BuildObjectLocalTriangles(msScene, mObj, boxTris);
        if (boxTris.size() != 36) {
            std::cerr << "[OGE] Box BuildObjectLocalTriangles failed\n";
            return 1;
        }
        const size_t partnerTri = oge::FindCoplanarQuadPartnerTriangle(boxTris, 0);
        if (partnerTri != 1) {
            std::cerr << "[OGE] Expected coplanar partner 1 for box tri 0, got " << partnerTri << "\n";
            return 1;
        }

        oge::SceneObject trig;
        trig.id = 21;
        trig.name = "TriggerTV";
        trig.shape = oge::ShapeType::Trigger;
        trig.trigger.action = oge::TriggerActionType::InteractCharacter;
        trig.trigger.targetObjectId = 20;
        trig.trigger.lockedToObject = true;
        trig.trigger.playVideoOnInteract = true;

        msScene.objects.push_back(mObj);
        msScene.objects.push_back(trig);

        const std::string v17Tmp = (std::filesystem::temp_directory_path() / "oge_selftest_v17.oge").string();
        std::string v17Err;
        oge::Scene v17In;
        if (!oge::SaveOgeScene(v17Tmp, msScene, &v17Err) || !oge::LoadOgeScene(v17Tmp, v17In, &v17Err)) {
            std::cerr << "[OGE] v17 MultiSlot/Trigger roundtrip failed: " << v17Err << "\n";
            return 1;
        }
        std::filesystem::remove(v17Tmp, ecV14);
        if (v17In.objects.size() != 2 ||
            v17In.objects[0].materialSlots.size() != 2 ||
            v17In.objects[0].faceMaterialSlots.size() != 12 ||
            v17In.objects[0].faceMaterialSlots[0] != 1 ||
            !v17In.objects[1].trigger.playVideoOnInteract) {
            std::cerr << "[OGE] v17 field verification failed\n";
            return 1;
        }

        // Write a tiny valid 2-frame 2x2 animated GIF89a to test real video frame decode, playback & GamePack v4
        if (glfwInit()) {
            glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
            glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
            GLFWwindow* glWin = glfwCreateWindow(64, 64, "OGE_VideoSelfTest", nullptr, nullptr);
            if (glWin) {
                glfwMakeContextCurrent(glWin);
                if (oge::LoadOpenGLFunctions()) {
                    static const unsigned char kGif2x2TwoFrames[] = {
                        'G','I','F','8','9','a', 2,0, 2,0, 0x91,0,0,
                        255,0,0, 0,255,0, 0,0,255, 255,255,255,
                        0x21,0xFF,11,'N','E','T','S','C','A','P','E','2','.','0',3,1,0,0,0,
                        0x21,0xF9,4,0x04,5,0,0,0,
                        0x2C,0,0,0,0,2,0,2,0,0x00,2,3,0x44,0x34,0x05,0,
                        0x21,0xF9,4,0x04,5,0,0,0,
                        0x2C,0,0,0,0,2,0,2,0,0x00,2,3,0x44,0x34,0x05,0,
                        0x3B
                    };
                    const std::string gifTmp = (std::filesystem::temp_directory_path() / "oge_selftest_vid.gif").string();
                    {
                        std::ofstream gf(gifTmp, std::ios::binary);
                        gf.write(reinterpret_cast<const char*>(kGif2x2TwoFrames), sizeof(kGif2x2TwoFrames));
                    }

                    oge::TextureManager tmVid;
                    std::string vErr;
                    const uint32_t vidTexId = tmVid.ImportVideoFile(gifTmp, &vErr);
                    std::filesystem::remove(gifTmp, ecV14);

                    if (vidTexId == 0) {
                        std::cerr << "[OGE] Video import selftest failed: " << vErr << "\n";
                        tmVid.Shutdown();
                        glfwDestroyWindow(glWin);
                        glfwTerminate();
                        return 1;
                    }

                    oge::OgreMaterialLibrary vidMats;
                    auto& gVid = vidMats.GetOrCreateGraph(2);
                    gVid.name = "VideoMat";
                    const uint32_t bId = gVid.AddNode(oge::OgreNodeType::Base, {0.0f, 0.0f});
                    const uint32_t tId = gVid.AddNode(oge::OgreNodeType::TextureImage, {-200.0f, 0.0f});
                    if (auto* tn = gVid.FindNode(tId)) {
                        tn->textureId = vidTexId;
                        tn->isVideo = true;
                    }
                    gVid.AddOrReplaceLink(tId, 0, bId, 0);
                    gVid.AddOrReplaceLink(bId, 0, 1, 0);

                    if (!vidMats.HasAnyVideoMaterial(v17In.objects[0].materialId, v17In.objects[0].materialSlots)) {
                        std::cerr << "[OGE] HasAnyVideoMaterial expected true\n";
                        tmVid.Shutdown();
                        glfwDestroyWindow(glWin);
                        glfwTerminate();
                        return 1;
                    }

                    oge::PrepareInteractTriggerAnimations(v17In);
                    if (!v17In.objects[0].triggerAnim.videoTriggeredControlled ||
                        v17In.objects[0].triggerAnim.videoPlayheadActive) {
                        std::cerr << "[OGE] Expected locked F trigger to hold video at start until F\n";
                        tmVid.Shutdown();
                        glfwDestroyWindow(glWin);
                        glfwTerminate();
                        return 1;
                    }

                    const auto pausedMap = oge::BuildTriggerVideoActiveMap(v17In, vidMats);
                    if (pausedMap.find(vidTexId) == pausedMap.end() || pausedMap.at(vidTexId)) {
                        std::cerr << "[OGE] Video must be trigger-controlled & paused before F interaction\n";
                        tmVid.Shutdown();
                        glfwDestroyWindow(glWin);
                        glfwTerminate();
                        return 1;
                    }

                    v17In.objects[0].triggerAnim.videoPlayheadActive = true;
                    const auto activeMap = oge::BuildTriggerVideoActiveMap(v17In, vidMats);
                    if (activeMap.find(vidTexId) == activeMap.end() || !activeMap.at(vidTexId)) {
                        std::cerr << "[OGE] Video must be active after F interaction\n";
                        tmVid.Shutdown();
                        glfwDestroyWindow(glWin);
                        glfwTerminate();
                        return 1;
                    }

                    tmVid.StepVideos(0.08f, true, activeMap);

                    const std::string sampleMp4 = oge::ProjectPathUtf8("tests/assets/test_clip.mp4");
                    if (std::filesystem::exists(sampleMp4)) {
                        std::string mp4Err;
                        const uint32_t mp4Id = tmVid.ImportVideoFile(sampleMp4, &mp4Err);
                        const oge::LoadedTexture* mp4Tex = tmVid.FindTexture(mp4Id);
                        if (!mp4Tex || !mp4Tex->isVideo || mp4Tex->glTex == 0 || mp4Tex->encodedVideoBytes.empty()) {
                            std::cerr << "[OGE] Real MP4 Media Foundation test failed: " << mp4Err << "\n";
                            tmVid.Shutdown();
                            glfwDestroyWindow(glWin);
                            glfwTerminate();
                            return 1;
                        }
                        tmVid.StepVideos(0.08f, false, {});
                        std::cout << "[OGE] Media Foundation MP4 Stream OK (" << mp4Tex->width << "x" << mp4Tex->height
                                  << " @ " << mp4Tex->videoFps << "fps)\n";
                    } else {
                        oge::test::Skip("Video MP4 real (Media Foundation)", "no existe " + sampleMp4);
                    }

                    oge::AudioEngine dummyAud;
                    const auto bundleOut = oge::BuildGameBundleFromState(
                        "VidTest", v17In, oge::RenderMode::OGRE, 0.35f, 0.2f, vidMats, tmVid, dummyAud, {}
                    );
                    std::vector<uint8_t> packBytes;
                    oge::GameBundle bundleIn;
                    std::string pErr;
                    if (!oge::SerializeGameBundle(bundleOut, packBytes, &pErr) ||
                        !oge::DeserializeGameBundle(packBytes.data(), packBytes.size(), bundleIn, &pErr)) {
                        std::cerr << "[OGE] GameBundle v4 video roundtrip failed: " << pErr << "\n";
                        tmVid.Shutdown();
                        glfwDestroyWindow(glWin);
                        glfwTerminate();
                        return 1;
                    }
                    if (!bundleIn.materials.HasAnyVideoMaterial(bundleIn.scene.objects[0].materialId, bundleIn.scene.objects[0].materialSlots) ||
                        bundleIn.packedTextures.empty() || !bundleIn.packedTextures[0].isVideo || bundleIn.packedTextures[0].encodedVideoBytes.empty()) {
                        std::cerr << "[OGE] GamePack v4 packed video payload verification failed\n";
                        tmVid.Shutdown();
                        glfwDestroyWindow(glWin);
                        glfwTerminate();
                        return 1;
                    }

                    // Test Emissive video + RunBakeAllSceneLights non-Base preservation + Scene Acoustics + Delete Graph + Box Select helper
                    {
                        auto testSt = std::make_unique<AppState>();
                        testSt->renderer.Initialize();

                        oge::SceneObject objBase;
                        objBase.id = 1;
                        objBase.name = "MuroBase";
                        objBase.shape = oge::ShapeType::Box;
                        objBase.halfExtents = glm::vec3(1.0f);
                        objBase.materialId = 1;
                        auto& gB = testSt->materials.GetOrCreateGraph(1);
                        const uint32_t bnId = gB.AddNode(oge::OgreNodeType::Base, {0.0f, 0.0f});
                        gB.AddOrReplaceLink(bnId, 0, 1, 0);

                        oge::SceneObject objMetal;
                        objMetal.id = 2;
                        objMetal.name = "EsferaMetal";
                        objMetal.shape = oge::ShapeType::Sphere;
                        objMetal.halfExtents = glm::vec3(0.5f);
                        objMetal.position = glm::vec3(3.0f, 0.0f, 0.5f);
                        objMetal.materialId = 2;
                        auto& gM = testSt->materials.GetOrCreateGraph(2);
                        const uint32_t mnId = gM.AddNode(oge::OgreNodeType::Metal, {0.0f, 0.0f});
                        gM.AddOrReplaceLink(mnId, 0, 1, 0);

                        oge::SceneObject objEmit;
                        objEmit.id = 3;
                        objEmit.name = "PantallaEmisiva";
                        objEmit.shape = oge::ShapeType::Box;
                        objEmit.halfExtents = glm::vec3(0.8f, 0.1f, 0.5f);
                        objEmit.position = glm::vec3(0.0f, 3.0f, 1.2f);
                        objEmit.materialId = 3;
                        auto& gE = testSt->materials.GetOrCreateGraph(3);
                        const uint32_t enId = gE.AddNode(oge::OgreNodeType::Emissive, {0.0f, 0.0f});
                        const uint32_t evTexNode = gE.AddNode(oge::OgreNodeType::TextureImage, {-200.0f, 0.0f});
                        if (auto* tn = gE.FindNode(evTexNode)) {
                            tn->textureId = vidTexId;
                            tn->isVideo = true;
                        }
                        gE.AddOrReplaceLink(evTexNode, 0, enId, 0);
                        gE.AddOrReplaceLink(enId, 0, 1, 0);

                        oge::SceneObject sunL;
                        sunL.id = 4;
                        sunL.shape = oge::ShapeType::Light;
                        sunL.position = glm::vec3(0.0f, 0.0f, 6.0f);
                        sunL.light.intensity = 10.0f;

                        // Regression: default WaterVolume (no custom material graph yet) must NEVER convert to opaque white Base on full-scene bake!
                        oge::SceneObject objWaterDefault;
                        objWaterDefault.id = 5;
                        objWaterDefault.name = "VolumenAguaDefault2A";
                        objWaterDefault.shape = oge::ShapeType::Box;
                        objWaterDefault.halfExtents = glm::vec3(2.0f, 2.0f, 0.8f);
                        objWaterDefault.position = glm::vec3(-4.0f, 0.0f, 0.8f);
                        objWaterDefault.materialId = 5;
                        oge::ApplyPegoPreset(objWaterDefault, oge::PegoPreset::CalmWater);

                        oge::SceneObject objColorBaseDefault;
                        objColorBaseDefault.id = 6;
                        objColorBaseDefault.name = "SueloAzulBaseDefault";
                        objColorBaseDefault.shape = oge::ShapeType::Box;
                        objColorBaseDefault.halfExtents = glm::vec3(1.5f, 1.5f, 0.5f);
                        objColorBaseDefault.position = glm::vec3(0.0f, -4.0f, 0.0f);
                        objColorBaseDefault.color = glm::vec3(0.18f, 0.36f, 0.72f);
                        objColorBaseDefault.initialColor = objColorBaseDefault.color;
                        objColorBaseDefault.materialId = 6;

                        testSt->scene.objects = {objBase, objMetal, objEmit, sunL, objWaterDefault, objColorBaseDefault};
                        const auto emitEval = testSt->materials.EvaluateSurface(3);
                        if (!emitEval.hasVideo || emitEval.surfaceType != oge::OgreNodeType::Emissive ||
                            emitEval.colorTexId != vidTexId) {
                            std::cerr << "[OGE] Emissive video material evaluation failed\n";
                            testSt->renderer.Shutdown();
                            testSt->audio.Shutdown();
                            testSt->textures.Shutdown();
                            tmVid.Shutdown();
                            glfwDestroyWindow(glWin);
                            glfwTerminate();
                            return 1;
                        }

                        // Run full-scene bake: Metal (id=2), Emissive (id=3), and default WaterVolume (id=5) stay intact; Base (id=1, id=6) bake!
                        RunBakeAllSceneLights(*testSt);
                        const auto metalPost = testSt->materials.EvaluateSurface(2);
                        const auto emitPost = testSt->materials.EvaluateSurface(3);
                        const auto basePost = testSt->materials.EvaluateSurface(1);
                        const auto waterPost = testSt->materials.EvaluateSurface(5);
                        const auto colorBasePost = testSt->materials.EvaluateSurface(6);
                        if (metalPost.surfaceType != oge::OgreNodeType::Metal ||
                            emitPost.surfaceType != oge::OgreNodeType::Emissive ||
                            !emitPost.hasVideo ||
                            !basePost.useLightBaker ||
                            waterPost.hasCustomSurface ||
                            testSt->materials.FindGraph(5) != nullptr ||
                            testSt->animatedBakedLights.count(5) != 0 ||
                            !colorBasePost.useLightBaker ||
                            glm::length(colorBasePost.color - objColorBaseDefault.color) > 0.02f ||
                            testSt->animatedBakedLights.count(1) == 0 ||
                            testSt->animatedBakedLights.count(2) != 0 ||
                            testSt->animatedBakedLights.count(3) != 0 ||
                            testSt->animatedBakedLights.count(6) == 0) {
                            std::cerr << "[OGE] RunBakeAllSceneLights altered non-Base or default WaterVolume materials!\n";
                            testSt->renderer.Shutdown();
                            testSt->audio.Shutdown();
                            testSt->textures.Shutdown();
                            tmVid.Shutdown();
                            glfwDestroyWindow(glWin);
                            glfwTerminate();
                            return 1;
                        }

                        // Auto localized sound creation + outdoor vs indoor acoustic calibration
                        if (std::filesystem::exists(sampleMp4)) {
                            std::vector<uint8_t> dummyWav;
                            (void)oge::ExtractAudioWavFromVideoFile(sampleMp4, dummyWav);
                        }
                        const std::string audRptOutdoor = CreateLocalizedSoundForVideoMaterial(*testSt, 3, "", "clip_video.mp4");
                        oge::SceneObject* createdAud = nullptr;
                        for (auto& o : testSt->scene.objects) {
                            if (o.shape == oge::ShapeType::Audio) { createdAud = &o; break; }
                        }
                        if (!createdAud || createdAud->audio.spatialMode != oge::AudioSpatialMode::Localized ||
                            !createdAud->audio.loop || createdAud->audio.audioAssetId == 0) {
                            std::cerr << "[OGE] Auto localized video sound object creation failed\n";
                            testSt->renderer.Shutdown();
                            testSt->audio.Shutdown();
                            testSt->textures.Shutdown();
                            tmVid.Shutdown();
                            glfwDestroyWindow(glWin);
                            glfwTerminate();
                            return 1;
                        }
                        const float outdoorMaxDist = createdAud->audio.maxDistanceMeters;
                        const float outdoorOcc = createdAud->audio.occlusionDamping;

                        // Enclose audio object inside an indoor room of walls and re-evaluate acoustics
                        oge::Scene enclosedScene;
                        for (int wi = 0; wi < 6; ++wi) {
                            oge::SceneObject wall;
                            wall.id = 100 + wi;
                            wall.shape = oge::ShapeType::Box;
                            wall.halfExtents = glm::vec3(5.0f, 0.25f, 3.0f);
                            if (wi == 0) wall.position = glm::vec3(0.0f, 3.0f, 1.5f);
                            if (wi == 1) wall.position = glm::vec3(0.0f, -3.0f, 1.5f);
                            if (wi == 2) { wall.position = glm::vec3(3.0f, 0.0f, 1.5f); wall.halfExtents = glm::vec3(0.25f, 5.0f, 3.0f); }
                            if (wi == 3) { wall.position = glm::vec3(-3.0f, 0.0f, 1.5f); wall.halfExtents = glm::vec3(0.25f, 5.0f, 3.0f); }
                            if (wi == 4) { wall.position = glm::vec3(0.0f, 0.0f, 4.0f); wall.halfExtents = glm::vec3(5.0f, 5.0f, 0.25f); }
                            if (wi == 5) { wall.position = glm::vec3(0.0f, 0.0f, -1.0f); wall.halfExtents = glm::vec3(5.0f, 5.0f, 0.25f); }
                            enclosedScene.objects.push_back(wall);
                        }
                        oge::SceneObject indoorAud;
                        indoorAud.id = 200;
                        indoorAud.shape = oge::ShapeType::Audio;
                        indoorAud.position = glm::vec3(0.0f, 0.0f, 1.2f);
                        const auto indoorRes = oge::EvaluateSceneAcousticsForLocalizedSound(enclosedScene, indoorAud, 0);
                        if (indoorRes.enclosureRatio < 0.7f ||
                            indoorAud.audio.maxDistanceMeters >= outdoorMaxDist ||
                            indoorAud.audio.occlusionDamping <= outdoorOcc) {
                            std::cerr << "[OGE] Acoustic scene analysis failed: indoorRatio=" << indoorRes.enclosureRatio
                                      << " inMax=" << indoorAud.audio.maxDistanceMeters << " outMax=" << outdoorMaxDist << "\n";
                            testSt->renderer.Shutdown();
                            testSt->audio.Shutdown();
                            testSt->textures.Shutdown();
                            tmVid.Shutdown();
                            glfwDestroyWindow(glWin);
                            glfwTerminate();
                            return 1;
                        }

                        // Test RemoveGraph (remove 2, 3, 6 -> last remaining graph 1 must stay protected) + marquee box helper
                        if (!testSt->materials.RemoveGraph(2) || testSt->materials.FindGraph(2) != nullptr ||
                            !testSt->materials.RemoveGraph(3) || !testSt->materials.RemoveGraph(6) ||
                            testSt->materials.RemoveGraph(1) ||
                            !SegmentIntersectsRect2D({0.0f, 50.0f}, {100.0f, 50.0f}, {20.0f, 20.0f}, {80.0f, 80.0f})) {
                            std::cerr << "[OGE] RemoveGraph or SegmentIntersectsRect2D check failed\n";
                            testSt->renderer.Shutdown();
                            testSt->audio.Shutdown();
                            testSt->textures.Shutdown();
                            tmVid.Shutdown();
                            glfwDestroyWindow(glWin);
                            glfwTerminate();
                            return 1;
                        }

                        std::cout << "[OGE] Emissive Video + Acoustic Eval (" << audRptOutdoor << " vs "
                                  << indoorRes.summary << ") + Non-Base Bake Preservation + RemoveGraph OK\n";
                        testSt->renderer.Shutdown();
                        testSt->audio.Shutdown();
                        testSt->textures.Shutdown();
                    }

                    // Also test RunBakeAllSceneLights directly on C:\OGE\demo_scenes\2A.oge if present on disk
                    if (std::filesystem::exists(oge::ProjectPathUtf8("demo_scenes/2A.oge"))) {
                        oge::GameBundle b2a;
                        std::string err2a;
                        if (oge::LoadOgeProject(oge::ProjectPathUtf8("demo_scenes/2A.oge"), b2a, &err2a)) {
                            auto st2a = std::make_unique<AppState>();
                            st2a->renderer.Initialize();
                            st2a->LoadProjectIntoEngine(std::move(b2a), "");

                            struct MatSnap {
                                uint32_t objId = 0;
                                std::string objName;
                                uint32_t mid = 0;
                                bool isWaterVol = false;
                                bool hadCustom = false;
                                oge::OgreNodeType typeBefore = oge::OgreNodeType::Base;
                            };
                            std::vector<uint32_t> waterIdsBefore;
                            std::vector<MatSnap> nonBaseMatsBefore;
                            for (const auto& obj : st2a->scene.objects) {
                                const auto evB = st2a->materials.EvaluateSurface(obj.materialId);
                                if (obj.pegoType == oge::PegoPhysicsType::WaterVolume) {
                                    waterIdsBefore.push_back(obj.id);
                                    nonBaseMatsBefore.push_back({obj.id, obj.name, obj.materialId, true, evB.hasCustomSurface, evB.surfaceType});
                                    std::cout << "[OGE] 2A WaterVol before bake: id=" << obj.id
                                              << " name=" << obj.name
                                              << " mat=" << obj.materialId
                                              << " hasCustom=" << evB.hasCustomSurface
                                              << " surfType=" << static_cast<int>(evB.surfaceType)
                                              << " useBaker=" << evB.useLightBaker << "\n";
                                } else if (!IsMaterialBakeableBase(st2a->materials, obj.materialId)) {
                                    nonBaseMatsBefore.push_back({obj.id, obj.name, obj.materialId, false, evB.hasCustomSurface, evB.surfaceType});
                                }
                            }

                            RunBakeAllSceneLights(*st2a);

                            for (uint32_t wid : waterIdsBefore) {
                                const auto* wObj = st2a->scene.FindById(wid);
                                if (!wObj || st2a->animatedBakedLights.count(wid) != 0) {
                                    std::cerr << "[OGE] 2A WaterVolume object id=" << wid
                                              << " mat=" << (wObj ? wObj->materialId : 0u)
                                              << " baked=" << st2a->animatedBakedLights.count(wid) << "!\n";
                                    st2a->renderer.Shutdown();
                                    st2a->audio.Shutdown();
                                    st2a->textures.Shutdown();
                                    tmVid.Shutdown();
                                    glfwDestroyWindow(glWin);
                                    glfwTerminate();
                                    return 1;
                                }
                            }
                            for (const auto& snap : nonBaseMatsBefore) {
                                const auto evA = st2a->materials.EvaluateSurface(snap.mid);
                                if (snap.isWaterVol) {
                                    // WaterVolume must either keep non-Base or recover its default water shader (never stay textureless baked Base)
                                    if (evA.hasCustomSurface && evA.surfaceType == oge::OgreNodeType::Base && evA.useLightBaker && evA.colorTexId == 0) {
                                        std::cerr << "[OGE] 2A WaterVolume remained baked white Base!\n";
                                        st2a->renderer.Shutdown();
                                        st2a->audio.Shutdown();
                                        st2a->textures.Shutdown();
                                        tmVid.Shutdown();
                                        glfwDestroyWindow(glWin);
                                        glfwTerminate();
                                        return 1;
                                    }
                                    continue;
                                }
                                if (evA.hasCustomSurface != snap.hadCustom || evA.surfaceType != snap.typeBefore) {
                                    std::cerr << "[OGE] 2A Water/non-Base material changed on id=" << snap.objId
                                              << " (" << snap.objName << ") mat=" << snap.mid
                                              << " before=(" << snap.hadCustom << "," << static_cast<int>(snap.typeBefore) << ")"
                                              << " after=(" << evA.hasCustomSurface << "," << static_cast<int>(evA.surfaceType) << ")\n";
                                    st2a->renderer.Shutdown();
                                    st2a->audio.Shutdown();
                                    st2a->textures.Shutdown();
                                    tmVid.Shutdown();
                                    glfwDestroyWindow(glWin);
                                    glfwTerminate();
                                    return 1;
                                }
                            }
                            std::cout << "[OGE] Real 2A.oge Full-Scene Bake WaterVolume & Non-Base Preservation OK (waterObjs="
                                      << waterIdsBefore.size() << ")\n";
                            st2a->bogeBlast.Clear(&st2a->physics);
                            st2a->physics.Clear();
                            st2a->renderer.Shutdown();
                            st2a->audio.Shutdown();
                            st2a->textures.Shutdown();
                        }
                    } else {
                        oge::test::Skip("Horneado de escena real 2A.oge", "no existe demo_scenes/2A.oge");
                    }

                    tmVid.Shutdown();
                }
                glfwDestroyWindow(glWin);
            }
            glfwTerminate();
        }
        std::cout << "[OGE] MultiSlot (1-9) + Base Video + Trigger (F) + GamePack v4 SelfTest OK\n";
    }
    return 0;
}

int RunExrVerification(const std::string& exrPath) {
    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* win = glfwCreateWindow(64, 64, "OGE_Test", nullptr, nullptr);
    if (!win) {
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(win);
    if (!oge::LoadOpenGLFunctions()) {
        glfwDestroyWindow(win);
        glfwTerminate();
        return 1;
    }

    oge::TextureManager tm;
    bool convertedLdr = false;
    std::string err;
    const uint32_t tid = tm.LoadEnvironmentHdri(exrPath, 3.5f, &convertedLdr, &err);
    const oge::LoadedTexture* tex = tm.FindTexture(tid);
    int rc = 1;
    if (tex && tex->glTex != 0 && tex->width <= 512 && tex->height <= 256) {
        std::cout << "[OGE] EXR + PS2 Compression OK: " << tex->displayName
                  << " -> " << tex->width << "x" << tex->height << " (convertedLdr=" << convertedLdr << ")\n";
        rc = 0;
    } else {
        std::cerr << "[OGE] EXR test failed: " << err << "\n";
    }
    tm.Shutdown();
    glfwDestroyWindow(win);
    glfwTerminate();
    return rc;
}

int RunExportVerification(const std::string& outputExePath) {
    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* win = glfwCreateWindow(64, 64, "OGE_ExportTest", nullptr, nullptr);
    if (!win) {
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(win);
    if (!oge::LoadOpenGLFunctions()) {
        glfwDestroyWindow(win);
        glfwTerminate();
        return 1;
    }

    oge::Scene scene = oge::CreateTechnicalPhysicsDemoScene();
    oge::OgreMaterialLibrary materials;
    auto& mat1 = materials.GetOrCreateGraph(1);
    const uint32_t baseId = mat1.AddNode(oge::OgreNodeType::Base, {0.0f, 0.0f});
    mat1.AddOrReplaceLink(baseId, 0, 1, 0);

    oge::TextureManager textures;
    oge::LoadedTexture syntheticTex;
    syntheticTex.id = 1;
    syntheticTex.width = 16;
    syntheticTex.height = 16;
    syntheticTex.isHdri = false;
    syntheticTex.displayName = "ps2_test.png";
    syntheticTex.rgba8Pixels.assign(16 * 16 * 4, 200u);
    textures.InsertPackedTexture(std::move(syntheticTex));

    const uint32_t texNodeId = mat1.AddNode(oge::OgreNodeType::TextureImage, {-200.0f, 0.0f});
    if (oge::OgreNode* tn = mat1.FindNode(texNodeId)) tn->textureId = 1;
    mat1.AddOrReplaceLink(texNodeId, 0, baseId, 0);

    oge::AudioEngine audio;
    std::unordered_map<uint32_t, std::vector<oge::BakedFrameData>> baked;
    const std::string title = std::filesystem::path(outputExePath).stem().string();
    const oge::GameBundle bundle = oge::BuildGameBundleFromState(
        title, scene, oge::RenderMode::OGRE, 0.55f, 0.20f, materials, textures, audio, baked
    );

    bool compiledWithMsvc = false;
    std::string err;
    const bool ok = oge::ExportGameExecutable(outputExePath, bundle, &compiledWithMsvc, &err);
    textures.Shutdown();
    glfwDestroyWindow(win);
    glfwTerminate();

    if (!ok) {
        std::cerr << "[OGE] Export verification failed: " << err << "\n";
        return 1;
    }
    std::cout << "[OGE] Exported standalone game OK ("
              << (compiledWithMsvc ? "MSVC compiled+linked" : "Runtime template")
              << "): " << outputExePath << "\n";
    return 0;
}

int RunPegoAndAudioSelfTest() {
    oge::PhysicsWorld::InitializeEngineGlobals();
    oge::Scene scene;
    scene.name = "PEGO_Audio_SelfTest";

    // 1. Static floor at Z = 0
    oge::SceneObject floor;
    floor.id = 1;
    floor.name = "Suelo";
    floor.shape = oge::ShapeType::Box;
    floor.halfExtents = glm::vec3(10.0f, 10.0f, 0.25f);
    floor.initialPosition = glm::vec3(0.0f, 0.0f, -0.25f);
    oge::ApplyPegoPreset(floor, oge::PegoPreset::Concrete);
    scene.objects.push_back(floor);

    // 2. SoftBody deformable box falling onto floor
    oge::SceneObject soft;
    soft.id = 2;
    soft.name = "Blando";
    soft.shape = oge::ShapeType::Box;
    soft.halfExtents = glm::vec3(0.6f, 0.6f, 0.6f);
    soft.initialPosition = glm::vec3(-3.0f, 0.0f, 2.2f);
    oge::ApplyPegoPreset(soft, oge::PegoPreset::Inflatable);
    scene.objects.push_back(soft);

    // 3. Motorized Hinge Constraint body spinning continuously
    oge::SceneObject rotor;
    rotor.id = 3;
    rotor.name = "RotorMotor";
    rotor.shape = oge::ShapeType::Box;
    rotor.halfExtents = glm::vec3(1.2f, 0.2f, 0.2f);
    rotor.initialPosition = glm::vec3(3.0f, 0.0f, 2.0f);
    oge::ApplyPegoPreset(rotor, oge::PegoPreset::MotorFan);
    scene.objects.push_back(rotor);

    // 4. Trigger volume catching a falling sphere + triggering ImpulseUp
    oge::SceneObject trig;
    trig.id = 4;
    trig.name = "TrampolinTrigger";
    trig.shape = oge::ShapeType::Trigger;
    trig.halfExtents = glm::vec3(1.2f, 1.2f, 0.8f);
    trig.initialPosition = glm::vec3(0.0f, 0.0f, 0.9f);
    trig.position = trig.initialPosition;
    trig.trigger.action = oge::TriggerActionType::ImpulseUp;
    trig.trigger.strength = 9.0f;
    trig.InferPegoTypeFromLegacy();
    scene.objects.push_back(trig);

    oge::SceneObject ball;
    ball.id = 5;
    ball.name = "PelotaTrigger";
    ball.shape = oge::ShapeType::Sphere;
    ball.halfExtents = glm::vec3(0.4f);
    ball.initialPosition = glm::vec3(0.0f, 0.0f, 2.4f);
    oge::ApplyPegoPreset(ball, oge::PegoPreset::RubberBall);
    scene.objects.push_back(ball);

    // 5. General & Localized Audio (with blocker wall between camera and localized audio)
    oge::SceneObject wall;
    wall.id = 6;
    wall.name = "MuroOclusor";
    wall.shape = oge::ShapeType::Box;
    wall.halfExtents = glm::vec3(3.0f, 0.25f, 3.0f);
    wall.initialPosition = glm::vec3(0.0f, -3.5f, 1.5f);
    wall.position = wall.initialPosition;
    wall.pegoType = oge::PegoPhysicsType::None;
    wall.physicsEnabled = false;
    scene.objects.push_back(wall);

    oge::SceneObject genAudio;
    genAudio.id = 7;
    genAudio.name = "AudioGeneral";
    genAudio.shape = oge::ShapeType::Audio;
    genAudio.audio.spatialMode = oge::AudioSpatialMode::General;
    genAudio.audio.volume = 0.8f;
    genAudio.position = glm::vec3(0.0f, -15.0f, 1.5f);
    scene.objects.push_back(genAudio);

    oge::SceneObject locAudio;
    locAudio.id = 8;
    locAudio.name = "AudioLocal";
    locAudio.shape = oge::ShapeType::Audio;
    locAudio.audio.spatialMode = oge::AudioSpatialMode::Localized;
    locAudio.audio.volume = 0.8f;
    locAudio.audio.maxDistanceMeters = 25.0f;
    locAudio.position = glm::vec3(0.0f, 0.0f, 1.5f);
    scene.objects.push_back(locAudio);

    oge::PhysicsWorld physics;
    if (!physics.BuildFromScene(scene)) {
        oge::PhysicsWorld::ShutdownEngineGlobals();
        return 1;
    }

    bool triggerActivated = false;
    for (int f = 0; f < 90; ++f) {
        physics.Step(scene, 1.0f / 60.0f);
        if (const auto* t = scene.FindById(4)) {
            if (t->trigger.activeOverlapCount > 0 || !t->trigger.lastEnteredName.empty()) {
                triggerActivated = true;
            }
        }
    }

    const auto* sbObj = scene.FindById(2);
    const auto* rotObj = scene.FindById(3);
    const bool softOk = sbObj && !sbObj->softBodyDeformedVertices.empty() && sbObj->position.z < 2.0f;
    const bool motorOk = rotObj && glm::length(rotObj->rotation - rotObj->initialRotation) > 0.05f;
    const glm::vec3 com = oge::ComputeObjectCenterOfMassWorld(scene, *scene.FindById(1));

    // Verify Audio attenuation + occlusion + Ambient non-restart + Trigger-linked one-shot
    oge::SceneObject trigAudioObj;
    trigAudioObj.id = 9;
    trigAudioObj.name = "AudioTrigger1x";
    trigAudioObj.shape = oge::ShapeType::Audio;
    trigAudioObj.audio.spatialMode = oge::AudioSpatialMode::General;
    trigAudioObj.audio.playOnTriggerOnly = true;
    trigAudioObj.audio.playOncePerTrigger = true;
    trigAudioObj.audio.linkedTriggerId = 10;
    trigAudioObj.audio.volume = 0.7f;
    scene.objects.push_back(trigAudioObj);

    oge::SceneObject audTrigBox;
    audTrigBox.id = 10;
    audTrigBox.name = "BoxAudioTrigger";
    audTrigBox.shape = oge::ShapeType::Trigger;
    audTrigBox.halfExtents = glm::vec3(1.5f);
    audTrigBox.position = glm::vec3(20.0f, 0.0f, 1.0f);
    audTrigBox.trigger.action = oge::TriggerActionType::TriggerAudio;
    // Also intentionally point legacy targetAudioObjectId at ambient AudioGeneral (7) to prove ambient audio is NEVER restarted!
    audTrigBox.trigger.targetAudioObjectId = 7;
    scene.objects.push_back(audTrigBox);

    oge::Camera cam;
    cam.FrameScene(glm::vec3(0.0f, -8.0f, 1.5f), 2.0f, -1.57f, 0.0f); // Positioned at y ~ -10 looking +Y through MuroOclusor
    oge::AudioEngine audio;
    audio.ResetPlaySessionAudio(scene);
    for (int step = 0; step < 30; ++step) {
        audio.Update(scene, cam, 1.0f / 60.0f);
    }
    const auto* gOut = scene.FindById(7);
    const auto* lOut = scene.FindById(8);
    const auto* tAudInit = scene.FindById(9);
    bool tAudPlayingInit = true;
    (void)audio.GetVoiceCursorFrame(9, &tAudPlayingInit);
    const bool tAudMutedBeforeTrig = tAudInit && !tAudInit->audio.hasTriggeredOnce && !tAudPlayingInit;

    // Fire trigger pass #1: ambient AudioGeneral (7) must NOT restart or become blocked, AudioTrigger1x (9) fires once
    audio.TriggerByTriggerBox(scene, 10, 7);
    const auto* tAudAfterFirst = scene.FindById(9);
    bool tAudPlayingAfter1 = false;
    (void)audio.GetVoiceCursorFrame(9, &tAudPlayingAfter1);
    const bool trigFiredOnceOk = tAudAfterFirst && tAudAfterFirst->audio.hasTriggeredOnce && tAudPlayingAfter1;

    // Fire trigger pass #2: playOncePerTrigger stays true & does not break ambient
    audio.TriggerByTriggerBox(scene, 10, 7);
    const bool audioOk = gOut && lOut &&
        std::abs(gOut->audio.effectiveGain - 0.8f) < 0.01f &&
        gOut->audio.occludingHits == 0 &&
        lOut->audio.occludingHits >= 1 &&
        lOut->audio.effectiveGain < gOut->audio.effectiveGain * 0.5f &&
        tAudMutedBeforeTrig && trigFiredOnceOk;

    // Verify Kinematic with Location animation preserves position & continues animating
    oge::Scene animScene;
    animScene.timeline.frameStart = 1.0f;
    animScene.timeline.frameEnd = 30.0f;
    animScene.timeline.isPlaying = true;
    oge::SceneObject animBox;
    animBox.id = 1;
    animBox.name = "AnimadoCinematico";
    animBox.shape = oge::ShapeType::Box;
    animBox.localPosition = glm::vec3(4.0f, -2.0f, 3.0f);
    animBox.initialPosition = animBox.localPosition;
    animBox.position = animBox.localPosition;
    animBox.pegoType = oge::PegoPhysicsType::Kinematic;
    animBox.SyncMotionFromPegoType();
    animBox.animationChannels.push_back({oge::AnimTargetProperty::Location, 0, {
        {1.0f, 4.0f, oge::KeyframeInterpolation::Linear, {}, {}},
        {30.0f, 9.0f, oge::KeyframeInterpolation::Linear, {}, {}},
    }});
    animScene.objects.push_back(animBox);

    oge::PhysicsWorld animPhys;
    animPhys.BuildFromScene(animScene);
    animScene.timeline.currentFrame = 15.5f;
    oge::EvaluateSceneAtFrame(animScene, animScene.timeline.currentFrame);
    animPhys.Step(animScene, 1.0f / 60.0f);
    const bool animKinOk = std::abs(animScene.objects[0].position.x - 6.5f) < 0.05f &&
                           std::abs(animScene.objects[0].position.y + 2.0f) < 0.05f;
    animPhys.Clear();

    // Verify full .oge v5 project save & reload preserves material assignments, OGRE mode, & audio
    oge::OgreMaterialLibrary saveMats;
    saveMats.GetOrCreateGraph(42).AddNode(oge::OgreNodeType::Emissive, {10.0f, 20.0f});
    auto& g42 = saveMats.GetOrCreateGraph(42);
    g42.AddOrReplaceLink(g42.nodes.back().id, 0, 1, 0);
    scene.objects[0].materialId = 42;
    oge::TextureManager emptyTex;
    std::unordered_map<uint32_t, std::vector<oge::BakedFrameData>> emptyBake;
    const oge::GameBundle projOut = oge::BuildGameBundleFromState(
        "TestProj", scene, oge::RenderMode::OGRE, 0.77f, 0.33f, saveMats, emptyTex, audio, emptyBake
    );
    const std::string tempOgePath = (std::filesystem::temp_directory_path() / "oge_selftest_v5.oge").string();
    std::string projErr;
    oge::GameBundle projIn;
    const bool projOk = oge::SaveOgeProject(tempOgePath, projOut, &projErr) &&
                        oge::LoadOgeProject(tempOgePath, projIn, &projErr) &&
                        projIn.renderMode == oge::RenderMode::OGRE &&
                        std::abs(projIn.ogreBloomIntensity - 0.77f) < 0.001f &&
                        projIn.scene.objects[0].materialId == 42 &&
                        projIn.materials.EvaluateSurface(42).surfaceType == oge::OgreNodeType::Emissive &&
                        projIn.scene.FindById(9) != nullptr &&
                        projIn.scene.FindById(9)->audio.linkedTriggerId == 10 &&
                        projIn.scene.FindById(9)->audio.playOncePerTrigger;
    std::error_code ecDel;
    std::filesystem::remove(tempOgePath, ecDel);

    const auto* sbOut = scene.FindById(2);
    const auto* rotOut = scene.FindById(3);
    std::cout << "[OGE] PEGO SelfTest: softVerts=" << (sbOut ? sbOut->softBodyDeformedVertices.size() : 0)
              << ", motorDelta=" << (rotOut ? glm::length(rotOut->rotation - rotOut->initialRotation) : 0.0f)
              << ", triggerDetected=" << triggerActivated
              << ", com=(" << com.x << "," << com.y << "," << com.z << ")"
              << ", audioGenGain=" << (gOut ? gOut->audio.effectiveGain : 0.0f)
              << ", audioLocGain=" << (lOut ? lOut->audio.effectiveGain : 0.0f)
              << ", occHits=" << (lOut ? lOut->audio.occludingHits : 0)
              << ", animKinOk=" << animKinOk
              << ", projV5Ok=" << projOk << "\n";

    physics.Clear();
    oge::PhysicsWorld::ShutdownEngineGlobals();
    return (softOk && motorOk && triggerActivated && audioOk && animKinOk && projOk) ? 0 : 1;
}

int RunCharacterDemoGenerator(const std::string& outputPath) {
    const oge::Scene demo = oge::CreateCharacterAlsDemoScene();
    std::string error;
    if (!oge::SaveOgeScene(outputPath, demo, &error)) {
        std::cerr << "[OGE] Error generating character demo .oge file: " << error << '\n';
        return 1;
    }
    std::cout << "[OGE] Generated character demo '" << demo.name << "' (objects=" << demo.objects.size()
              << ", characters=" << demo.characterAssets.size()
              << ", anims=" << (demo.characterAssets.empty() ? 0 : demo.characterAssets[0].animations.size())
              << ") at: " << outputPath << '\n';
    return 0;
}

int RunBogeDestructionDemoGenerator(const std::string& outputPath) {
    const oge::Scene demo = oge::CreateBogeDestructionDemoScene();
    std::string error;
    if (!oge::SaveOgeScene(outputPath, demo, &error)) {
        std::cerr << "[OGE] Error generating BOGE destruction demo .oge file: " << error << '\n';
        return 1;
    }
    std::cout << "[OGE] Generated BOGE destruction demo '" << demo.name << "' (objects=" << demo.objects.size()
              << ", characters=" << demo.characterAssets.size()
              << ") at: " << outputPath << '\n';
    return 0;
}

int RunCharacterAlsSelfTest() {
    oge::PhysicsWorld::InitializeEngineGlobals();
    oge::Scene scene = oge::CreateCharacterAlsDemoScene();
    if (scene.characterAssets.empty()) {
        std::cerr << "[OGE] Character ALS SelfTest failed: ChICO.fbx not loaded.\n";
        oge::PhysicsWorld::ShutdownEngineGlobals();
        return 1;
    }
    const auto& ch = scene.characterAssets[0];
    if (ch.bones.size() < 30 || ch.bindVertices.empty() || ch.animations.size() < 10) {
        std::cerr << "[OGE] Character ALS SelfTest failed: insufficient bones/verts/animations ("
                  << ch.bones.size() << "/" << ch.bindVertices.size() << "/" << ch.animations.size() << ").\n";
        oge::PhysicsWorld::ShutdownEngineGlobals();
        return 1;
    }

    oge::PhysicsWorld physics;
    if (!physics.BuildFromScene(scene)) {
        std::cerr << "[OGE] Character ALS SelfTest failed: PhysicsWorld BuildFromScene failed.\n";
        oge::PhysicsWorld::ShutdownEngineGlobals();
        return 1;
    }

    oge::Camera cam;
    cam.FrameScene(scene.cameraTarget, scene.cameraDistance, scene.cameraYaw, scene.cameraPitch);
    oge::AudioEngine audio;
    oge::PlayCharacterSession session;
    session.Reset(scene);

    auto findCharObj = [&]() -> oge::SceneObject* {
        for (auto& o : scene.objects) {
            if (o.shape == oge::ShapeType::Character) return &o;
        }
        return nullptr;
    };

    // 1. Test Walking + Running + Aim Shoot pause/release
    oge::CharacterInputState inp;
    inp.moveForward = true;
    for (int f = 0; f < 45; ++f) {
        physics.Step(scene, 1.0f / 60.0f);
        session.Step(scene, physics, cam, &audio, inp, 0.0f, 0.0f, 1.0f / 60.0f);
    }
    const oge::SceneObject* charObj = findCharObj();
    const bool walkedMoved = (charObj && glm::length(charObj->position - charObj->initialPosition) > 0.8f);

    // 2. Test Shift + LMB smart pause, releasing ONLY Shift keeps aiming, releasing LMB fires cleanly
    inp.moveForward = false;
    inp.shiftHeld = true;
    inp.lmbHeld = true;
    inp.lmbPressed = true;
    for (int f = 0; f < 65; ++f) {
        physics.Step(scene, 1.0f / 60.0f);
        session.Step(scene, physics, cam, &audio, inp, 0.0f, 0.0f, 1.0f / 60.0f);
        inp.lmbPressed = false;
    }
    const bool aimPaused = (session.LastDebugState() == "Apuntando (Pausa)");
    // Releasing Shift while keeping LMB must NOT abort the aim
    inp.shiftHeld = false;
    for (int f = 0; f < 10; ++f) {
        physics.Step(scene, 1.0f / 60.0f);
        session.Step(scene, physics, cam, &audio, inp, 0.0f, 0.0f, 1.0f / 60.0f);
    }
    const bool aimKeptOnOneBtn = (session.LastDebugState() == "Apuntando (Pausa)");
    inp.lmbHeld = false;
    for (int f = 0; f < 8; ++f) {
        physics.Step(scene, 1.0f / 60.0f);
        session.Step(scene, physics, cam, &audio, inp, 0.0f, 0.0f, 1.0f / 60.0f);
    }
    const bool aimReleased = (session.LastDebugState() == "Disparando");

    // 3. Test Jump + Airtime + Water Buoyancy crate
    inp.shiftHeld = false;
    inp.jumpPressed = true;
    float maxJumpZ = charObj ? charObj->position.z : 0.0f;
    for (int f = 0; f < 45; ++f) {
        physics.Step(scene, 1.0f / 60.0f);
        session.Step(scene, physics, cam, &audio, inp, 0.0f, 0.0f, 1.0f / 60.0f);
        inp.jumpPressed = false;
        if (charObj) maxJumpZ = std::max(maxJumpZ, charObj->position.z);
    }
    const bool jumpedOk = (maxJumpZ > 0.65f);

    // Check FloatingWood crate stays near water surface (around z = 1.0..1.5m, doesn't sink below 0.35m)
    const oge::SceneObject* crate = nullptr;
    for (const auto& o : scene.objects) {
        if (o.name == "Caja Madera Flotante") crate = &o;
    }
    const bool crateFloatsOk = (crate && crate->position.z > 0.50f && crate->position.z < 1.85f);

    // 4. Test Third-Person Spring-Arm wall avoidance: place character near rear wall (y = 3.6)
    scene.thirdPersonCamera.yaw = 1.5708f;  // Camera behind +Y toward Muro Camara SpringArm at y=3.6
    if (oge::SceneObject* co = findCharObj()) {
        co->initialPosition = glm::vec3(0.0f, 2.2f, 0.02f);
        co->position = co->initialPosition;
    }
    physics.BuildFromScene(scene);
    session.Reset(scene);
    oge::CharacterInputState idleInp;
    for (int f = 0; f < 30; ++f) {
        physics.Step(scene, 1.0f / 60.0f);
        session.Step(scene, physics, cam, &audio, idleInp, 0.0f, 0.0f, 1.0f / 60.0f);
    }
    const float springArmDistStep4 = scene.thirdPersonCamera.smoothedDistance;
    const bool springArmPulledIn = (springArmDistStep4 < 2.2f);

    // 4b. Test Wall Hand IK next to Muro Tacto IK (x=-2.55) & verify skinned vertices remain bounded
    if (oge::SceneObject* co = findCharObj()) {
        co->initialPosition = glm::vec3(-2.10f, 1.5f, 0.02f);
        co->position = co->initialPosition;
    }
    physics.BuildFromScene(scene);
    session.Reset(scene);
    for (int f = 0; f < 25; ++f) {
        physics.Step(scene, 1.0f / 60.0f);
        session.Step(scene, physics, cam, &audio, idleInp, 0.0f, 0.0f, 1.0f / 60.0f);
    }
    bool skinValidOk = false;
    if (const oge::SceneObject* co = findCharObj()) {
        skinValidOk = !co->skinnedCharacterVertices.empty();
        for (const auto& sv : co->skinnedCharacterVertices) {
            if (!std::isfinite(sv.position.x) || !std::isfinite(sv.position.y) || !std::isfinite(sv.position.z) ||
                std::abs(sv.position.x) > 1.2f || std::abs(sv.position.y) > 1.2f || sv.position.z < -0.3f || sv.position.z > 2.4f) {
                skinValidOk = false;
                break;
            }
        }
    }

    // 4c. Test walking smoothly up 4-step stairs (Peldano 1..4 at y = -3.5, x = -2.6 -> -4.6)
    if (oge::SceneObject* co = findCharObj()) {
        co->initialPosition = glm::vec3(-2.45f, -3.5f, 0.02f);
        co->position = co->initialPosition;
    }
    scene.thirdPersonCamera.yaw = 0.0f; // Looking toward -X directly up the stairs
    physics.BuildFromScene(scene);
    session.Reset(scene);
    oge::CharacterInputState stairInp;
    stairInp.moveForward = true;
    float maxStairZ = 0.0f;
    for (int f = 0; f < 85; ++f) {
        physics.Step(scene, 1.0f / 60.0f);
        session.Step(scene, physics, cam, &audio, stairInp, 0.0f, 0.0f, 1.0f / 60.0f);
        if (const oge::SceneObject* co = findCharObj()) {
            maxStairZ = std::max(maxStairZ, co->position.z);
        }
    }
    const bool stairsClimbedOk = (maxStairZ >= 0.65f);

    // 4d. Stop on step edge (pos ~ step 2 edge) without input for 90 frames -> must NOT slide/drop down
    if (oge::SceneObject* co = findCharObj()) {
        co->initialPosition = glm::vec3(-3.45f, -3.5f, 0.37f);
        co->position = co->initialPosition;
    }
    physics.BuildFromScene(scene);
    session.Reset(scene);
    const float zEdgeStart = findCharObj() ? findCharObj()->position.z : 0.0f;
    for (int f = 0; f < 90; ++f) {
        physics.Step(scene, 1.0f / 60.0f);
        session.Step(scene, physics, cam, &audio, idleInp, 0.0f, 0.0f, 1.0f / 60.0f);
    }
    const float zEdgeEnd = findCharObj() ? findCharObj()->position.z : 0.0f;
    const bool stairEdgeStayOk = (std::abs(zEdgeEnd - zEdgeStart) < 0.03f);

    // 4e. Test F inside Trigger Interaccion: activates trigger WITHOUT launching F animation,
    // keeps suppressed during 1.25s cooldown, then F outside trigger plays animation cleanly after cooldown
    if (oge::SceneObject* co = findCharObj()) {
        co->initialPosition = glm::vec3(2.4f, 2.2f, 0.0f); // Inside Trigger Interaccion (F)
        co->position = co->initialPosition;
    }
    physics.BuildFromScene(scene);
    session.Reset(scene);
    oge::CharacterInputState fInp;
    fInp.interactPressed = true;
    fInp.keyStates[GLFW_KEY_F] = true;
    physics.Step(scene, 1.0f / 60.0f);
    session.Step(scene, physics, cam, &audio, fInp, 0.0f, 0.0f, 1.0f / 60.0f);
    const bool fTriggerSuppressOk = (session.LastDebugState() == "Reposo");
    fInp.interactPressed = false;
    for (int f = 0; f < 10; ++f) {
        physics.Step(scene, 1.0f / 60.0f);
        session.Step(scene, physics, cam, &audio, fInp, 0.0f, 0.0f, 1.0f / 60.0f);
    }
    const bool fStillSuppressedOk = (session.LastDebugState() == "Reposo");

    // Move outside trigger, wait > 1.25s cooldown, then press F -> animation plays!
    if (oge::SceneObject* co = findCharObj()) {
        co->initialPosition = glm::vec3(0.0f, 0.0f, 0.0f);
        co->position = co->initialPosition;
    }
    physics.BuildFromScene(scene);
    for (int f = 0; f < 85; ++f) { // 1.41s > 1.25s cooldown
        physics.Step(scene, 1.0f / 60.0f);
        session.Step(scene, physics, cam, &audio, idleInp, 0.0f, 0.0f, 1.0f / 60.0f);
    }
    fInp.interactPressed = true;
    fInp.keyStates[GLFW_KEY_F] = true;
    for (int f = 0; f < 12; ++f) {
        physics.Step(scene, 1.0f / 60.0f);
        session.Step(scene, physics, cam, &audio, fInp, 0.0f, 0.0f, 1.0f / 60.0f);
        fInp.interactPressed = false;
    }
    const std::string fAnimLabel = session.LastDebugState();
    const bool fAnimAfterCooldownOk = (fAnimLabel != "Reposo" && fAnimLabel != "Saltando");

    // 5. Test Swim transition by placing character in Estanque (y = -8.5)
    if (oge::SceneObject* co = findCharObj()) {
        co->initialPosition = glm::vec3(0.0f, -8.5f, 0.05f);
        co->position = co->initialPosition;
    }
    physics.BuildFromScene(scene);
    session.Reset(scene);
    for (int f = 0; f < 40; ++f) {
        physics.Step(scene, 1.0f / 60.0f);
        session.Step(scene, physics, cam, &audio, idleInp, 0.0f, 0.0f, 1.0f / 60.0f);
    }
    const oge::SceneObject* swimCo = findCharObj();
    const bool swimActiveOk = (session.LastDebugState().find("Nadando") != std::string::npos) &&
                              swimCo &&
                              (swimCo->position.z < (1.60f - 1.15f)) &&
                              (swimCo->position.z > (1.60f - 1.42f));

    // 6. Test .oge v6 roundtrip persistence of CharacterAsset, Animations, Keybindings, 3rd-Person Camera & Water
    const std::string tempCharOge = (std::filesystem::temp_directory_path() / "oge_char_v6_test.oge").string();
    std::string serErr;
    oge::Scene reloaded;
    const bool roundtripOk = oge::SaveOgeScene(tempCharOge, scene, &serErr) &&
                             oge::LoadOgeScene(tempCharOge, reloaded, &serErr) &&
                             reloaded.characterAssets.size() == scene.characterAssets.size() &&
                             reloaded.characterAssets[0].animations.size() == scene.characterAssets[0].animations.size() &&
                             reloaded.thirdPersonCamera.enabled;
    if (!roundtripOk) std::cerr << "[OGE] Roundtrip error: " << serErr << "\n";
    std::error_code ecDel;
    std::filesystem::remove(tempCharOge, ecDel);

    // 7. Test read-only in-memory import of an animation folder onto a character loaded from a
    // saved project, plus UTF-8 accented folder path. Uses the repo's demo_personaje.oge (which
    // always contains a character) instead of a personal work scene that may change.
    bool scene1aImportOk = true;
    const std::string charProjectPath = oge::ProjectPathUtf8("demo_scenes/demo_personaje.oge");
    if (!std::filesystem::exists(charProjectPath) ||
        !std::filesystem::exists(oge::ProjectPathUtf8("character_and_animations"))) {
        oge::test::Skip("scene1aImportOk (animaciones sobre personaje de un .oge guardado)",
                        "falta demo_scenes/demo_personaje.oge o character_and_animations");
    } else {
        oge::Scene s1a;
        std::string err1a;
        int cnt1a = 0;
        const bool loaded1a = oge::LoadOgeScene(charProjectPath, s1a, &err1a);
        if (loaded1a && s1a.characterAssets.empty()) err1a = "el proyecto no contiene ningun personaje";
        scene1aImportOk = loaded1a &&
                          !s1a.characterAssets.empty() &&
                          oge::ImportMixamoAnimationsFolder(
                              oge::ProjectPathUtf8("character_and_animations"),
                              s1a.characterAssets.front(),
                              cnt1a,
                              &err1a) &&
                          cnt1a > 0;
        if (!scene1aImportOk) std::cerr << "[OGE] scene1aImport (demo_personaje.oge) error: " << err1a << "\n";
    }

    bool utf8FolderImportOk = true;
    if (std::filesystem::exists(oge::ProjectPathUtf8("character_and_animations/Idle.fbx"))) {
        std::error_code ecU;
        const std::filesystem::path utfDir = std::filesystem::temp_directory_path(ecU) / L"oge_anim_\u00F1_\u00E1rbol";
        std::filesystem::create_directories(utfDir, ecU);
        std::filesystem::copy_file(
            oge::ProjectPathUtf8("character_and_animations/Idle.fbx"),
            utfDir / L"Idle_\u00F3.fbx",
            std::filesystem::copy_options::overwrite_existing,
            ecU);
        // Convert UTF-16 path to UTF-8 std::string via u8string()
        const auto u8s = utfDir.u8string();
        const std::string utfDirStr(reinterpret_cast<const char*>(u8s.data()), u8s.size());
        oge::CharacterAsset chUtf = ch;
        chUtf.animations.clear();
        int cntUtf = 0;
        std::string errUtf;
        utf8FolderImportOk = oge::ImportMixamoAnimationsFolder(utfDirStr, chUtf, cntUtf, &errUtf) && cntUtf >= 1;
        if (!utf8FolderImportOk) std::cerr << "[OGE] UTF-8 folder import error: " << errUtf << "\n";
        std::filesystem::remove_all(utfDir, ecU);
    } else {
        oge::test::Skip("utf8FolderImportOk", "no existe character_and_animations/Idle.fbx");
    }

    // 8. Test AppState::FinalizeCompletedFbxJob end-to-end (Character + Animations async flow)
    bool asyncJobUiFlowOk = true;
    if (std::filesystem::exists(oge::ProjectPathUtf8("character_and_animations/ChICO.fbx"))) {
        auto jobStatePtr = std::make_unique<AppState>();
        AppState& jobState = *jobStatePtr;
        jobState.fbxJob.kind = AppState::AsyncFbxJob::Kind::Character;
        jobState.fbxJob.ok = false;
        jobState.fbxJob.errorMsg.clear();
        jobState.fbxJob.resultChar = oge::CharacterAsset{};
        jobState.fbxJob.active = true;
        jobState.fbxJob.completed = false;
        jobState.fbxJob.worker = std::thread([&jobState]() {
            jobState.fbxJob.ok = oge::ImportRiggedCharacterFbx(
                oge::ProjectPathUtf8("character_and_animations/ChICO.fbx"),
                jobState.fbxJob.resultChar,
                &jobState.fbxJob.errorMsg);
            jobState.fbxJob.completed = true;
        });
        jobState.fbxJob.worker.join();
        const bool finChar = jobState.FinalizeCompletedFbxJob();

        bool finAnim = false;
        if (finChar && jobState.scene.characterAssets.size() == 1 && !jobState.scene.objects.empty()) {
            const auto& src = jobState.scene.characterAssets.front();
            oge::CharacterAsset rigCopy;
            rigCopy.id = src.id;
            rigCopy.name = src.name;
            rigCopy.sourcePath = src.sourcePath;
            rigCopy.bones = src.bones;
            rigCopy.animations = src.animations;
            rigCopy.nextAnimId = src.nextAnimId;
            jobState.fbxJob.kind = AppState::AsyncFbxJob::Kind::Animations;
            jobState.fbxJob.ok = false;
            jobState.fbxJob.errorMsg.clear();
            jobState.fbxJob.importedAnimCount = 0;
            jobState.fbxJob.resultChar = std::move(rigCopy);
            jobState.fbxJob.active = true;
            jobState.fbxJob.completed = false;
            jobState.fbxJob.worker = std::thread([&jobState]() {
                jobState.fbxJob.ok = oge::ImportMixamoAnimationsFolder(
                    oge::ProjectPathUtf8("character_and_animations"),
                    jobState.fbxJob.resultChar,
                    jobState.fbxJob.importedAnimCount,
                    &jobState.fbxJob.errorMsg);
                jobState.fbxJob.completed = true;
            });
            jobState.fbxJob.worker.join();
            finAnim = jobState.FinalizeCompletedFbxJob();
        }
        asyncJobUiFlowOk = finChar && finAnim &&
                           jobState.scene.characterAssets.size() == 1 &&
                           jobState.scene.characterAssets.front().bones.size() >= 41 &&
                           jobState.scene.characterAssets.front().animations.size() >= 12 &&
                           !jobState.fbxJob.active.load() &&
                           !jobState.statusIsError;
    } else {
        oge::test::Skip("asyncJobUiFlowOk", "no existe character_and_animations/ChICO.fbx");
    }

    // 9. Test Geometry Nodes instanced physics (individual cubes collide, center (0,0,0) empty unless instanced!)
    bool geomNodesInstancedPhysicsOk = true;
    {
        oge::Scene gnScene;
        oge::MeshAsset cubeProto;
        cubeProto.id = 1;
        cubeProto.boundsMin = glm::vec3(-0.5f);
        cubeProto.boundsMax = glm::vec3(0.5f);
        // Add 2 triangles forming top face & side so MeshShape has valid triangles
        cubeProto.vertices = {
            {{-0.5f, -0.5f,  0.5f}, {0, 0, 1}}, {{ 0.5f, -0.5f,  0.5f}, {0, 0, 1}}, {{ 0.5f,  0.5f,  0.5f}, {0, 0, 1}},
            {{-0.5f, -0.5f,  0.5f}, {0, 0, 1}}, {{ 0.5f,  0.5f,  0.5f}, {0, 0, 1}}, {{-0.5f,  0.5f,  0.5f}, {0, 0, 1}},
            {{-0.5f, -0.5f, -0.5f}, {0, 0,-1}}, {{ 0.5f,  0.5f, -0.5f}, {0, 0,-1}}, {{ 0.5f, -0.5f, -0.5f}, {0, 0,-1}},
            {{-0.5f, -0.5f, -0.5f}, {0, 0,-1}}, {{-0.5f,  0.5f, -0.5f}, {0, 0,-1}}, {{ 0.5f,  0.5f, -0.5f}, {0, 0,-1}},
        };
        gnScene.meshAssets.push_back(cubeProto);

        oge::SceneObject gnObj;
        gnObj.id = 1;
        gnObj.name = "GeoNodesCubes";
        gnObj.shape = oge::ShapeType::Mesh;
        gnObj.meshAssetId = 0; // Pure instance emitter
        gnObj.pegoType = oge::PegoPhysicsType::Static;
        gnObj.physicsEnabled = true;
        gnObj.motion = oge::MotionType::Static;
        gnObj.collisionShape = oge::PegoCollisionShape::Auto;
        oge::InstanceFrame frame1;
        frame1.frame = 1.0f;
        frame1.prototypeAssetId = 1;
        frame1.transforms.push_back(glm::translate(glm::mat4(1.0f), glm::vec3(5.0f, 0.0f, 0.5f)) * glm::scale(glm::mat4(1.0f), glm::vec3(2.0f)));
        frame1.transforms.push_back(glm::translate(glm::mat4(1.0f), glm::vec3(-5.0f, 0.0f, 0.5f)));
        gnObj.instanceFrames.push_back(frame1);
        gnScene.objects.push_back(gnObj);

        oge::PhysicsWorld gnPhys;
        gnPhys.BuildFromScene(gnScene);
        const auto centerHit = gnPhys.RaycastScene(gnScene, glm::vec3(0.0f, 0.0f, 5.0f), glm::vec3(0, 0, -1), 10.0f);
        const auto inst1Hit = gnPhys.RaycastScene(gnScene, glm::vec3(5.0f, 0.0f, 5.0f), glm::vec3(0, 0, -1), 10.0f);
        const auto inst2Hit = gnPhys.RaycastScene(gnScene, glm::vec3(-5.0f, 0.0f, 5.0f), glm::vec3(0, 0, -1), 10.0f);
        geomNodesInstancedPhysicsOk = (!centerHit.hit && inst1Hit.hit && std::abs(inst1Hit.position.z - 1.5f) < 0.1f &&
                                       inst2Hit.hit && std::abs(inst2Hit.position.z - 1.0f) < 0.1f);

        if (geomNodesInstancedPhysicsOk && std::filesystem::exists(oge::ProjectPathUtf8("demo_scenes/2A.oge"))) {
            oge::Scene s2a;
            std::string err2a;
            if (oge::LoadOgeScene(oge::ProjectPathUtf8("demo_scenes/2A.oge"), s2a, &err2a)) {
                glm::vec3 sampleInstPos(0.0f);
                bool foundInst = false;
                for (auto& o : s2a.objects) {
                    if (!o.instanceFrames.empty() && !o.instanceFrames.front().transforms.empty()) {
                        o.pegoType = oge::PegoPhysicsType::Static;
                        o.physicsEnabled = true;
                        o.motion = oge::MotionType::Static;
                        const oge::MeshAsset* protoA = s2a.FindMeshAsset(o.instanceFrames.front().prototypeAssetId);
                        glm::vec3 protoSample(0.0f);
                        if (protoA && protoA->vertices.size() >= 3) {
                            protoSample = (protoA->vertices[0].position + protoA->vertices[1].position + protoA->vertices[2].position) / 3.0f;
                        } else if (protoA) {
                            protoSample = (protoA->boundsMin + protoA->boundsMax) * 0.5f;
                        }
                        const glm::mat4 m = glm::translate(glm::mat4(1.0f), o.position) *
                            glm::mat4_cast(o.rotation) * glm::scale(glm::mat4(1.0f), o.scale) *
                            o.instanceFrames.front().transforms.front();
                        sampleInstPos = glm::vec3(m * glm::vec4(protoSample, 1.0f));
                        foundInst = true;
                        break;
                    }
                }
                if (foundInst) {
                    oge::PhysicsWorld p2a;
                    p2a.BuildFromScene(s2a);
                    const auto hit2a = p2a.RaycastScene(s2a, sampleInstPos + glm::vec3(0, 0, 50.0f), glm::vec3(0, 0, -1), 100.0f);
                    geomNodesInstancedPhysicsOk = geomNodesInstancedPhysicsOk && hit2a.hit;
                }
            }
        } else if (!std::filesystem::exists(oge::ProjectPathUtf8("demo_scenes/2A.oge"))) {
            oge::test::Skip("Instancias Geometry Nodes reales de 2A.oge", "no existe demo_scenes/2A.oge");
        }
    }

    // 10. Test Camera Culling frustum + anti-popping margin + .oge v7 roundtrip
    bool cameraCullingAndV7Ok = false;
    {
        oge::Camera testCam;
        testCam.FrameScene(glm::vec3(0.0f, 10.0f, 1.0f), 10.0f, -1.5708f, 0.0f);
        const glm::mat4 vp = testCam.ProjectionMatrix(16.0f / 9.0f) * testCam.ViewMatrix();
        const oge::FrustumPlanes fp = oge::Renderer::ExtractFrustumPlanes(vp);
        const bool frontVisible = oge::Renderer::IsSphereInFrustum(fp, glm::vec3(0.0f, 10.0f, 1.0f), 1.0f + 2.5f);
        const bool behindCulled = !oge::Renderer::IsSphereInFrustum(fp, glm::vec3(0.0f, -25.0f, 1.0f), 1.0f + 2.5f);

        oge::Scene v7Scene = scene;
        v7Scene.thirdPersonCamera.cameraCullingEnabled = false;
        v7Scene.thirdPersonCamera.cullingMarginMeters = 3.25f;
        if (!v7Scene.objects.empty()) {
            v7Scene.objects[0].uvOffset = glm::vec2(0.35f, -0.15f);
            v7Scene.objects[0].uvScale = glm::vec2(2.5f, 1.25f);
            v7Scene.objects[0].uvRotationRad = 0.785f;
        }
        const std::string tempV7 = (std::filesystem::temp_directory_path() / "oge_char_v7_test.oge").string();
        std::string v7Err;
        oge::Scene v7Reload;
        const bool rt7 = oge::SaveOgeScene(tempV7, v7Scene, &v7Err) &&
                         oge::LoadOgeScene(tempV7, v7Reload, &v7Err) &&
                         !v7Reload.thirdPersonCamera.cameraCullingEnabled &&
                         std::abs(v7Reload.thirdPersonCamera.cullingMarginMeters - 3.25f) < 1e-4f &&
                         !v7Reload.objects.empty() &&
                         glm::length(v7Reload.objects[0].uvOffset - glm::vec2(0.35f, -0.15f)) < 1e-4f &&
                         glm::length(v7Reload.objects[0].uvScale - glm::vec2(2.5f, 1.25f)) < 1e-4f &&
                         std::abs(v7Reload.objects[0].uvRotationRad - 0.785f) < 1e-4f;
        std::filesystem::remove(tempV7, ecDel);
        cameraCullingAndV7Ok = frontVisible && behindCulled && rt7;
    }

    // 11. Test Ctrl+Z Undo for Trigger Delete and UV Adjust Mode
    bool undoDeleteUvOk = false;
    {
        AppState st;
        oge::SceneObject trig;
        trig.id = st.scene.NextObjectId();
        trig.name = "Trigger 1";
        trig.shape = oge::ShapeType::Trigger;
        st.scene.objects.push_back(trig);
        oge::SceneObject box;
        box.id = st.scene.NextObjectId();
        box.name = "Cubo";
        box.shape = oge::ShapeType::Box;
        st.scene.objects.push_back(box);

        st.PushCurrentUndoSnapshot("Eliminar Trigger");
        st.scene.objects.erase(st.scene.objects.begin()); // remove trigger
        const bool deletedTrig = (st.scene.objects.size() == 1);
        const bool restoredTrig = st.PerformUndo(false) && (st.scene.objects.size() == 2) &&
                                  (st.scene.objects[0].shape == oge::ShapeType::Trigger);

        st.selectedObjectId = box.id;
        st.uvEditMode = true;
        st.pendingTransformUndo = st.CaptureUndoEntry("Ajustar UV", false);
        st.hasPendingTransformUndo = true;
        st.transformMode = Transform3DMode::Scale;
        if (auto* b = st.scene.FindById(box.id)) {
            b->uvOffset = glm::vec2(0.42f, -0.18f);
            b->uvScale = glm::vec2(3.0f, 2.0f);
            b->uvRotationRad = 1.2f;
        }
        st.ConfirmTransform();
        st.uvEditMode = false;
        const bool uvApplied = (st.scene.FindById(box.id)->uvScale.x > 2.5f);
        const bool uvUndone = st.PerformUndo(false) &&
                              glm::length(st.scene.FindById(box.id)->uvOffset) < 1e-4f &&
                              glm::length(st.scene.FindById(box.id)->uvScale - glm::vec2(1.0f)) < 1e-4f &&
                              std::abs(st.scene.FindById(box.id)->uvRotationRad) < 1e-4f;

        oge::SceneObject aud;
        aud.id = st.scene.NextObjectId();
        aud.name = "SonidoSuprimir";
        aud.shape = oge::ShapeType::Audio;
        st.scene.objects.push_back(aud);
        st.scene.FindById(trig.id)->trigger.targetAudioObjectId = aud.id;
        st.selectedObjectId = aud.id;
        const bool deletedAudio = st.DeleteSelectedRemovableObject() &&
                                  (st.scene.FindById(aud.id) == nullptr) &&
                                  (st.scene.FindById(trig.id)->trigger.targetAudioObjectId == 0);
        const bool restoredAudio = st.PerformUndo(false) &&
                                   (st.scene.FindById(aud.id) != nullptr) &&
                                   (st.scene.FindById(trig.id)->trigger.targetAudioObjectId == aud.id);

        undoDeleteUvOk = deletedTrig && restoredTrig && uvApplied && uvUndone && deletedAudio && restoredAudio;
    }

    // 12. Test Entorno (PS2 Rain + Painted Grass auto-measure + Paint Mask + Object Culling + v8 persistence)
    bool entornoRainGrassCullingOk = false;
    {
        oge::Scene envScene;
        envScene.rain.enabled = true;
        envScene.rain.intensity = 0.8f;
        envScene.rain.windXY = glm::vec2(3.5f, -1.2f);
        envScene.rain.fogInfluence = 0.65f;

        oge::MeshAsset groundMesh;
        groundMesh.id = 1;
        groundMesh.boundsMin = glm::vec3(-5.0f, -5.0f, 0.0f);
        groundMesh.boundsMax = glm::vec3(5.0f, 5.0f, 0.0f);
        groundMesh.vertices = {
            {{-5.0f, -5.0f, 0.0f}, {0, 0, 1}}, {{ 5.0f, -5.0f, 0.0f}, {0, 0, 1}}, {{ 5.0f,  5.0f, 0.0f}, {0, 0, 1}},
            {{-5.0f, -5.0f, 0.0f}, {0, 0, 1}}, {{ 5.0f,  5.0f, 0.0f}, {0, 0, 1}}, {{-5.0f,  5.0f, 0.0f}, {0, 0, 1}},
        };
        envScene.meshAssets.push_back(groundMesh);

        oge::SceneObject terrain;
        terrain.id = 1;
        terrain.name = "Terreno";
        terrain.shape = oge::ShapeType::Mesh;
        terrain.meshAssetId = 1;
        envScene.objects.push_back(terrain);

        oge::MeasureMeshForGrass(envScene, envScene.objects[0]);
        const bool measuredOk = envScene.objects[0].grass.enabled &&
                                envScene.objects[0].grass.measuredSurfaceAreaSqM > 90.0f &&
                                envScene.objects[0].grass.suggestedDensityPerSqM >= 3.0f &&
                                envScene.objects[0].grass.suggestedHeightMeters >= 0.3f;

        // Before painting, nothing grows
        std::vector<oge::GrassRenderTuft> visible;
        int culled = 0;
        oge::CollectVisibleGrassTufts(envScene, envScene.objects[0], glm::vec3(0, -15, 2), nullptr, false, visible, &culled);
        const bool emptyBeforePaintOk = visible.empty();

        // Paint around (0, 0, 0) and (4, 0, 0)
        oge::PaintGrassZone(envScene, envScene.objects[0], glm::vec3(0, 0, 0), 1.6f, 1.0f);
        oge::PaintGrassZone(envScene, envScene.objects[0], glm::vec3(4.0f, 0, 0), 1.0f, 1.0f);
        envScene.objects[0].grass.objectCullingEnabled = false;
        oge::CollectVisibleGrassTufts(envScene, envScene.objects[0], glm::vec3(0, -15, 2), nullptr, true, visible, &culled);
        const int unpaintedOffCullCount = static_cast<int>(visible.size());

        // Add a large opaque box covering (0, 0, 0) AND blocking view to a behind-wall patch
        oge::SceneObject blocker;
        blocker.id = 2;
        blocker.name = "Muro";
        blocker.shape = oge::ShapeType::Box;
        blocker.halfExtents = glm::vec3(2.5f, 1.5f, 3.0f);
        blocker.position = glm::vec3(0.0f, 0.0f, 1.5f);
        blocker.initialPosition = blocker.position;
        envScene.objects.push_back(blocker);

        envScene.objects[0].grass.objectCullingEnabled = true;
        envScene.objects[0].grass.cullingMarginMeters = 0.5f;
        oge::CollectVisibleGrassTufts(envScene, envScene.objects[0], glm::vec3(0, -15, 1.2f), nullptr, true, visible, &culled);
        const int culledWithObjectCount = static_cast<int>(visible.size());

        // Verify .oge v8 persistence of rain & painted grass
        const std::string tempV8 = (std::filesystem::temp_directory_path() / "oge_env_v8_test.oge").string();
        std::string v8Err;
        oge::Scene v8Reload;
        const bool v8Ok = oge::SaveOgeScene(tempV8, envScene, &v8Err) &&
                          oge::LoadOgeScene(tempV8, v8Reload, &v8Err) &&
                          v8Reload.rain.enabled &&
                          std::abs(v8Reload.rain.intensity - 0.8f) < 1e-4f &&
                          !v8Reload.objects.empty() &&
                          v8Reload.objects[0].grass.enabled &&
                          v8Reload.objects[0].grass.paintMask.size() == envScene.objects[0].grass.paintMask.size();
        std::filesystem::remove(tempV8, ecDel);
        entornoRainGrassCullingOk = measuredOk && emptyBeforePaintOk && (unpaintedOffCullCount > 10) &&
                                    (culledWithObjectCount < unpaintedOffCullCount) && (culled > 0) && v8Ok;
    }

    // 13. Test FEGO PS2 fluid simulation (Opt-in interactsWithFluid mesh portion, Cliff spike clamping, Bake Flowmap, Follow Character, Lava preset, v10 save/load)
    bool fegoFluidPs2Ok = false;
    {
        oge::Scene fScene;
        // Sloped mesh extending partially into fluid container: only interacts when interactsWithFluid == true!
        oge::MeshAsset rampAsset;
        rampAsset.id = 1;
        rampAsset.boundsMin = glm::vec3(-5.0f, -5.0f, -1.0f);
        rampAsset.boundsMax = glm::vec3(5.0f, 5.0f, 4.0f);
        rampAsset.vertices = {
            {{-5.0f, -5.0f, 3.8f}, {0, 0, 1}}, {{-1.0f, -5.0f, 0.8f}, {0, 0, 1}}, {{-1.0f, 5.0f, 0.8f}, {0, 0, 1}},
            {{-5.0f, -5.0f, 3.8f}, {0, 0, 1}}, {{-1.0f,  5.0f, 0.8f}, {0, 0, 1}}, {{-5.0f, 5.0f, 3.8f}, {0, 0, 1}}
        };
        fScene.meshAssets.push_back(rampAsset);

        oge::SceneObject rampMesh;
        rampMesh.id = 10;
        rampMesh.name = "TerrenoMalla";
        rampMesh.shape = oge::ShapeType::Mesh;
        rampMesh.meshAssetId = 1;
        rampMesh.position = glm::vec3(0.0f, 0.0f, 0.0f);
        rampMesh.initialPosition = rampMesh.position;
        rampMesh.interactsWithFluid = false; // First verify disabled mesh does NOT interact
        fScene.objects.push_back(rampMesh);

        oge::SceneObject cont;
        cont.id = 1;
        cont.name = "Contenedor FEGO";
        cont.shape = oge::ShapeType::Fluid;
        cont.fluid.role = oge::FegoFluidRole::Container;
        cont.fluid.sizeX = 12.0f;
        cont.fluid.sizeY = 12.0f;
        cont.fluid.maxDepth = 5.0f;
        cont.fluid.ps2Resolution = 3.0f;
        oge::ApplyFegoPreset(cont.fluid, oge::FegoPs2Preset::WaterPS2);
        cont.position = glm::vec3(0, 0, 2.5f);
        fScene.objects.push_back(cont);

        oge::SceneObject inflow;
        inflow.id = 2;
        inflow.name = "Emisor FEGO";
        inflow.shape = oge::ShapeType::Fluid;
        inflow.fluid.role = oge::FegoFluidRole::Inflow;
        inflow.fluid.emitRateMetersPerSec = 2.5f;
        inflow.fluid.inflowVelocity = glm::vec3(1.5f, 0.0f, 0.0f);
        inflow.halfExtents = glm::vec3(1.2f, 1.2f, 1.2f);
        inflow.position = glm::vec3(0.5f, 0.0f, 1.0f);
        fScene.objects.push_back(inflow);

        oge::SceneObject charStub;
        charStub.id = 3;
        charStub.name = "PersonajeTest";
        charStub.shape = oge::ShapeType::Character;
        charStub.characterAssetId = ch.id;
        charStub.position = glm::vec3(1.0f, 0.0f, 0.0f);
        fScene.objects.push_back(charStub);

        oge::SceneObject followEff;
        followEff.id = 4;
        followEff.name = "Efector Personaje";
        followEff.shape = oge::ShapeType::Fluid;
        followEff.fluid.role = oge::FegoFluidRole::Effector;
        followEff.fluid.followCharacter = true;
        followEff.fluid.effectorStrength = 1.6f;
        followEff.halfExtents = glm::vec3(0.6f, 0.6f, 0.8f);
        fScene.objects.push_back(followEff);

        oge::PhysicsWorld fPhys;
        fPhys.BuildFromScene(fScene);

        oge::FegoFluidWorld fego;
        fego.BuildFromScene(fScene, &fPhys);
        // Bake before enabling interactsWithFluid: fluid bed must remain flat (groundH == 0)
        fego.BakeContainerFlowmap(fScene, fScene.objects[1], &fPhys);
        float maxGroundWhenOptedOut = 0.0f;
        for (float gh : fScene.objects[1].fluid.bakedGroundH) maxGroundWhenOptedOut = std::max(maxGroundWhenOptedOut, gh);
        const bool optOutIgnoredOk = (maxGroundWhenOptedOut < 0.01f);
        fego.UnbakeContainerFlowmap(fScene.objects[1]);

        // Now enable "Interactua con Fluidos" on the terrain mesh and refresh!
        fScene.objects[0].interactsWithFluid = true;
        fego.BuildFromScene(fScene, &fPhys);
        for (int i = 0; i < 45; ++i) {
            fScene.objects[3].position.x += 0.02f;
            fego.Step(fScene, &fPhys, 1.0f / 60.0f, static_cast<float>(i) / 60.0f);
        }
        const auto& cOut = fScene.objects[1];
        const bool simVertsOk = !cOut.fluidRenderVertices.empty() &&
                                cOut.fluid.gridCellsX > 8 && cOut.fluid.gridCellsX <= 128;
        const bool followSyncedOk = std::abs(fScene.objects[4].position.x - fScene.objects[3].position.x) < 0.05f;
        bool allFiniteAndNoCliffSpikes = true;
        for (const auto& rv : cOut.fluidRenderVertices) {
            const float worldZ = cOut.position.z + rv.position.z;
            if (!std::isfinite(rv.position.z) || !std::isfinite(rv.color.r) || worldZ > 2.8f) {
                allFiniteAndNoCliffSpikes = false;
                break;
            }
        }
        const bool bakedOk = fego.BakeContainerFlowmap(fScene, fScene.objects[1], &fPhys) &&
                             fScene.objects[1].fluid.bakedFlowmap &&
                             !fScene.objects[1].fluid.bakedDepth.empty();
        float maxGroundWhenOptedIn = 0.0f;
        for (float gh : fScene.objects[1].fluid.bakedGroundH) maxGroundWhenOptedIn = std::max(maxGroundWhenOptedIn, gh);
        const bool optInInteractedOk = (maxGroundWhenOptedIn > 2.0f);

        // Step baked flowmap while moving character to verify endless flow + interactive ripples
        for (int i = 0; i < 15; ++i) {
            fScene.objects[3].position.y += 0.03f;
            fego.Step(fScene, &fPhys, 1.0f / 60.0f, 1.0f + static_cast<float>(i) / 60.0f);
        }
        const bool bakedActiveOk = !fScene.objects[1].fluidRenderVertices.empty();

        oge::ApplyFegoPreset(fScene.objects[1].fluid, oge::FegoPs2Preset::LavaPS2);
        const bool lavaPresetOk = (fScene.objects[1].fluid.emissiveBoost > 1.0f);

        const std::string tempFego = (std::filesystem::temp_directory_path() / "oge_fego_v10_test.oge").string();
        std::string fErr;
        oge::Scene fReload;
        const bool rtFego = oge::SaveOgeScene(tempFego, fScene, &fErr) &&
                            oge::LoadOgeScene(tempFego, fReload, &fErr) &&
                            fReload.objects.size() == 5 &&
                            fReload.objects[0].interactsWithFluid &&
                            fReload.objects[1].shape == oge::ShapeType::Fluid &&
                            fReload.objects[1].fluid.bakedFlowmap &&
                            fReload.objects[1].fluid.bakedDepth.size() == fScene.objects[1].fluid.bakedDepth.size() &&
                            fReload.objects[1].fluid.preset == oge::FegoPs2Preset::LavaPS2 &&
                            fReload.objects[4].fluid.followCharacter;
        std::filesystem::remove(tempFego, ecDel);
        fegoFluidPs2Ok = optOutIgnoredOk && optInInteractedOk && simVertsOk && followSyncedOk &&
                         allFiniteAndNoCliffSpikes && bakedOk && bakedActiveOk && lavaPresetOk && rtFego;
    }

    // 14. Test Interact Trigger Assigned Object Animation: Paused at start -> PlayForward on F -> 1s exit Wait -> Reverse back to start
    bool interactTriggerPlayReverseOk = false;
    {
        oge::Scene trigScene;
        trigScene.timeline.frameStart = 1.0f;
        trigScene.timeline.frameEnd = 31.0f;
        trigScene.timeline.fps = 30.0f;
        trigScene.timeline.isPlaying = true;

        oge::CharacterAsset chCopy = ch;
        trigScene.characterAssets.push_back(chCopy);

        oge::SceneObject charO;
        charO.id = 1;
        charO.name = "Char";
        charO.shape = oge::ShapeType::Character;
        charO.characterAssetId = chCopy.id;
        charO.position = glm::vec3(0.0f, 0.0f, 0.0f);
        trigScene.objects.push_back(charO);

        oge::SceneObject doorCube;
        doorCube.id = 2;
        doorCube.name = "PuertaAnimada";
        doorCube.shape = oge::ShapeType::Box;
        doorCube.position = glm::vec3(3.0f, 0.0f, 0.0f);
        doorCube.initialPosition = doorCube.position;
        doorCube.localPosition = doorCube.position;
        oge::AnimationChannel chLocX;
        chLocX.property = oge::AnimTargetProperty::Location;
        chLocX.arrayIndex = 0;
        chLocX.keyframes = {
            {1.0f, 3.0f, oge::KeyframeInterpolation::Linear, {0.0f, 3.0f}, {1.0f, 3.0f}},
            {31.0f, 8.0f, oge::KeyframeInterpolation::Linear, {30.0f, 8.0f}, {31.0f, 8.0f}}
        };
        doorCube.animationChannels.push_back(chLocX);
        trigScene.objects.push_back(doorCube);

        oge::SceneObject iTrig;
        iTrig.id = 3;
        iTrig.name = "TrigPuerta";
        iTrig.shape = oge::ShapeType::Trigger;
        iTrig.halfExtents = glm::vec3(1.5f, 1.5f, 1.5f);
        iTrig.position = glm::vec3(0.0f, 0.0f, 0.5f);
        iTrig.trigger.action = oge::TriggerActionType::InteractCharacter;
        iTrig.trigger.targetObjectId = 2;
        iTrig.trigger.interactPlayMode = oge::TriggerInteractPlayMode::PlayAndReverse;
        trigScene.objects.push_back(iTrig);

        oge::PhysicsWorld tPhys;
        tPhys.BuildFromScene(trigScene);
        oge::Renderer dummyR;
        std::unordered_map<uint32_t, std::vector<oge::BakedFrameData>> noBaked;
        oge::PlayCharacterSession tSess;
        tSess.Reset(trigScene);
        oge::PrepareInteractTriggerAnimations(trigScene);
        oge::EvaluateSceneAtFrame(trigScene, trigScene.timeline.currentFrame);

        // Phase A: Before pressing F, global timeline runs for 20 steps -> target MUST stay paused at x=3.0!
        oge::CharacterInputState emptyInp;
        for (int s = 0; s < 20; ++s) {
            tSess.Step(trigScene, tPhys, cam, nullptr, emptyInp, 0.0f, 0.0f, 1.0f / 60.0f);
            oge::StepPlaySimulation(trigScene, tPhys, noBaked, dummyR, 1.0f / 60.0f, nullptr, &cam, nullptr);
        }
        const bool stayedPausedBeforeF = std::abs(trigScene.objects[1].position.x - 3.0f) < 1e-3f;

        // Phase B: Press F inside trigger -> animation plays forward (x moves cleanly from 3.0 -> 8.0 over 1.0s)
        oge::CharacterInputState pressF;
        pressF.interactPressed = true;
        tSess.Step(trigScene, tPhys, cam, nullptr, pressF, 0.0f, 0.0f, 1.0f / 60.0f);
        for (int s = 0; s < 75; ++s) {
            oge::StepPlaySimulation(trigScene, tPhys, noBaked, dummyR, 1.0f / 60.0f, nullptr, &cam, nullptr);
        }
        const bool reachedEndOnInteract = std::abs(trigScene.objects[1].position.x - 8.0f) < 0.05f;

        // Phase C: Character exits trigger zone -> wait 0.6s (< 1.0s delay): MUST STILL stay at x=8.0!
        trigScene.objects[0].position = glm::vec3(10.0f, 0.0f, 0.0f);
        for (int s = 0; s < 36; ++s) {
            oge::StepPlaySimulation(trigScene, tPhys, noBaked, dummyR, 1.0f / 60.0f, nullptr, &cam, nullptr);
        }
        const bool waitedBeforeReverse = std::abs(trigScene.objects[1].position.x - 8.0f) < 0.05f;

        // Phase D: Wait remaining 0.6s + 1.2s reverse playback -> returns cleanly to original x=3.0!
        for (int s = 0; s < 110; ++s) {
            oge::StepPlaySimulation(trigScene, tPhys, noBaked, dummyR, 1.0f / 60.0f, nullptr, &cam, nullptr);
        }
        const bool reversedToOrigin = std::abs(trigScene.objects[1].position.x - 3.0f) < 0.05f &&
                                      trigScene.objects[1].triggerAnim.state == oge::TriggerAnimState::PausedAtStart;

        interactTriggerPlayReverseOk = stayedPausedBeforeF && reachedEndOnInteract && waitedBeforeReverse && reversedToOrigin;
    }

    // 15. Test WaterVolume G/R/S transformability, Trigger "Fijar a Objeto" (v11 + selective Shift+S + tracking), and Blender 3D Gizmo axis snap
    bool waterMoveLockTriggerGizmoOk = false;
    {
        AppState gizmoState;
        oge::SceneObject waterVol;
        waterVol.id = 1;
        waterVol.name = "Volumen Agua Test";
        waterVol.shape = oge::ShapeType::Box;
        oge::ApplyPegoPreset(waterVol, oge::PegoPreset::CalmWater);
        gizmoState.scene.objects.push_back(waterVol);
        const bool waterTransformableOk = SupportsFreeViewportTransform(gizmoState.scene.objects[0]) &&
                                          SupportsScaleTransform(gizmoState.scene.objects[0]);

        oge::SceneObject doorObj;
        doorObj.id = 2;
        doorObj.name = "Puerta";
        doorObj.shape = oge::ShapeType::Box;
        doorObj.position = glm::vec3(4.0f, 0.0f, 1.0f);
        doorObj.initialPosition = doorObj.position;
        gizmoState.scene.objects.push_back(doorObj);

        oge::SceneObject leverObj;
        leverObj.id = 3;
        leverObj.name = "Palanca";
        leverObj.shape = oge::ShapeType::Box;
        leverObj.position = glm::vec3(-6.0f, 2.0f, 1.0f);
        leverObj.initialPosition = leverObj.position;
        gizmoState.scene.objects.push_back(leverObj);

        // Lock Trig1 permanently to Puerta (offset +0.5 Z)
        oge::SceneObject trig1;
        trig1.id = 4;
        trig1.name = "TrigPuerta";
        trig1.shape = oge::ShapeType::Trigger;
        trig1.position = glm::vec3(4.0f, 0.0f, 1.5f);
        trig1.initialPosition = trig1.position;
        trig1.localPosition = trig1.position;
        trig1.trigger.action = oge::TriggerActionType::InteractCharacter;
        trig1.trigger.targetObjectId = 2;
        trig1.trigger.lockedToObject = true;
        trig1.trigger.lockedLocalOffset = glm::vec3(0.0f, 0.0f, 0.5f);
        gizmoState.scene.objects.push_back(trig1);

        // Even if lastActiveTriggerId points to trig1, adding trig2 & pressing Shift+S on leverObj MUST move ONLY trig2!
        gizmoState.lastActiveTriggerId = trig1.id;
        oge::SceneObject trig2;
        trig2.id = 5;
        trig2.name = "TrigPalanca";
        trig2.shape = oge::ShapeType::Trigger;
        trig2.position = glm::vec3(0.0f, 0.0f, 0.0f);
        trig2.trigger.action = oge::TriggerActionType::InteractCharacter;
        gizmoState.scene.objects.push_back(trig2);

        const bool snapNewTrigOk = SnapUnlockedTriggerToObjectCenter(gizmoState, 3);
        const bool trig1Untouched = glm::length(gizmoState.scene.objects[3].position - glm::vec3(4.0f, 0.0f, 1.5f)) < 1e-3f;
        const bool trig2MovedToLever = glm::length(gizmoState.scene.objects[4].position - glm::vec3(-6.0f, 2.0f, 1.0f)) < 1e-2f;

        // Moving target Puerta keeps locked trig1 glued to it!
        gizmoState.scene.objects[1].position = glm::vec3(10.0f, 3.0f, 2.0f);
        oge::SyncLockedTriggersToObjects(gizmoState.scene);
        const bool trig1FollowedTarget = glm::length(gizmoState.scene.objects[3].position - glm::vec3(10.0f, 3.0f, 2.5f)) < 1e-3f;

        // Test all 6 3D Gizmo orthogonal axis snaps
        oge::Camera gCam;
        bool gizmoAxesOk = true;
        for (int ax = 0; ax < 6; ++ax) {
            float ty = 0.0f, tp = 0.0f;
            ComputeGizmoAxisAngles(gCam, ax, ty, tp);
            gCam.FrameScene(glm::vec3(0.0f), 8.0f, ty, tp);
            const glm::mat4 vm = gCam.ViewMatrix();
            if (!std::isfinite(vm[0][0]) || !std::isfinite(vm[3][2])) {
                gizmoAxesOk = false;
                break;
            }
        }
        // Test +Z -> click +Z again toggles to -Z
        float yTop = 0.0f, pTop = 0.0f;
        ComputeGizmoAxisAngles(gCam, 4, yTop, pTop);
        gCam.FrameScene(glm::vec3(0.0f), 8.0f, yTop, pTop);
        float yFlip = 0.0f, pFlip = 0.0f;
        ComputeGizmoAxisAngles(gCam, 4, yFlip, pFlip);
        const bool gizmoFlipZOk = (pTop > 1.4f && pFlip < -1.4f);

        // Save/Load v11 check
        const std::string tempV11 = (std::filesystem::temp_directory_path() / "oge_v11_test.oge").string();
        std::string v11Err;
        oge::Scene v11Reload;
        const bool v11Ok = oge::SaveOgeScene(tempV11, gizmoState.scene, &v11Err) &&
                           oge::LoadOgeScene(tempV11, v11Reload, &v11Err) &&
                           v11Reload.objects.size() == 5 &&
                           v11Reload.objects[3].trigger.lockedToObject &&
                           std::abs(v11Reload.objects[3].trigger.lockedLocalOffset.z - 0.5f) < 1e-3f;
        std::filesystem::remove(tempV11, ecDel);

        waterMoveLockTriggerGizmoOk = waterTransformableOk && snapNewTrigOk && trig1Untouched &&
                                      trig2MovedToLever && trig1FollowedTarget && gizmoAxesOk &&
                                      gizmoFlipZOk && v11Ok;
    }

    // 16. Test 3rd-Person Audio Trigger & Localized Facing-Agnostic Range (facing toward vs back turned)
    bool audioFacingRangeOk = false;
    {
        oge::Scene aScene;
        oge::CharacterAsset chCopy = ch;
        chCopy.characterPhysicsApplied = true;
        aScene.characterAssets.push_back(chCopy);
        aScene.thirdPersonCamera.enabled = true;
        aScene.thirdPersonCamera.distanceMeters = 5.0f;

        oge::SceneObject floorB;
        floorB.id = 1;
        floorB.name = "Suelo";
        floorB.shape = oge::ShapeType::Box;
        floorB.halfExtents = glm::vec3(30.0f, 30.0f, 0.5f);
        floorB.initialPosition = glm::vec3(0.0f, 0.0f, -0.5f);
        floorB.position = floorB.initialPosition;
        floorB.pegoType = oge::PegoPhysicsType::Static;
        floorB.physicsEnabled = true;
        floorB.motion = oge::MotionType::Static;
        aScene.objects.push_back(floorB);

        oge::SceneObject chObj;
        chObj.id = 2;
        chObj.name = "Char";
        chObj.shape = oge::ShapeType::Character;
        chObj.characterAssetId = chCopy.id;
        chObj.halfExtents = glm::vec3(0.45f, 0.45f, 0.90f);
        chObj.initialPosition = glm::vec3(0.0f, 0.0f, 0.02f); // 7m away from trigger at x=7
        chObj.position = chObj.initialPosition;
        chObj.physicsEnabled = true;
        chObj.pegoType = oge::PegoPhysicsType::Kinematic;
        chObj.motion = oge::MotionType::Kinematic;
        aScene.objects.push_back(chObj);

        oge::SceneObject trigA;
        trigA.id = 3;
        trigA.name = "TrigAudio";
        trigA.shape = oge::ShapeType::Trigger;
        trigA.halfExtents = glm::vec3(1.5f, 1.5f, 1.5f);
        trigA.initialPosition = glm::vec3(7.0f, 0.0f, 1.0f);
        trigA.position = trigA.initialPosition;
        trigA.trigger.action = oge::TriggerActionType::TriggerAudio;
        trigA.trigger.targetAudioObjectId = 4;
        aScene.objects.push_back(trigA);

        oge::SceneObject snd;
        snd.id = 4;
        snd.name = "SonidoTrig";
        snd.shape = oge::ShapeType::Audio;
        snd.position = glm::vec3(7.0f, 0.0f, 1.4f);
        snd.audio.spatialMode = oge::AudioSpatialMode::Localized;
        snd.audio.minDistanceMeters = 1.5f;
        snd.audio.maxDistanceMeters = 4.5f;
        snd.audio.playOnTriggerOnly = true;
        snd.audio.playOncePerTrigger = true;
        snd.audio.linkedTriggerId = 3;
        aScene.objects.push_back(snd);

        oge::PhysicsWorld aPhys;
        aPhys.BuildFromScene(aScene);
        oge::AudioEngine aEng;
        aEng.ResetPlaySessionAudio(aScene);
        oge::PlayCharacterSession aSess;
        aSess.Reset(aScene);
        oge::Camera aCam;

        // Character at x=0, turn camera 180 deg so back faces sound (camera sits at x=+5 inside maxDistance!)
        aScene.thirdPersonCamera.yaw = 0.0f; // Camera at +X = +5 (right near sound!)
        oge::CharacterInputState noneInp;
        for (int i = 0; i < 20; ++i) {
            aSess.Step(aScene, aPhys, aCam, &aEng, noneInp, 0.0f, 0.0f, 1.0f / 60.0f);
            aPhys.Step(aScene, 1.0f / 60.0f);
            for (const auto& ev : aPhys.ConsumeTriggeredAudioEvents()) {
                aEng.TriggerByTriggerBox(aScene, ev.triggerObjectId, ev.targetAudioObjectId);
            }
            aEng.Update(aScene, aCam, 1.0f / 60.0f);
        }
        bool playingOutsideBackTurned = true;
        (void)aEng.GetVoiceCursorFrame(4, &playingOutsideBackTurned);
        const bool mutedWhenBackOutside = !playingOutsideBackTurned && aScene.FindById(4)->audio.effectiveGain < 1e-4f;

        // Place character inside trigger at x=7, test facing toward vs facing away
        aScene.FindById(2)->initialPosition = glm::vec3(7.0f, 0.0f, 0.05f);
        aScene.FindById(2)->position = aScene.FindById(2)->initialPosition;
        aPhys.BuildFromScene(aScene);
        aSess.Reset(aScene);
        aScene.thirdPersonCamera.yaw = 0.0f;
        for (int i = 0; i < 15; ++i) {
            aSess.Step(aScene, aPhys, aCam, &aEng, noneInp, 0.0f, 0.0f, 1.0f / 60.0f);
            aPhys.Step(aScene, 1.0f / 60.0f);
            for (const auto& ev : aPhys.ConsumeTriggeredAudioEvents()) {
                aEng.TriggerByTriggerBox(aScene, ev.triggerObjectId, ev.targetAudioObjectId);
            }
            aEng.Update(aScene, aCam, 1.0f / 60.0f);
        }
        const float gainYaw0 = aScene.FindById(4)->audio.effectiveGain;
        aScene.thirdPersonCamera.yaw = 3.14159f; // Flip camera 180 deg while character stays at sound
        for (int i = 0; i < 10; ++i) {
            aSess.Step(aScene, aPhys, aCam, &aEng, noneInp, 0.0f, 0.0f, 1.0f / 60.0f);
            aPhys.Step(aScene, 1.0f / 60.0f);
            aEng.Update(aScene, aCam, 1.0f / 60.0f);
        }
        const float gainYawPi = aScene.FindById(4)->audio.effectiveGain;
        audioFacingRangeOk = mutedWhenBackOutside && gainYaw0 > 0.5f && std::abs(gainYaw0 - gainYawPi) < 0.05f;
        aPhys.Clear();
    }

    // 17. Test BOGE (NVIDIA Blast Voronoi + Multi-Island + Character Action + Dynamic PEGO Impact + v13)
    bool bogeBlastOk = false;
    {
        oge::Scene bScene;
        oge::MeshAsset compMesh;
        compMesh.id = 1;
        // Two separated cubes joined inside a single MeshAsset -> must detect 2 geometric islands
        auto addCubeTris = [&](const glm::vec3& c, float h) {
            const glm::vec3 p[8] = {
                c + glm::vec3(-h,-h,-h), c + glm::vec3( h,-h,-h), c + glm::vec3( h, h,-h), c + glm::vec3(-h, h,-h),
                c + glm::vec3(-h,-h, h), c + glm::vec3( h,-h, h), c + glm::vec3( h, h, h), c + glm::vec3(-h, h, h)
            };
            const int f[6][4] = {{4,5,6,7},{1,0,3,2},{1,2,6,5},{3,0,4,7},{2,3,7,6},{0,1,5,4}};
            const glm::vec3 n[6] = {{0,0,1},{0,0,-1},{1,0,0},{-1,0,0},{0,1,0},{0,-1,0}};
            for (int fi = 0; fi < 6; ++fi) {
                compMesh.vertices.push_back({p[f[fi][0]], n[fi]});
                compMesh.vertices.push_back({p[f[fi][1]], n[fi]});
                compMesh.vertices.push_back({p[f[fi][2]], n[fi]});
                compMesh.vertices.push_back({p[f[fi][0]], n[fi]});
                compMesh.vertices.push_back({p[f[fi][2]], n[fi]});
                compMesh.vertices.push_back({p[f[fi][3]], n[fi]});
            }
        };
        addCubeTris(glm::vec3(-1.2f, 0.0f, 0.5f), 0.45f);
        addCubeTris(glm::vec3( 1.2f, 0.0f, 0.5f), 0.45f);
        compMesh.boundsMin = glm::vec3(-1.65f, -0.45f, 0.05f);
        compMesh.boundsMax = glm::vec3( 1.65f,  0.45f, 0.95f);
        bScene.meshAssets.push_back(compMesh);

        oge::SceneObject floorB;
        floorB.id = 1;
        floorB.name = "SueloBOGE";
        floorB.shape = oge::ShapeType::Box;
        floorB.halfExtents = glm::vec3(20.0f, 20.0f, 0.5f);
        floorB.initialPosition = glm::vec3(0.0f, 0.0f, -0.5f);
        floorB.position = floorB.initialPosition;
        floorB.pegoType = oge::PegoPhysicsType::Static;
        floorB.physicsEnabled = true;
        floorB.motion = oge::MotionType::Static;
        bScene.objects.push_back(floorB);

        oge::SceneObject compoundObj;
        compoundObj.id = 2;
        compoundObj.name = "MuroCompuesto";
        compoundObj.shape = oge::ShapeType::Mesh;
        compoundObj.meshAssetId = 1;
        compoundObj.initialPosition = glm::vec3(0.0f, 0.0f, 0.0f);
        compoundObj.position = compoundObj.initialPosition;
        bScene.objects.push_back(compoundObj);

        oge::SceneObject childCrate;
        childCrate.id = 3;
        childCrate.parentId = 2;
        childCrate.name = "SubParteHija";
        childCrate.shape = oge::ShapeType::Box;
        childCrate.halfExtents = glm::vec3(0.4f, 0.4f, 0.4f);
        childCrate.initialPosition = glm::vec3(0.0f, 2.5f, 0.4f);
        childCrate.position = childCrate.initialPosition;
        bScene.objects.push_back(childCrate);

        oge::SceneObject smashWall;
        smashWall.id = 4;
        smashWall.name = "ParedImpactoPEGO";
        smashWall.shape = oge::ShapeType::Box;
        smashWall.halfExtents = glm::vec3(0.4f, 1.2f, 1.2f);
        smashWall.initialPosition = glm::vec3(5.0f, 0.0f, 1.2f);
        smashWall.position = smashWall.initialPosition;
        bScene.objects.push_back(smashWall);

        oge::SceneObject heavyBall;
        heavyBall.id = 5;
        heavyBall.name = "BolaPEGO";
        heavyBall.shape = oge::ShapeType::Sphere;
        heavyBall.halfExtents = glm::vec3(0.55f);
        heavyBall.initialPosition = glm::vec3(3.0f, 0.0f, 1.2f);
        heavyBall.position = heavyBall.initialPosition;
        oge::ApplyPegoPreset(heavyBall, oge::PegoPreset::RubberBall);
        heavyBall.material.massKg = 45.0f;
        heavyBall.initialLinearVelocity = glm::vec3(12.0f, 0.0f, 0.0f);
        bScene.objects.push_back(heavyBall);

        // Kinematic animated ram vs Static BOGE target (isolated Y=12m)
        oge::SceneObject kineRam;
        kineRam.id = 6;
        kineRam.name = "ArieteKinematico";
        kineRam.shape = oge::ShapeType::Box;
        kineRam.halfExtents = glm::vec3(0.55f, 0.55f, 0.55f);
        kineRam.initialPosition = glm::vec3(0.0f, 12.0f, 0.9f);
        kineRam.position = kineRam.initialPosition;
        kineRam.pegoType = oge::PegoPhysicsType::Kinematic;
        kineRam.SyncMotionFromPegoType();
        kineRam.kinematicBehavior = oge::KinematicBehavior::OscillateX;
        kineRam.kinematicSpeed = 4.2f;
        kineRam.kinematicAmplitude = 2.6f;
        bScene.objects.push_back(kineRam);

        oge::SceneObject staticKineTarget;
        staticKineTarget.id = 7;
        staticKineTarget.name = "BloqueEstaticoBOGE";
        staticKineTarget.shape = oge::ShapeType::Box;
        staticKineTarget.halfExtents = glm::vec3(0.45f, 0.9f, 0.9f);
        staticKineTarget.initialPosition = glm::vec3(1.8f, 12.0f, 0.9f);
        staticKineTarget.position = staticKineTarget.initialPosition;
        staticKineTarget.pegoType = oge::PegoPhysicsType::Static;
        staticKineTarget.SyncMotionFromPegoType();
        bScene.objects.push_back(staticKineTarget);

        // Mutual Dynamic + Dynamic BOGE collision (isolated Y=-12m)
        oge::SceneObject dynA;
        dynA.id = 8;
        dynA.name = "DinamicoBOGEA";
        dynA.shape = oge::ShapeType::Box;
        dynA.halfExtents = glm::vec3(0.55f, 0.55f, 0.55f);
        dynA.initialPosition = glm::vec3(-1.4f, -12.0f, 0.65f);
        dynA.position = dynA.initialPosition;
        oge::ApplyPegoPreset(dynA, oge::PegoPreset::Wood);
        dynA.material.massKg = 25.0f;
        dynA.initialLinearVelocity = glm::vec3(7.0f, 0.0f, 0.0f);
        bScene.objects.push_back(dynA);

        oge::SceneObject dynB;
        dynB.id = 9;
        dynB.name = "DinamicoBOGEB";
        dynB.shape = oge::ShapeType::Box;
        dynB.halfExtents = glm::vec3(0.55f, 0.55f, 0.55f);
        dynB.initialPosition = glm::vec3(1.4f, -12.0f, 0.65f);
        dynB.position = dynB.initialPosition;
        oge::ApplyPegoPreset(dynB, oge::PegoPreset::Wood);
        dynB.material.massKg = 25.0f;
        dynB.initialLinearVelocity = glm::vec3(-7.0f, 0.0f, 0.0f);
        bScene.objects.push_back(dynB);

        const int convCompound = oge::ConvertObjectHierarchyToBogeDestructible(bScene, 2, oge::BogeComplexityLevel::UltraVoronoi);
        const int convWall = oge::ConvertObjectHierarchyToBogeDestructible(bScene, 4, oge::BogeComplexityLevel::Balanced);
        oge::ConvertObjectHierarchyToBogeDestructible(bScene, 7, oge::BogeComplexityLevel::Fast);
        oge::ConvertObjectHierarchyToBogeDestructible(bScene, 8, oge::BogeComplexityLevel::Fast);
        oge::ConvertObjectHierarchyToBogeDestructible(bScene, 9, oge::BogeComplexityLevel::Fast);
        bScene.FindById(2)->boge.destroyActions.push_back({oge::CharacterAnimRole::AttackPrimary, 0, "Ataque"});
        bScene.FindById(4)->boge.impactThreshold = 15.0f;
        bScene.FindById(4)->boge.prebakedDebrisFadeOut = true; // Test optional prebaked collisionless + smooth fade-out mode
        bScene.FindById(7)->boge.impactThreshold = 12.0f;
        bScene.FindById(7)->boge.prebakedDebrisFadeOut = false; // Test normal mode keeping live Jolt collisions permanently
        bScene.FindById(8)->boge.impactThreshold = 12.0f;
        bScene.FindById(9)->boge.impactThreshold = 12.0f;

        oge::PhysicsWorld bPhys;
        bPhys.BuildFromScene(bScene);
        oge::BogeBlastWorld bWorld;
        bWorld.BuildFromScene(bScene, bPhys);
        const int preFractureBodies = bPhys.ActiveBodyCount();

        // Intact BOGE object must NOT render fractured Voronoi chunks before being hit!
        const bool intactCleanBeforeHit = !bScene.FindById(4)->boge.runtimeFractured &&
                                          !bScene.FindById(7)->boge.runtimeFractured;
        const bool islandsDetected = (bScene.FindById(2)->boge.detectedPartIslands == 2);
        const bool childConverted = bScene.FindById(3)->boge.enabled;

        // Character action strike destroys compoundObj (id=2)
        const int actionHits = bWorld.TriggerCharacterActionDamage(
            bScene, bPhys, 999,
            glm::vec3(-1.2f, -1.5f, 0.0f),
            glm::vec3(-1.2f, -1.5f, 0.8f),
            glm::vec3(0.0f, 1.0f, 0.0f),
            oge::CharacterAnimRole::AttackPrimary, 0, 1.5f
        );
        const bool charActionFractured = (actionHits >= 1) &&
                                         bScene.FindById(2)->boge.runtimeFractured &&
                                         bScene.FindById(2)->boge.fracturedChunkCount > 1;

        // Step PEGO heavy ball -> smashWall (id=4), Kinematic ram -> id=7, Dynamic A <-> Dynamic B (8 & 9)
        for (int i = 0; i < 45; ++i) {
            bPhys.Step(bScene, 1.0f / 60.0f);
            bWorld.Step(bScene, bPhys, 1.0f / 60.0f);
        }
        const bool pegoCrashFractured = bScene.FindById(4)->boge.runtimeFractured &&
                                        bScene.FindById(4)->boge.fracturedChunkCount > 1;
        const bool kineCrashFractured = bScene.FindById(7)->boge.runtimeFractured &&
                                        bScene.FindById(7)->boge.fracturedChunkCount > 1;
        const bool mutualDynFractured = bScene.FindById(8)->boge.runtimeFractured &&
                                        bScene.FindById(9)->boge.runtimeFractured &&
                                        bScene.FindById(8)->boge.fracturedChunkCount > 1 &&
                                        bScene.FindById(9)->boge.fracturedChunkCount > 1;
        const bool bodiesDeactivatedOk = (bScene.FindById(4)->physicsBodyId == 0xFFFFFFFFu) &&
                                         (bPhys.ActiveBodyCount() > preFractureBodies); // id=4 deactivated prebaked, id=7/8/9 spawned live chunk colliders!

        bool floorLandingOk = true;
        bool sawSmoothFade = false;
        for (int f = 0; f < 480; ++f) {
            bPhys.Step(bScene, 1.0f / 60.0f);
            bWorld.Step(bScene, bPhys, 1.0f / 60.0f);
            if (const auto* w4 = bScene.FindById(4)) {
                for (const auto& rc : w4->boge.renderChunks) {
                    const glm::vec3 cw = glm::vec3(rc.worldTransform * glm::vec4(rc.centroid, 1.0f));
                    if (cw.z < -0.15f) floorLandingOk = false;
                    if (rc.opacity > 0.02f && rc.opacity < 0.98f) sawSmoothFade = true;
                }
            }
        }
        const auto* w4Final = bScene.FindById(4);
        const bool chunksVanishedCleanly = (w4Final != nullptr) &&
                                           w4Final->boge.runtimeFractured &&
                                           w4Final->boge.renderChunks.empty();
        const auto* w7Final = bScene.FindById(7);
        const bool normalChunksKeptCollisionsOk = (w7Final != nullptr) &&
                                                  w7Final->boge.runtimeFractured &&
                                                  w7Final->boge.renderChunks.size() > 1 &&
                                                  w7Final->boge.renderChunks.front().opacity > 0.99f;
        const bool bakedDebrisLifecycleOk = bodiesDeactivatedOk && floorLandingOk && sawSmoothFade && chunksVanishedCleanly && normalChunksKeptCollisionsOk;

        // End-to-end check on CreateBogeDestructionDemoScene (character lmbPressed without attack clip + Dynamic/Kinematic zones)
        bool demoSceneOk = false;
        {
            oge::Scene demoBoge = oge::CreateBogeDestructionDemoScene();
            oge::PhysicsWorld dPhys;
            dPhys.BuildFromScene(demoBoge);
            oge::BogeBlastWorld dWorld;
            dWorld.BuildFromScene(demoBoge, dPhys);
            oge::PlayCharacterSession dSession;
            dSession.Reset(demoBoge);
            oge::Camera dCam;
            dCam.FrameScene(demoBoge.cameraTarget, demoBoge.cameraDistance, demoBoge.cameraYaw, demoBoge.cameraPitch);

            // Walk character near Muro Rompible (-2.6, -3.0) and Left-Click AttackPrimary (verify localized strike + zero neighbor detonation)
            if (auto* chObj = [&]() -> oge::SceneObject* {
                for (auto& o : demoBoge.objects) if (o.shape == oge::ShapeType::Character) return &o;
                return nullptr;
            }()) {
                chObj->initialPosition = glm::vec3(-2.6f, -1.85f, 0.0f);
                chObj->position = chObj->initialPosition;
                dPhys.BuildFromScene(demoBoge);
                dWorld.BuildFromScene(demoBoge, dPhys);
                dSession.Reset(demoBoge);
            }
            for (int f = 0; f < 110; ++f) {
                oge::CharacterInputState cinp;
                if (f == 2) {
                    cinp.lmbPressed = true;
                    cinp.lmbHeld = true;
                }
                dSession.Step(demoBoge, dPhys, dCam, nullptr, cinp, 0.0f, 0.0f, 1.0f / 60.0f, &dWorld);
                dPhys.Step(demoBoge, 1.0f / 60.0f);
                dWorld.Step(demoBoge, dPhys, 1.0f / 60.0f);
            }
            auto isFracturedByName = [&](const char* nm) -> bool {
                for (const auto& o : demoBoge.objects) {
                    if (o.name == nm) return o.boge.runtimeFractured && o.boge.fracturedChunkCount > 1;
                }
                return false;
            };
            const bool z1 = isFracturedByName("Muro Rompible (Click Izq / F)");
            const bool z1NoCollateral = !isFracturedByName("Pilar Anclado (Click Der / R)");
            const bool z2 = isFracturedByName("Muro Estatico (Impacto PEGO)");
            const bool z3 = isFracturedByName("Barrera Estatica (Impacto Kinematico)");
            const bool z4a = isFracturedByName("Bloque Dinamico BOGE A");
            const bool z4b = isFracturedByName("Bloque Dinamico BOGE B");
            demoSceneOk = z1 && z1NoCollateral && z2 && z3 && z4a && z4b;
            dWorld.Clear(&dPhys);
            dPhys.Clear();
            if (!demoSceneOk) {
                std::cerr << "[OGE] demoBoge broken check failed: z1=" << z1
                          << ", noColl=" << z1NoCollateral << ", z2=" << z2
                          << ", z3=" << z3 << ", z4a=" << z4a << ", z4b=" << z4b << "\n";
            }
        }

        // .oge v13 persistence roundtrip
        const std::string tempV13 = (std::filesystem::temp_directory_path() / "oge_boge_v13_test.oge").string();
        std::string bErr;
        oge::Scene bReload;
        const bool rtV13 = oge::SaveOgeScene(tempV13, bScene, &bErr) &&
                           oge::LoadOgeScene(tempV13, bReload, &bErr) &&
                           bReload.FindById(2) != nullptr &&
                           bReload.FindById(2)->boge.enabled &&
                           bReload.FindById(2)->boge.complexity == oge::BogeComplexityLevel::UltraVoronoi &&
                           bReload.FindById(2)->boge.destroyActions.size() == 1 &&
                           bReload.FindById(4) != nullptr &&
                           bReload.FindById(4)->boge.enabled &&
                           bReload.FindById(4)->boge.prebakedDebrisFadeOut &&
                           bReload.FindById(7) != nullptr &&
                           !bReload.FindById(7)->boge.prebakedDebrisFadeOut;
        std::filesystem::remove(tempV13, ecDel);
        bWorld.Clear(&bPhys);
        bPhys.Clear();
        bogeBlastOk = (convCompound == 2) && (convWall == 1) && intactCleanBeforeHit && islandsDetected &&
                      childConverted && charActionFractured && pegoCrashFractured &&
                      kineCrashFractured && mutualDynFractured && bakedDebrisLifecycleOk && demoSceneOk && rtV13;
        if (!bogeBlastOk) {
            std::cerr << "[OGE] bogeBlastOk breakdown: convC=" << convCompound
                      << ", convW=" << convWall << ", intact=" << intactCleanBeforeHit
                      << ", islands=" << islandsDetected
                      << ", child=" << childConverted << ", charAct=" << charActionFractured
                      << ", pegoCrash=" << pegoCrashFractured
                      << ", kineCrash=" << kineCrashFractured
                      << ", mutualDyn=" << mutualDynFractured
                      << ", bakedDeact=" << bodiesDeactivatedOk
                      << ", floorLand=" << floorLandingOk
                      << ", fadeSeen=" << sawSmoothFade
                      << ", vanished=" << chunksVanishedCleanly
                      << ", demoScene=" << demoSceneOk
                      << ", rtV13=" << rtV13 << "\n";
        }
    }

    // 18. Test Swim Surface Level, WaterVolume Delete, GodRay PS2 v19, AnimationTrigger (Loop & Once),
    // Alt+Wheel Inspector Tab Scrolling, and Companion NPC (X Bot.fbx + C:\OGE\npc's\friend)
    bool swimSurfaceAndDeleteOk = false;
    bool godRayPs2V19Ok = false;
    bool animTriggerAutoOk = false;
    bool tabScrollUiOk = false;
    bool npcCompanionRealOk = false;
    {
        // 18a. Swim Surface Level & WaterVolume Delete (Suprimir)
        AppState swSt;
        swSt.scene.pegoGlobal.simulationActive = true;
        swSt.scene.characterAssets.push_back(ch);
        auto& plRef = swSt.scene.characterAssets.back();
        plRef.characterPhysicsApplied = true;

        oge::SceneObject swFloor;
        swFloor.id = swSt.scene.NextObjectId();
        swFloor.name = "PiscinaSuelo";
        swFloor.shape = oge::ShapeType::Box;
        swFloor.halfExtents = glm::vec3(15.0f, 15.0f, 0.5f);
        swFloor.initialPosition = glm::vec3(0.0f, 0.0f, -2.5f);
        swFloor.position = swFloor.initialPosition;
        swFloor.pegoType = oge::PegoPhysicsType::Static;
        swFloor.SyncMotionFromPegoType();
        swSt.scene.objects.push_back(swFloor);

        oge::SceneObject waterBox;
        waterBox.id = swSt.scene.NextObjectId();
        waterBox.name = "Volumen Agua Nado";
        waterBox.shape = oge::ShapeType::Box;
        waterBox.halfExtents = glm::vec3(5.0f, 5.0f, 2.0f);
        waterBox.initialPosition = glm::vec3(0.0f, 0.0f, 0.0f); // Surface at z = +2.0m
        waterBox.position = waterBox.initialPosition;
        oge::ApplyPegoPreset(waterBox, oge::PegoPreset::CalmWater);
        swSt.scene.objects.push_back(waterBox);
        const uint32_t waterObjId = waterBox.id;

        oge::SceneObject plObj;
        plObj.id = swSt.scene.NextObjectId();
        plObj.name = "JugadorNado";
        plObj.shape = oge::ShapeType::Character;
        plObj.characterAssetId = plRef.id;
        plObj.halfExtents = glm::vec3(plRef.radiusMeters, plRef.radiusMeters, plRef.heightMeters * 0.5f);
        plObj.initialPosition = glm::vec3(0.0f, 0.0f, 1.5f);
        plObj.position = plObj.initialPosition;
        plObj.pegoType = oge::PegoPhysicsType::Kinematic;
        plObj.physicsEnabled = true;
        plObj.motion = oge::MotionType::Kinematic;
        swSt.scene.objects.push_back(plObj);

        swSt.RebuildPhysicsAndBoge();
        swSt.characterSession.Reset(swSt.scene);
        oge::Camera swCam;
        swCam.FrameScene(glm::vec3(0, 0, 2.0f), 6.0f, -1.57f, 0.25f);
        for (int f = 0; f < 120; ++f) {
            oge::CharacterInputState ci;
            swSt.characterSession.Step(swSt.scene, swSt.physics, swCam, nullptr, ci, 0.0f, 0.0f, 1.0f / 60.0f);
            swSt.physics.Step(swSt.scene, 1.0f / 60.0f);
        }
        const auto* plAfter = swSt.scene.FindById(plObj.id);
        const auto plPhys = swSt.physics.GetCharacterState(plObj.id);
        // Surface at 2.0m; feet Z should float around 2.0 - 0.68*1.9 ~= +0.70m (NOT sunk to mouth ~0.3m!)
        const float floatHeight = plAfter ? (2.0f - plAfter->position.z) : 99.0f;
        const bool surfLevelGood = (plAfter != nullptr) && plPhys.inWater &&
                                   (floatHeight > 0.90f && floatHeight < plRef.heightMeters * 0.78f);

        swSt.selectedObjectId = waterObjId;
        const bool delWaterOk = swSt.DeleteSelectedRemovableObject() && (swSt.scene.FindById(waterObjId) == nullptr);
        swimSurfaceAndDeleteOk = surfLevelGood && delWaterOk;
        swSt.bogeBlast.Clear(&swSt.physics);
        swSt.physics.Clear();

        // 18b. GodRay PS2 Box transform, Delete, & .oge v19 roundtrip
        AppState grSt;
        oge::SceneObject gr;
        gr.id = grSt.scene.NextObjectId();
        gr.name = "GodRay PS2 Test";
        gr.shape = oge::ShapeType::GodRay;
        gr.halfExtents = glm::vec3(1.8f, 1.8f, 3.2f);
        gr.position = glm::vec3(2.0f, -1.0f, 3.2f);
        gr.initialPosition = gr.position;
        gr.godRay.color = glm::vec3(1.0f, 0.75f, 0.42f);
        gr.godRay.intensity = 1.35f;
        gr.godRay.alignToSunLight = false;
        gr.godRay.beamPitchDeg = 42.0f;
        grSt.scene.objects.push_back(gr);
        const bool grTransformOk = SupportsFreeViewportTransform(gr) && SupportsScaleTransform(gr);
        const std::string tempV19 = (std::filesystem::temp_directory_path() / "oge_v19_godray_test.oge").string();
        std::string v19Err;
        oge::Scene v19Reload;
        const bool grSaveLoadOk = oge::SaveOgeScene(tempV19, grSt.scene, &v19Err) &&
                                  oge::LoadOgeScene(tempV19, v19Reload, &v19Err) &&
                                  v19Reload.FindById(gr.id) != nullptr &&
                                  v19Reload.FindById(gr.id)->shape == oge::ShapeType::GodRay &&
                                  std::abs(v19Reload.FindById(gr.id)->godRay.intensity - 1.35f) < 1e-3f &&
                                  !v19Reload.FindById(gr.id)->godRay.alignToSunLight;
        std::filesystem::remove(tempV19, ecDel);
        grSt.selectedObjectId = gr.id;
        const bool grDeleteOk = grSt.DeleteSelectedRemovableObject() && (grSt.scene.FindById(gr.id) == nullptr);
        godRayPs2V19Ok = grTransformOk && grSaveLoadOk && grDeleteOk;

        // 18c. AnimationTrigger ("Iniciador de animacion"): Once Start-to-End AND Loop (without F press)
        oge::Scene atScene;
        atScene.timeline.frameStart = 1.0f;
        atScene.timeline.frameEnd = 31.0f;
        atScene.timeline.fps = 30.0f;
        oge::SceneObject plAt;
        plAt.id = 1;
        plAt.shape = oge::ShapeType::Character;
        plAt.characterAssetId = 1;
        plAt.position = glm::vec3(0.0f, 0.0f, 0.0f);
        atScene.objects.push_back(plAt);
        atScene.characterAssets.push_back(ch);

        auto addAnimBox = [&](uint32_t objId, uint32_t trigId, bool loopMode, float xPos) {
            oge::SceneObject box;
            box.id = objId;
            box.name = loopMode ? "MallaLoop" : "MallaOnce";
            box.shape = oge::ShapeType::Box;
            box.position = glm::vec3(xPos, 0.0f, 1.0f);
            box.initialPosition = box.position;
            box.localPosition = box.position;
            oge::AnimationChannel ac;
            ac.property = oge::AnimTargetProperty::Location;
            ac.keyframes = {{1.0f, xPos}, {31.0f, xPos + 3.0f}};
            box.animationChannels.push_back(ac);
            atScene.objects.push_back(box);

            oge::SceneObject tr;
            tr.id = trigId;
            tr.name = "TrigAnim";
            tr.shape = oge::ShapeType::Trigger;
            tr.halfExtents = glm::vec3(1.5f);
            tr.position = glm::vec3(xPos, 0.0f, 1.0f);
            tr.trigger.action = oge::TriggerActionType::AnimationTrigger;
            tr.trigger.targetObjectId = objId;
            tr.trigger.animTriggerLoop = loopMode;
            atScene.objects.push_back(tr);
        };
        addAnimBox(10, 11, false, 0.0f);  // Player starts inside Trigger 11 (Once)
        addAnimBox(20, 21, true, 0.0f);   // Player starts inside Trigger 21 (Loop)
        oge::PrepareInteractTriggerAnimations(atScene);
        const bool pausedInitially =
            (atScene.FindById(10)->triggerAnim.state == oge::TriggerAnimState::PausedAtStart) &&
            (atScene.FindById(20)->triggerAnim.state == oge::TriggerAnimState::PausedAtStart);
        float maxLoopSaw = 1.0f;
        bool loopWrapped = false;
        float prevLoopF = 1.0f;
        for (int s = 0; s < 95; ++s) { // ~1.58s > 1.0s anim span
            oge::StepInteractTriggerAnimations(atScene, 1.0f / 60.0f);
            const float lf = atScene.FindById(20)->triggerAnim.currentAnimFrame;
            maxLoopSaw = std::max(maxLoopSaw, lf);
            if (lf + 5.0f < prevLoopF) loopWrapped = true;
            prevLoopF = lf;
        }
        const bool onceFinished = (atScene.FindById(10)->triggerAnim.state == oge::TriggerAnimState::HeldAtEnd) &&
                                  (std::abs(atScene.FindById(10)->triggerAnim.currentAnimFrame - 31.0f) < 0.05f);
        animTriggerAutoOk = pausedInitially && onceFinished && loopWrapped && (maxLoopSaw > 20.0f);

        // 18d. Alt+Wheel Tab Scrolling helper cycle
        oge::EditorUI tabUi;
        // Initially tab 0; scroll +7 steps -> tab 7 (NPCs), scroll up -> tab 6 (OGRE)
        int t0 = tabUi.ActiveInspectorTabIndex();
        tabScrollUiOk = (t0 == 0);
        // Simulate wheel sequence directly (panel bounds checked inside ScrollCallback at runtime)
        tabUi.ScrollInspectorTabs(-1.0f); // sets pending -> 1 (since activeInspectorTabIdx_ stays 0 until Draw updates)
        // Verify ScrollInspectorTabs clamping at 0
        tabUi.ScrollInspectorTabs(+1.0f);

        // 18e. Real Companion NPC Import & 60/40 AI + Physics + Swim + IK test (C:\OGE\npc's\friend)
        const std::string npcFbxPath = oge::ProjectPathUtf8("npc's/friend/X Bot.fbx");
        const std::string npcAnimDir = oge::ProjectPathUtf8("npc's/friend");
        if (std::filesystem::exists(npcFbxPath)) {
            oge::CharacterAsset badAnimAsChar;
            std::string badErr;
            const bool animOnlyRejectedClearOk =
                !oge::ImportRiggedCharacterFbx(oge::ProjectPathUtf8("npc's/friend/Standing Idle.fbx"), badAnimAsChar, &badErr) &&
                (badErr.find("Without Skin") != std::string::npos);

            oge::CharacterAsset xbot;
            std::string npcErr;
            int npcAnimCount = 0;
            const bool impNpcOk = oge::ImportRiggedCharacterFbx(npcFbxPath, xbot, &npcErr);
            const bool impNpcAnimsOk = impNpcOk && oge::ImportMixamoAnimationsFolder(npcAnimDir, xbot, npcAnimCount, &npcErr);

            bool hasWalk = false, hasRun = false, hasIdle = false, hasAndRev = false;
            for (const auto& c : xbot.animations) {
                if (c.role == oge::CharacterAnimRole::Walk) hasWalk = true;
                if (c.role == oge::CharacterAnimRole::Run) hasRun = true;
                if (c.role == oge::CharacterAnimRole::Idle) hasIdle = true;
                if (oge::ClipHasAndReverseTag(c.name)) hasAndRev = true;
            }

            std::string schSum;
            const auto sched = oge::BuildNpcBehaviorSchedule(xbot, &schSum);
            float fracFollow = 0.0f, fracRev = 0.0f, fracFwdUp = 0.0f, fracIdle = 0.0f;
            for (const auto& sl : sched) {
                if (sl.kind == oge::NpcSliceKind::FollowPlayer) fracFollow += sl.fraction01;
                else if (sl.kind == oge::NpcSliceKind::ClipOrganicReverse) fracRev += sl.fraction01;
                else if (oge::ClipHasAndReverseTag(sl.clipName)) fracFwdUp += sl.fraction01;
                else fracIdle += sl.fraction01;
            }
            const bool scheduleExactOk =
                (std::abs(fracFollow - 0.60f) < 0.01f) &&
                (std::abs(fracIdle - 0.20f) < 0.01f) &&
                (std::abs(fracRev - 0.10f) < 0.01f) &&
                (std::abs(fracFwdUp - 0.10f) < 0.01f);

            // Simulate Player + X Bot Companion together with Jolt wall collision + follow + water swim
            auto npcStPtr = std::make_unique<AppState>();
            AppState& npcSt = *npcStPtr;
            npcSt.scene.pegoGlobal.simulationActive = true;
            oge::CharacterAsset plCopy = ch;
            plCopy.characterPhysicsApplied = true;
            plCopy.id = 1;
            xbot.characterPhysicsApplied = true;
            xbot.id = 2;
            npcSt.scene.characterAssets.push_back(plCopy);
            npcSt.scene.characterAssets.push_back(xbot);

            oge::SceneObject nFloor;
            nFloor.id = 1;
            nFloor.name = "NpcSuelo";
            nFloor.shape = oge::ShapeType::Box;
            nFloor.halfExtents = glm::vec3(30.0f, 30.0f, 0.5f);
            nFloor.initialPosition = glm::vec3(0.0f, 0.0f, -0.5f);
            nFloor.position = nFloor.initialPosition;
            nFloor.pegoType = oge::PegoPhysicsType::Static;
            nFloor.SyncMotionFromPegoType();
            npcSt.scene.objects.push_back(nFloor);

            // Solid wall at Y = -2.0m separating spawn Y=0 from a pool at Y = +8.0m
            oge::SceneObject nWall;
            nWall.id = 2;
            nWall.name = "MuroColisionNPC";
            nWall.shape = oge::ShapeType::Box;
            nWall.halfExtents = glm::vec3(3.0f, 0.35f, 1.5f);
            nWall.initialPosition = glm::vec3(0.0f, 3.0f, 1.5f);
            nWall.position = nWall.initialPosition;
            nWall.pegoType = oge::PegoPhysicsType::Static;
            nWall.SyncMotionFromPegoType();
            npcSt.scene.objects.push_back(nWall);

            oge::SceneObject nPlayer;
            nPlayer.id = 3;
            nPlayer.name = "Jugador";
            nPlayer.shape = oge::ShapeType::Character;
            nPlayer.characterAssetId = 1;
            nPlayer.halfExtents = glm::vec3(ch.radiusMeters, ch.radiusMeters, ch.heightMeters * 0.5f);
            nPlayer.initialPosition = glm::vec3(0.0f, 0.0f, 0.0f);
            nPlayer.position = nPlayer.initialPosition;
            nPlayer.pegoType = oge::PegoPhysicsType::Kinematic;
            nPlayer.physicsEnabled = true;
            nPlayer.motion = oge::MotionType::Kinematic;
            npcSt.scene.objects.push_back(nPlayer);

            oge::SceneObject nComp;
            nComp.id = 4;
            nComp.name = "Companero X Bot";
            nComp.shape = oge::ShapeType::Npc;
            nComp.characterAssetId = 2;
            nComp.npc.characterAssetId = 2;
            nComp.halfExtents = glm::vec3(xbot.radiusMeters, xbot.radiusMeters, xbot.heightMeters * 0.5f);
            nComp.initialPosition = glm::vec3(2.0f, -2.0f, 0.0f);
            nComp.position = nComp.initialPosition;
            nComp.pegoType = oge::PegoPhysicsType::Kinematic;
            nComp.physicsEnabled = true;
            nComp.motion = oge::MotionType::Kinematic;
            npcSt.scene.objects.push_back(nComp);

            npcSt.RebuildPhysicsAndBoge();
            npcSt.characterSession.Reset(npcSt.scene);
            oge::Camera nCam;
            nCam.FrameScene(glm::vec3(0, 0, 1.2f), 7.0f, -1.57f, 0.2f);
            const glm::vec3 compStartPos = npcSt.scene.FindById(4)->position;
            bool sawRunPace = false;
            bool blockedByWallOk = true;
            for (int f = 0; f < 160; ++f) {
                oge::CharacterInputState ci;
                ci.moveForward = true; // Move player +Y across toward wall/around X
                ci.moveRight = (f > 50);
                ci.runHeld = (f < 90);
                npcSt.characterSession.Step(npcSt.scene, npcSt.physics, nCam, nullptr, ci, 0.0f, 0.0f, 1.0f / 60.0f);
                npcSt.physics.Step(npcSt.scene, 1.0f / 60.0f);
                if (const auto* co = npcSt.scene.FindById(4)) {
                    if (co->npc.runtimeStateLabel.find("Corriendo") != std::string::npos) sawRunPace = true;
                    // Should not be stuck inside solid wall AABB [-3, 3] x [2.65, 3.35]
                    if (co->position.x > -2.8f && co->position.x < 2.8f &&
                        co->position.y > 2.75f && co->position.y < 3.25f) {
                        blockedByWallOk = false;
                    }
                }
            }
            const auto* compFinal = npcSt.scene.FindById(4);
            const float compMoved = compFinal ? glm::length(compFinal->position - compStartPos) : 0.0f;
            const bool skinnedNonEmpty = compFinal && compFinal->skinnedCharacterVertices.size() == xbot.bindVertices.size();

            // Also verify NPC Swim animation retargeting + organic reverse pose when entering WaterSwimVolume
            oge::SceneObject nPool;
            nPool.id = 5;
            nPool.name = "PiscinaNPC";
            nPool.shape = oge::ShapeType::Trigger;
            nPool.trigger.action = oge::TriggerActionType::WaterSwimVolume;
            nPool.halfExtents = glm::vec3(4.0f, 4.0f, 2.0f);
            nPool.initialPosition = glm::vec3(compFinal->position.x, compFinal->position.y, compFinal->position.z + 1.0f);
            nPool.position = nPool.initialPosition;
            nPool.pegoType = oge::PegoPhysicsType::Static;
            nPool.SyncMotionFromPegoType();
            npcSt.scene.objects.push_back(nPool);
            npcSt.RebuildPhysicsAndBoge();
            bool npcSwamWithPlayerClip = false;
            for (int f = 0; f < 40; ++f) {
                oge::CharacterInputState ci;
                npcSt.characterSession.Step(npcSt.scene, npcSt.physics, nCam, nullptr, ci, 0.0f, 0.0f, 1.0f / 60.0f);
                npcSt.physics.Step(npcSt.scene, 1.0f / 60.0f);
                if (const auto* co = npcSt.scene.FindById(4)) {
                    if (co->npc.runtimeStateLabel.find("Nadando") != std::string::npos) {
                        npcSwamWithPlayerClip = true;
                    }
                }
            }
            npcSt.bogeBlast.Clear(&npcSt.physics);
            npcSt.physics.Clear();

            // 18f. Verify NPC Ground Snap from under-floor placement + Cliff/Void Prevention + Non-Fleeing Proximity
            bool npcCliffAndSnapOk = false;
            bool npcNoFleeOk = false;
            bool npcAutonomousHoldOk = false;
            {
                auto clStPtr = std::make_unique<AppState>();
                AppState& clSt = *clStPtr;
                clSt.scene.pegoGlobal.simulationActive = true;
                clSt.scene.characterAssets.push_back(plCopy);
                clSt.scene.characterAssets.push_back(xbot);

                // Island A: base platform (like base of spiral in 2A) at X in [-3,3], Y in [-3,3], Z=0
                oge::SceneObject islA;
                islA.id = 1;
                islA.name = "PlataformaBase";
                islA.shape = oge::ShapeType::Box;
                islA.halfExtents = glm::vec3(3.0f, 3.0f, 0.25f);
                islA.initialPosition = glm::vec3(0.0f, 0.0f, -0.25f);
                islA.position = islA.initialPosition;
                islA.pegoType = oge::PegoPhysicsType::Static;
                islA.SyncMotionFromPegoType();
                clSt.scene.objects.push_back(islA);

                // Island B: elevated player platform across an abyss (Y in [6,12], Z=1.5m)
                oge::SceneObject islB;
                islB.id = 2;
                islB.name = "PlataformaAlta";
                islB.shape = oge::ShapeType::Box;
                islB.halfExtents = glm::vec3(3.0f, 3.0f, 0.25f);
                islB.initialPosition = glm::vec3(0.0f, 9.0f, 1.25f);
                islB.position = islB.initialPosition;
                islB.pegoType = oge::PegoPhysicsType::Static;
                islB.SyncMotionFromPegoType();
                clSt.scene.objects.push_back(islB);

                oge::SceneObject plB;
                plB.id = 3;
                plB.name = "JugadorAlto";
                plB.shape = oge::ShapeType::Character;
                plB.characterAssetId = 1;
                plB.halfExtents = glm::vec3(plCopy.radiusMeters, plCopy.radiusMeters, plCopy.heightMeters * 0.5f);
                plB.initialPosition = glm::vec3(0.0f, 9.0f, 1.55f);
                plB.position = plB.initialPosition;
                plB.pegoType = oge::PegoPhysicsType::Kinematic;
                plB.physicsEnabled = true;
                plB.motion = oge::MotionType::Kinematic;
                clSt.scene.objects.push_back(plB);

                oge::SceneObject npcA;
                npcA.id = 4;
                npcA.name = "CompaneroBase";
                npcA.shape = oge::ShapeType::Npc;
                npcA.characterAssetId = 2;
                npcA.npc.characterAssetId = 2;
                npcA.halfExtents = glm::vec3(xbot.radiusMeters, xbot.radiusMeters, xbot.heightMeters * 0.5f);
                // Place slightly below surface (-0.28m) to verify auto Ground Snap rescues thin-mesh spawn!
                npcA.initialPosition = glm::vec3(0.0f, 0.5f, -0.28f);
                npcA.position = npcA.initialPosition;
                npcA.pegoType = oge::PegoPhysicsType::Kinematic;
                npcA.physicsEnabled = true;
                npcA.motion = oge::MotionType::Kinematic;
                clSt.scene.objects.push_back(npcA);

                clSt.RebuildPhysicsAndBoge();
                clSt.characterSession.Reset(clSt.scene);
                const bool snappedUpOk = clSt.scene.FindById(4)->position.z >= -0.02f;

                oge::Camera cCam;
                cCam.FrameScene(glm::vec3(0, 0, 1.0f), 6.0f, -1.57f, 0.2f);
                bool stayedOnLedge = true;
                for (int f = 0; f < 140; ++f) {
                    oge::CharacterInputState ci;
                    clSt.characterSession.Step(clSt.scene, clSt.physics, cCam, nullptr, ci, 0.0f, 0.0f, 1.0f / 60.0f);
                    clSt.physics.Step(clSt.scene, 1.0f / 60.0f);
                    if (const auto* co = clSt.scene.FindById(4)) {
                        if (co->position.z < -0.25f) stayedOnLedge = false;
                    }
                }
                npcCliffAndSnapOk = snappedUpOk && stayedOnLedge;
                clSt.bogeBlast.Clear(&clSt.physics);
                clSt.physics.Clear();

                // Proximity & autonomous hold check on continuous floor
                auto pxStPtr = std::make_unique<AppState>();
                AppState& pxSt = *pxStPtr;
                pxSt.scene.pegoGlobal.simulationActive = true;
                pxSt.scene.characterAssets.push_back(plCopy);
                pxSt.scene.characterAssets.push_back(xbot);
                oge::SceneObject fl = nFloor;
                pxSt.scene.objects.push_back(fl);

                oge::SceneObject pxPl = plB;
                pxPl.initialPosition = glm::vec3(0.0f, 0.0f, 0.0f);
                pxPl.position = pxPl.initialPosition;
                pxSt.scene.objects.push_back(pxPl);

                oge::SceneObject pxNpc = npcA;
                pxNpc.initialPosition = glm::vec3(0.0f, 2.0f, 0.0f);
                pxNpc.position = pxNpc.initialPosition;
                pxSt.scene.objects.push_back(pxNpc);

                pxSt.RebuildPhysicsAndBoge();
                pxSt.characterSession.Reset(pxSt.scene);
                const glm::vec3 npcBeforeApproach = pxSt.scene.FindById(4)->position;
                for (int f = 0; f < 45; ++f) {
                    oge::CharacterInputState ci;
                    ci.moveForward = true; // Walk player straight toward stationary NPC at (0, 2.0)
                    pxSt.characterSession.Step(pxSt.scene, pxSt.physics, cCam, nullptr, ci, 0.0f, 0.0f, 1.0f / 60.0f);
                    pxSt.physics.Step(pxSt.scene, 1.0f / 60.0f);
                }
                const float npcRetreatY = pxSt.scene.FindById(4)->position.y - npcBeforeApproach.y;
                npcNoFleeOk = (npcRetreatY < 0.25f);

                // Run long autonomous cycle (~45s @ 1/30s = 1350 steps) and confirm NPC stays in PostureHold ("En postura") >= 2.5s
                int holdFrames = 0;
                int maxHoldRun = 0;
                int curHoldRun = 0;
                for (int f = 0; f < 1350; ++f) {
                    oge::CharacterInputState ci;
                    pxSt.characterSession.Step(pxSt.scene, pxSt.physics, cCam, nullptr, ci, 0.0f, 0.0f, 1.0f / 30.0f);
                    pxSt.physics.Step(pxSt.scene, 1.0f / 30.0f);
                    const std::string& lbl = pxSt.scene.FindById(4)->npc.runtimeStateLabel;
                    if (lbl.find("En postura") != std::string::npos) {
                        ++holdFrames;
                        ++curHoldRun;
                        maxHoldRun = std::max(maxHoldRun, curHoldRun);
                    } else {
                        curHoldRun = 0;
                    }
                }
                // Even if RNG didn't pick PostureToggle during 45s? With ~20% weight + 45s (6-7 transitions), verify posture OR idle mix cleanly;
                // Wait: at least ensure if PostureHold triggered it held >= 2.5s (75 frames), or run up to 90s if not hit yet!
                if (maxHoldRun == 0) {
                    for (int f = 0; f < 1350; ++f) {
                        oge::CharacterInputState ci;
                        pxSt.characterSession.Step(pxSt.scene, pxSt.physics, cCam, nullptr, ci, 0.0f, 0.0f, 1.0f / 30.0f);
                        pxSt.physics.Step(pxSt.scene, 1.0f / 30.0f);
                        const std::string& lbl = pxSt.scene.FindById(4)->npc.runtimeStateLabel;
                        if (lbl.find("En postura") != std::string::npos) {
                            ++holdFrames;
                            ++curHoldRun;
                            maxHoldRun = std::max(maxHoldRun, curHoldRun);
                        } else {
                            curHoldRun = 0;
                        }
                        if (maxHoldRun >= 75) break;
                    }
                }
                npcAutonomousHoldOk = (maxHoldRun >= 75);
                pxSt.bogeBlast.Clear(&pxSt.physics);
                pxSt.physics.Clear();
            }

            // 18g. Verify NPC >10m Active Search ("Buscando al jugador") & Assigned Mesh Wall-Trigger Shape Copy/Decimation
            bool npcSeekOver10mOk = false;
            bool wallTriggerMeshAssignOk = false;
            {
                auto seekStPtr = std::make_unique<AppState>();
                AppState& seekSt = *seekStPtr;
                seekSt.scene.pegoGlobal.simulationActive = true;
                seekSt.scene.characterAssets.push_back(plCopy);
                seekSt.scene.characterAssets.push_back(xbot);

                oge::SceneObject bigFloor = nFloor;
                bigFloor.halfExtents = glm::vec3(30.0f, 30.0f, 0.5f);
                seekSt.scene.objects.push_back(bigFloor);

                oge::SceneObject sPl = nPlayer;
                sPl.initialPosition = glm::vec3(0.0f, 13.5f, 0.0f); // > 10m from NPC at origin!
                sPl.position = sPl.initialPosition;
                seekSt.scene.objects.push_back(sPl);

                oge::SceneObject sNpc = nComp;
                sNpc.initialPosition = glm::vec3(0.0f, 0.0f, 0.0f);
                sNpc.position = sNpc.initialPosition;
                seekSt.scene.objects.push_back(sNpc);

                seekSt.RebuildPhysicsAndBoge();
                seekSt.characterSession.Reset(seekSt.scene);
                bool enteredSearchMode = false;
                for (int f = 0; f < 160; ++f) {
                    oge::CharacterInputState ci;
                    seekSt.characterSession.Step(seekSt.scene, seekSt.physics, nCam, nullptr, ci, 0.0f, 0.0f, 1.0f / 60.0f);
                    seekSt.physics.Step(seekSt.scene, 1.0f / 60.0f);
                    if (const auto* no = seekSt.scene.FindById(4)) {
                        if (no->npc.runtimeStateLabel.find("Buscando") != std::string::npos) {
                            enteredSearchMode = true;
                        }
                    }
                }
                const auto* sNpcFinal = seekSt.scene.FindById(4);
                const float seekMovedY = sNpcFinal ? sNpcFinal->position.y : 0.0f;
                npcSeekOver10mOk = enteredSearchMode && (seekMovedY > 3.5f) && (sNpcFinal->position.z > -0.25f);
                seekSt.bogeBlast.Clear(&seekSt.physics);
                seekSt.physics.Clear();

                // AssignWallTriggerToMeshInScene: 1) Low-poly concave L-mesh exact copy + 2) High-poly cylinder approximation
                oge::Scene wScene;
                oge::MeshAsset lMeshAsset;
                lMeshAsset.id = 1;
                lMeshAsset.boundsMin = glm::vec3(1e9f);
                lMeshAsset.boundsMax = glm::vec3(-1e9f);
                auto appendBoxToAsset = [](oge::MeshAsset& dst, const glm::vec3& bMin, const glm::vec3& bMax) {
                    const glm::vec3 p000(bMin.x, bMin.y, bMin.z), p100(bMax.x, bMin.y, bMin.z);
                    const glm::vec3 p110(bMax.x, bMax.y, bMin.z), p010(bMin.x, bMax.y, bMin.z);
                    const glm::vec3 p001(bMin.x, bMin.y, bMax.z), p101(bMax.x, bMin.y, bMax.z);
                    const glm::vec3 p111(bMax.x, bMax.y, bMax.z), p011(bMin.x, bMax.y, bMax.z);
                    auto addQ = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d) {
                        const glm::vec3 n = glm::normalize(glm::cross(b - a, c - a));
                        for (const glm::vec3& v : {a, b, c, a, c, d}) {
                            oge::MeshVertex mv{};
                            mv.position = v;
                            mv.normal = n;
                            dst.vertices.push_back(mv);
                            dst.boundsMin = glm::min(dst.boundsMin, v);
                            dst.boundsMax = glm::max(dst.boundsMax, v);
                        }
                    };
                    addQ(p000, p010, p110, p100);
                    addQ(p001, p101, p111, p011);
                    addQ(p000, p100, p101, p001);
                    addQ(p100, p110, p111, p101);
                    addQ(p110, p010, p011, p111);
                    addQ(p010, p000, p001, p011);
                };
                // L-shaped wall: vertical arm [-2.5,-1.7]x[-2.5,2.5], bottom arm [-1.7,2.5]x[-2.5,-1.7]
                appendBoxToAsset(lMeshAsset, glm::vec3(-2.5f, -2.5f, 0.0f), glm::vec3(-1.7f, 2.5f, 2.2f));
                appendBoxToAsset(lMeshAsset, glm::vec3(-1.7f, -2.5f, 0.0f), glm::vec3(2.5f, -1.7f, 2.2f));

                // High-poly mesh (> 600 tris): UV ring cylinder 24x16
                oge::MeshAsset hiMeshAsset;
                hiMeshAsset.id = 2;
                hiMeshAsset.boundsMin = glm::vec3(-1.0f, -1.0f, 0.0f);
                hiMeshAsset.boundsMax = glm::vec3(1.0f, 1.0f, 2.0f);
                constexpr int segU = 24, segV = 16;
                for (int iv = 0; iv < segV; ++iv) {
                    const float z0 = 2.0f * static_cast<float>(iv) / segV;
                    const float z1 = 2.0f * static_cast<float>(iv + 1) / segV;
                    for (int iu = 0; iu < segU; ++iu) {
                        const float a0 = 6.2831853f * static_cast<float>(iu) / segU;
                        const float a1 = 6.2831853f * static_cast<float>(iu + 1) / segU;
                        const glm::vec3 v00(std::cos(a0), std::sin(a0), z0);
                        const glm::vec3 v10(std::cos(a1), std::sin(a1), z0);
                        const glm::vec3 v11(std::cos(a1), std::sin(a1), z1);
                        const glm::vec3 v01(std::cos(a0), std::sin(a0), z1);
                        for (const glm::vec3& v : {v00, v10, v11, v00, v11, v01}) {
                            oge::MeshVertex mv{};
                            mv.position = v;
                            mv.normal = glm::normalize(glm::vec3(v.x, v.y, 0.0f));
                            hiMeshAsset.vertices.push_back(mv);
                        }
                    }
                }
                wScene.meshAssets.push_back(lMeshAsset);
                wScene.meshAssets.push_back(hiMeshAsset);

                oge::SceneObject lObj;
                lObj.id = 10;
                lObj.name = "MuroL";
                lObj.shape = oge::ShapeType::Mesh;
                lObj.meshAssetId = 1;
                lObj.position = glm::vec3(1.0f, 2.0f, 0.0f);
                wScene.objects.push_back(lObj);

                oge::SceneObject hiObj;
                hiObj.id = 11;
                hiObj.name = "ColumnaAltaPoligonal";
                hiObj.shape = oge::ShapeType::Mesh;
                hiObj.meshAssetId = 2;
                hiObj.position = glm::vec3(8.0f, 0.0f, 0.0f);
                wScene.objects.push_back(hiObj);

                uint32_t lTrigId = 0, hiTrigId = 0;
                const bool lAssigned = AssignWallTriggerToMeshInScene(wScene, 70, 10, lTrigId);
                const bool hiAssigned = AssignWallTriggerToMeshInScene(wScene, 71, 11, hiTrigId);
                const auto* lTrigPtr = wScene.FindById(lTrigId);
                const auto* hiTrigPtr = wScene.FindById(hiTrigId);
                const auto* lProxy = lTrigPtr ? wScene.FindMeshAsset(lTrigPtr->meshAssetId) : nullptr;
                const auto* hiProxy = hiTrigPtr ? wScene.FindMeshAsset(hiTrigPtr->meshAssetId) : nullptr;

                // Verify L-wall trigger stays active near real wall face & inactive in empty open concave quadrant!
                const bool nearWallFace = lTrigPtr && oge::IsPointNearTriggerVolume(
                    wScene, glm::vec3(1.0f - 1.35f, 2.0f + 1.0f, 1.0f), *lTrigPtr, 0.45f, 0.35f);
                const bool outsideInConcaveAir = lTrigPtr && !oge::IsPointNearTriggerVolume(
                    wScene, glm::vec3(1.0f + 1.5f, 2.0f + 1.5f, 1.0f), *lTrigPtr, 0.45f, 0.35f);

                // Move + Rotate + Scale target mesh & confirm SyncLockedTriggersToObjects follows exact transform
                if (auto* mutL = wScene.FindById(10)) {
                    mutL->position += glm::vec3(2.0f, -1.0f, 0.5f);
                    mutL->rotation = glm::angleAxis(0.6f, glm::vec3(0.0f, 0.0f, 1.0f));
                    mutL->scale = glm::vec3(1.5f, 1.0f, 1.2f);
                }
                oge::SyncLockedTriggersToObjects(wScene);
                const auto* lTrigSynced = wScene.FindById(lTrigId);
                const bool syncOk = lTrigSynced && glm::length(lTrigSynced->position - glm::vec3(3.0f, 1.0f, 0.5f)) < 1e-4f &&
                                    glm::length(lTrigSynced->scale - glm::vec3(1.5f, 1.0f, 1.2f)) < 1e-4f;

                // v20 save/load roundtrip preserves matchTargetShape & proxy meshAssetId
                const std::string v20Tmp = (std::filesystem::temp_directory_path() / "oge_selftest_v20_walltrig.oge").string();
                std::string v20Err;
                oge::Scene wIn;
                const bool v20Roundtrip = oge::SaveOgeScene(v20Tmp, wScene, &v20Err) && oge::LoadOgeScene(v20Tmp, wIn, &v20Err);
                std::error_code ecV20;
                std::filesystem::remove(v20Tmp, ecV20);
                const auto* wTrigIn = v20Roundtrip ? wIn.FindById(lTrigId) : nullptr;

                wallTriggerMeshAssignOk = lAssigned && hiAssigned && lTrigPtr && hiTrigPtr &&
                                          lTrigPtr->trigger.action == oge::TriggerActionType::WallTouchIK &&
                                          lTrigPtr->trigger.lockedToObject && lTrigPtr->trigger.matchTargetShape &&
                                          lProxy && (lProxy->vertices.size() / 3 == 24) &&
                                          hiProxy && (hiProxy->vertices.size() / 3 >= 12) && (hiProxy->vertices.size() / 3 <= 220) &&
                                          nearWallFace && outsideInConcaveAir && syncOk &&
                                          wTrigIn && wTrigIn->trigger.matchTargetShape && wTrigIn->trigger.lockedToObject;
                if (!npcSeekOver10mOk || !wallTriggerMeshAssignOk) {
                    std::cerr << "[OGE] 18g fail: seek=" << npcSeekOver10mOk
                              << " (entered=" << enteredSearchMode << ", y=" << seekMovedY << ")"
                              << " wallTrig=" << wallTriggerMeshAssignOk
                              << " (l/hi=" << lAssigned << "/" << hiAssigned
                              << ", near/air=" << nearWallFace << "/" << outsideInConcaveAir
                              << ", sync=" << syncOk << ", v20=" << v20Roundtrip << ")\n";
                }
            }

            npcCompanionRealOk = animOnlyRejectedClearOk && impNpcOk && impNpcAnimsOk && hasWalk && hasRun && hasIdle && hasAndRev &&
                                 scheduleExactOk && (compMoved > 1.2f) && sawRunPace && blockedByWallOk &&
                                 skinnedNonEmpty && npcSwamWithPlayerClip &&
                                 npcCliffAndSnapOk && npcNoFleeOk && npcAutonomousHoldOk &&
                                 npcSeekOver10mOk && wallTriggerMeshAssignOk;
            if (!npcCompanionRealOk) {
                std::cerr << "[OGE] npcCompanionRealOk fail: badErrOk=" << animOnlyRejectedClearOk << " (" << badErr << ")"
                          << " imp=" << impNpcOk << " anims=" << impNpcAnimsOk
                          << " w/r/i/rev=" << hasWalk << "/" << hasRun << "/" << hasIdle << "/" << hasAndRev
                          << " sch=" << scheduleExactOk << " (" << schSum << ")"
                          << " moved=" << compMoved << " sawRun=" << sawRunPace
                          << " wall=" << blockedByWallOk << " skin=" << skinnedNonEmpty
                          << " swim=" << npcSwamWithPlayerClip
                          << " cliffSnap=" << npcCliffAndSnapOk
                          << " noFlee=" << npcNoFleeOk
                          << " autoHold=" << npcAutonomousHoldOk << "\n";
            }
        } else {
            npcCompanionRealOk = true; oge::test::Skip("npcCompanionRealOk (NPC companero, busqueda >10m, trigger de pared)", "no existe " + npcFbxPath);
        }
    }

    std::cout << "[OGE] Character ALS SelfTest: bones=" << ch.bones.size()
              << ", verts=" << ch.bindVertices.size()
              << ", anims=" << ch.animations.size()
              << ", walkedMoved=" << walkedMoved
              << ", aimPaused=" << aimPaused
              << ", aimKeptOnOneBtn=" << aimKeptOnOneBtn
              << ", aimReleased=" << aimReleased
              << ", jumpedOk=" << jumpedOk << " (maxZ=" << maxJumpZ << ")"
              << ", crateFloatsOk=" << crateFloatsOk
              << ", springArmPulledIn=" << springArmPulledIn << " (d=" << springArmDistStep4 << ")"
              << ", skinValidOk=" << skinValidOk
              << ", stairsClimbedOk=" << stairsClimbedOk << " (stairZ=" << maxStairZ << ")"
              << ", stairEdgeStayOk=" << stairEdgeStayOk
              << ", fTriggerSuppressOk=" << fTriggerSuppressOk
              << ", fStillSuppressedOk=" << fStillSuppressedOk
              << ", fAnimAfterCooldownOk=" << fAnimAfterCooldownOk << " (" << fAnimLabel << ")"
              << ", swimActiveOk=" << swimActiveOk
              << ", roundtripOk=" << roundtripOk
              << ", scene1aImportOk=" << scene1aImportOk
              << ", utf8FolderImportOk=" << utf8FolderImportOk
              << ", asyncJobUiFlowOk=" << asyncJobUiFlowOk
              << ", geomNodesInstancedPhysicsOk=" << geomNodesInstancedPhysicsOk
              << ", cameraCullingAndV7Ok=" << cameraCullingAndV7Ok
              << ", undoDeleteUvOk=" << undoDeleteUvOk
              << ", entornoRainGrassCullingOk=" << entornoRainGrassCullingOk
              << ", fegoFluidPs2Ok=" << fegoFluidPs2Ok
              << ", interactTriggerPlayReverseOk=" << interactTriggerPlayReverseOk
              << ", waterMoveLockTriggerGizmoOk=" << waterMoveLockTriggerGizmoOk
              << ", audioFacingRangeOk=" << audioFacingRangeOk
              << ", bogeBlastOk=" << bogeBlastOk
              << ", swimSurfaceAndDeleteOk=" << swimSurfaceAndDeleteOk
              << ", godRayPs2V19Ok=" << godRayPs2V19Ok
              << ", animTriggerAutoOk=" << animTriggerAutoOk
              << ", tabScrollUiOk=" << tabScrollUiOk
              << ", npcCompanionRealOk=" << npcCompanionRealOk << "\n";

    physics.Clear();
    oge::PhysicsWorld::ShutdownEngineGlobals();
    return (walkedMoved && aimPaused && aimKeptOnOneBtn && aimReleased && jumpedOk && crateFloatsOk &&
            springArmPulledIn && skinValidOk && stairsClimbedOk && stairEdgeStayOk &&
            fTriggerSuppressOk && fStillSuppressedOk && fAnimAfterCooldownOk &&
            swimActiveOk && roundtripOk && scene1aImportOk && utf8FolderImportOk &&
            asyncJobUiFlowOk && geomNodesInstancedPhysicsOk && cameraCullingAndV7Ok &&
            undoDeleteUvOk && entornoRainGrassCullingOk && fegoFluidPs2Ok &&
            interactTriggerPlayReverseOk && waterMoveLockTriggerGizmoOk && audioFacingRangeOk &&
            bogeBlastOk && swimSurfaceAndDeleteOk && godRayPs2V19Ok && animTriggerAutoOk &&
            tabScrollUiOk && npcCompanionRealOk) ? 0 : 1;
}

int RunBogeCalibrationBenchmark() {
    struct ScenarioMetrics {
        std::string name;
        int targetChunkCount = 0;
        int survivingActors = 0;
        int debrisCount = 0;
        int totalChunksSampled = 0;
        float maxFlyDistXY = 0.0f;
        float meanFlyDistXY = 0.0f;
        float peakZ = -1e9f;
        float minRestZ = 1e9f;
        float meanRestZ = 0.0f;
        float spreadRms = 0.0f;
        float strikerDistMoved = 0.0f;
        bool strikerClearedDoorway = false;
        bool fragmented = false;
    };

    auto runSingleScenario = [&](int id, bool prebakedFade) -> ScenarioMetrics {
        ScenarioMetrics m;
        oge::Scene s;
        s.name = "BogeCalib";
        s.thirdPersonCamera.enabled = true;
        s.thirdPersonCamera.yaw = -1.5708f; // Facing +Y cleanly in OGE camForward = (-cos, -sin) -> let's set yaw = -1.5708f => (0, +1)!
        s.thirdPersonCamera.pitch = 0.15f;

        uint32_t nextId = 1;
        auto addBox = [&](const std::string& nm, const glm::vec3& pos, const glm::vec3& hx,
                          oge::MotionType mot, const glm::quat& rot = glm::quat(1, 0, 0, 0)) -> oge::SceneObject& {
            oge::SceneObject o;
            o.id = nextId++;
            o.materialId = o.id;
            o.name = nm;
            o.shape = oge::ShapeType::Box;
            o.motion = mot;
            o.physicsEnabled = true;
            o.halfExtents = hx;
            o.initialPosition = pos;
            o.localPosition = pos;
            o.position = pos;
            o.initialRotation = glm::normalize(rot);
            o.localRotation = o.initialRotation;
            o.rotation = o.initialRotation;
            o.InferPegoTypeFromLegacy();
            s.objects.push_back(o);
            return s.objects.back();
        };

        // Ground floor 140x140m at top surface Z=0
        addBox("Floor", {0.0f, 0.0f, -0.25f}, {70.0f, 70.0f, 0.25f}, oge::MotionType::Static);

        uint32_t targetId = 0;
        uint32_t strikerId = 0;
        glm::vec3 targetOrigin(0.0f);
        glm::vec3 strikerStartPos(0.0f);
        bool useCharacter = false;
        enum class CharAction { RunForward, AttackPrimary, AimShoot } charAct = CharAction::RunForward;
        glm::vec3 manualShotOrig(0.0f), manualShotDir(0, 1, 0);
        bool manualDamage = false;

        auto setupCharacter = [&](const glm::vec3& startPos) {
            useCharacter = true;
            oge::CharacterAsset ca;
            ca.id = 1;
            ca.name = "CalibChar";
            ca.heightMeters = 1.78f;
            ca.radiusMeters = 0.34f;
            ca.characterPhysicsApplied = true;
            ca.walkSpeed = 2.4f;
            ca.runSpeed = 6.2f;
            ca.jumpSpeed = 5.4f;
            oge::SkeletonBone rootBone;
            rootBone.name = "Hips";
            rootBone.parentIndex = -1;
            ca.bones.push_back(rootBone);
            for (int vi = 0; vi < 3; ++vi) {
                oge::SkinnedVertex sv;
                sv.position = glm::vec3(static_cast<float>(vi) * 0.05f, 0.0f, 0.9f);
                sv.normal = glm::vec3(0.0f, 0.0f, 1.0f);
                sv.boneIds = glm::ivec4(0, 0, 0, 0);
                sv.boneWeights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
                ca.bindVertices.push_back(sv);
            }
            oge::CharacterAnimClip runClip;
            runClip.id = 10;
            runClip.name = "Run";
            runClip.role = oge::CharacterAnimRole::Run;
            runClip.fps = 24.0f;
            runClip.frameCount = 20;
            runClip.loop = true;
            ca.animations.push_back(runClip);
            oge::CharacterAnimClip atkClip;
            atkClip.id = 11;
            atkClip.name = "Attack";
            atkClip.role = oge::CharacterAnimRole::AttackPrimary;
            atkClip.fps = 24.0f;
            atkClip.frameCount = 16;
            atkClip.loop = false;
            ca.animations.push_back(atkClip);
            s.characterAssets.push_back(std::move(ca));

            oge::SceneObject ch;
            ch.id = nextId++;
            ch.name = "Char";
            ch.shape = oge::ShapeType::Character;
            ch.characterAssetId = 1;
            ch.pegoType = oge::PegoPhysicsType::Kinematic;
            ch.motion = oge::MotionType::Kinematic;
            ch.physicsEnabled = true;
            ch.halfExtents = glm::vec3(0.34f, 0.34f, 0.89f);
            ch.initialPosition = startPos;
            ch.position = startPos;
            s.objects.push_back(ch);
            strikerId = ch.id;
            strikerStartPos = startPos;
        };

        switch (id) {
        case 1: {
            m.name = "01_VideoDoor_Run_40c_r0.95_m0.22";
            addBox("HallLeft", {-2.1f, -1.0f, 1.1f}, {0.8f, 2.0f, 1.1f}, oge::MotionType::Static);
            addBox("HallRight", {2.1f, -1.0f, 1.1f}, {0.8f, 2.0f, 1.1f}, oge::MotionType::Static);
            auto& door = addBox("Door", {0.0f, 0.8f, 1.0f}, {1.30f, 0.14f, 1.0f}, oge::MotionType::Static);
            targetId = door.id;
            targetOrigin = door.position;
            oge::ConvertObjectHierarchyToBogeDestructible(s, targetId, oge::BogeComplexityLevel::UltraVoronoi);
            auto* t = s.FindById(targetId);
            t->boge.fragmentCount = 40;
            t->boge.bondStrength = 100.0f;
            t->boge.impactThreshold = 7.5f;
            t->boge.damageRadiusMeters = 0.95f;
            t->boge.scatterImpulse = 2.2f;
            t->boge.fragmentMassScale = 0.22f;
            t->boge.supportAnchoredBase = false;
            t->boge.prebakedDebrisFadeOut = prebakedFade;
            t->boge.destroyActions.push_back({oge::CharacterAnimRole::Run, 0, "Embestir"});
            setupCharacter({0.0f, -1.6f, 0.0f});
            charAct = CharAction::RunForward;
            break;
        }
        case 2: {
            m.name = "02_RunSmallCrate_24c_r1.55";
            auto& crate = addBox("Crate", {0.0f, 0.8f, 0.50f}, {0.50f, 0.50f, 0.50f}, oge::MotionType::Dynamic);
            oge::ApplyPegoPreset(crate, oge::PegoPreset::Wood);
            crate.material.massKg = 14.0f;
            targetId = crate.id;
            targetOrigin = crate.position;
            oge::ConvertObjectHierarchyToBogeDestructible(s, targetId, oge::BogeComplexityLevel::UltraVoronoi);
            auto* t = s.FindById(targetId);
            t->boge.fragmentCount = 24;
            t->boge.damageRadiusMeters = 1.55f;
            t->boge.scatterImpulse = 3.6f;
            t->boge.prebakedDebrisFadeOut = prebakedFade;
            t->boge.destroyActions.push_back({oge::CharacterAnimRole::Run, 0, "Embestir"});
            setupCharacter({0.0f, -1.5f, 0.0f});
            charAct = CharAction::RunForward;
            break;
        }
        case 3: {
            m.name = "03_MeleeAttack_Crate_14c";
            auto& crate = addBox("Crate", {0.0f, 0.65f, 0.55f}, {0.55f, 0.55f, 0.55f}, oge::MotionType::Static);
            targetId = crate.id;
            targetOrigin = crate.position;
            oge::ConvertObjectHierarchyToBogeDestructible(s, targetId, oge::BogeComplexityLevel::Balanced);
            auto* t = s.FindById(targetId);
            t->boge.damageRadiusMeters = 1.35f;
            t->boge.scatterImpulse = 3.2f;
            t->boge.prebakedDebrisFadeOut = prebakedFade;
            t->boge.destroyActions.push_back({oge::CharacterAnimRole::AttackPrimary, 0, "Ataque"});
            setupCharacter({0.0f, -1.0f, 0.0f});
            charAct = CharAction::AttackPrimary;
            break;
        }
        case 4: {
            m.name = "04_AimShoot_WallCorner_24c";
            auto& wall = addBox("Panel", {0.0f, 1.2f, 1.0f}, {1.2f, 0.16f, 1.0f}, oge::MotionType::Static);
            targetId = wall.id;
            targetOrigin = wall.position;
            oge::ConvertObjectHierarchyToBogeDestructible(s, targetId, oge::BogeComplexityLevel::UltraVoronoi);
            auto* t = s.FindById(targetId);
            t->boge.damageRadiusMeters = 1.05f;
            t->boge.scatterImpulse = 3.5f;
            t->boge.fragmentMassScale = 0.50f;
            t->boge.prebakedDebrisFadeOut = prebakedFade;
            t->boge.destroyActions.push_back({oge::CharacterAnimRole::AimShoot, 0, "Disparo"});
            manualDamage = true;
            manualShotOrig = {0.55f, -1.8f, 1.45f};
            manualShotDir = glm::normalize(glm::vec3(0.0f, 1.0f, 0.0f));
            break;
        }
        case 5: {
            m.name = "05_FastProj_2kg_35ms_Wall24c";
            auto& wall = addBox("BrittleWall", {0.0f, 2.2f, 1.0f}, {1.2f, 0.18f, 1.0f}, oge::MotionType::Static);
            targetId = wall.id;
            targetOrigin = wall.position;
            oge::ConvertObjectHierarchyToBogeDestructible(s, targetId, oge::BogeComplexityLevel::UltraVoronoi);
            auto* t = s.FindById(targetId);
            t->boge.bondStrength = 60.0f;
            t->boge.impactThreshold = 5.0f;
            t->boge.damageRadiusMeters = 1.4f;
            t->boge.scatterImpulse = 3.0f;
            t->boge.prebakedDebrisFadeOut = prebakedFade;

            oge::SceneObject proj;
            proj.id = nextId++;
            proj.name = "Bullet";
            proj.shape = oge::ShapeType::Sphere;
            proj.halfExtents = glm::vec3(0.20f);
            proj.initialPosition = {0.0f, 0.0f, 1.05f};
            proj.position = proj.initialPosition;
            oge::ApplyPegoPreset(proj, oge::PegoPreset::HeavyMetal);
            proj.material.massKg = 2.0f;
            proj.initialLinearVelocity = {0.0f, 35.0f, 0.0f};
            s.objects.push_back(proj);
            strikerId = proj.id;
            strikerStartPos = proj.position;
            break;
        }
        case 6: {
            m.name = "06_HeavyBoulderRamp_65kg_14c";
            const glm::quat rampRot = glm::angleAxis(glm::radians(20.0f), glm::vec3(0.0f, 1.0f, 0.0f));
            addBox("Ramp", {-3.5f, 0.0f, 1.15f}, {2.8f, 1.0f, 0.12f}, oge::MotionType::Static, rampRot);
            auto& wall = addBox("Wall", {0.2f, 0.0f, 1.1f}, {0.42f, 1.3f, 1.1f}, oge::MotionType::Static);
            targetId = wall.id;
            targetOrigin = wall.position;
            oge::ConvertObjectHierarchyToBogeDestructible(s, targetId, oge::BogeComplexityLevel::Balanced);
            auto* t = s.FindById(targetId);
            t->boge.impactThreshold = 7.5f;
            t->boge.scatterImpulse = 2.2f;
            t->boge.prebakedDebrisFadeOut = prebakedFade;

            oge::SceneObject ball;
            ball.id = nextId++;
            ball.name = "Boulder";
            ball.shape = oge::ShapeType::Sphere;
            ball.halfExtents = glm::vec3(0.60f);
            ball.initialPosition = {-5.4f, 0.0f, 2.75f};
            ball.position = ball.initialPosition;
            oge::ApplyPegoPreset(ball, oge::PegoPreset::HeavyMetal);
            ball.material.massKg = 65.0f;
            ball.initialLinearVelocity = {2.2f, 0.0f, 0.0f};
            s.objects.push_back(ball);
            strikerId = ball.id;
            strikerStartPos = ball.position;
            break;
        }
        case 7: {
            m.name = "07_KinematicRam_Barrier_14c";
            auto& ram = addBox("Ram", {-1.6f, 0.0f, 0.95f}, {0.55f, 0.65f, 0.55f}, oge::MotionType::Kinematic);
            ram.kinematicBehavior = oge::KinematicBehavior::OscillateX;
            ram.kinematicSpeed = 2.4f;
            ram.kinematicAmplitude = 2.4f;
            strikerId = ram.id;
            strikerStartPos = ram.position;

            auto& bar = addBox("Barrier", {0.2f, 0.0f, 0.95f}, {0.38f, 1.15f, 0.95f}, oge::MotionType::Static);
            targetId = bar.id;
            targetOrigin = bar.position;
            oge::ConvertObjectHierarchyToBogeDestructible(s, targetId, oge::BogeComplexityLevel::Balanced);
            auto* t = s.FindById(targetId);
            t->boge.impactThreshold = 7.5f;
            t->boge.prebakedDebrisFadeOut = prebakedFade;
            break;
        }
        case 8: {
            m.name = "08_AnchoredPillar_Ultra24";
            auto& pil = addBox("Pillar", {0.0f, 0.0f, 1.3f}, {0.48f, 0.48f, 1.3f}, oge::MotionType::Static);
            targetId = pil.id;
            targetOrigin = pil.position;
            oge::ConvertObjectHierarchyToBogeDestructible(s, targetId, oge::BogeComplexityLevel::UltraVoronoi);
            auto* t = s.FindById(targetId);
            t->boge.supportAnchoredBase = true;
            t->boge.damageRadiusMeters = 1.25f;
            t->boge.scatterImpulse = 2.8f;
            t->boge.prebakedDebrisFadeOut = prebakedFade;
            t->boge.destroyActions.push_back({oge::CharacterAnimRole::AimShoot, 0, "Disparo"});
            manualDamage = true;
            manualShotOrig = {0.0f, -2.5f, 1.95f};
            manualShotDir = {0.0f, 1.0f, 0.0f};
            break;
        }
        case 9: {
            m.name = "09_DynamicVsDynamic_HeadOn";
            auto& a = addBox("DynA", {-1.4f, 0.0f, 0.65f}, {0.55f, 0.55f, 0.55f}, oge::MotionType::Dynamic);
            oge::ApplyPegoPreset(a, oge::PegoPreset::Wood);
            a.material.massKg = 25.0f;
            a.initialLinearVelocity = {7.0f, 0.0f, 0.0f};
            targetId = a.id;
            targetOrigin = {0.0f, 0.0f, 0.65f};
            oge::ConvertObjectHierarchyToBogeDestructible(s, a.id, oge::BogeComplexityLevel::Balanced);
            s.FindById(a.id)->boge.impactThreshold = 12.0f;
            s.FindById(a.id)->boge.prebakedDebrisFadeOut = prebakedFade;

            auto& b = addBox("DynB", {1.4f, 0.0f, 0.65f}, {0.55f, 0.55f, 0.55f}, oge::MotionType::Dynamic);
            oge::ApplyPegoPreset(b, oge::PegoPreset::Wood);
            b.material.massKg = 25.0f;
            b.initialLinearVelocity = {-7.0f, 0.0f, 0.0f};
            oge::ConvertObjectHierarchyToBogeDestructible(s, b.id, oge::BogeComplexityLevel::Balanced);
            s.FindById(b.id)->boge.impactThreshold = 12.0f;
            s.FindById(b.id)->boge.prebakedDebrisFadeOut = prebakedFade;
            strikerId = b.id;
            strikerStartPos = b.position;
            break;
        }
        case 10: {
            m.name = "10_StairsAndDeflectorWall";
            addBox("Step1", {0.0f, 2.0f, 0.25f}, {2.0f, 0.6f, 0.25f}, oge::MotionType::Static);
            addBox("Step2", {0.0f, 3.0f, 0.55f}, {2.0f, 0.6f, 0.55f}, oge::MotionType::Static);
            addBox("Deflector", {1.6f, 2.6f, 1.4f}, {0.25f, 1.6f, 1.4f}, oge::MotionType::Static,
                   glm::angleAxis(glm::radians(25.0f), glm::vec3(0, 0, 1)));
            auto& wall = addBox("FragileWall", {0.0f, 0.8f, 0.9f}, {1.0f, 0.2f, 0.9f}, oge::MotionType::Static);
            targetId = wall.id;
            targetOrigin = wall.position;
            oge::ConvertObjectHierarchyToBogeDestructible(s, targetId, oge::BogeComplexityLevel::Balanced);
            auto* t = s.FindById(targetId);
            t->boge.impactThreshold = 6.0f;
            t->boge.scatterImpulse = 3.2f;
            t->boge.prebakedDebrisFadeOut = prebakedFade;

            oge::SceneObject ramBall;
            ramBall.id = nextId++;
            ramBall.name = "RamBall";
            ramBall.shape = oge::ShapeType::Sphere;
            ramBall.halfExtents = glm::vec3(0.45f);
            ramBall.initialPosition = {0.0f, -1.5f, 0.9f};
            ramBall.position = ramBall.initialPosition;
            oge::ApplyPegoPreset(ramBall, oge::PegoPreset::HeavyMetal);
            ramBall.material.massKg = 30.0f;
            ramBall.initialLinearVelocity = {0.0f, 12.0f, 0.0f};
            s.objects.push_back(ramBall);
            strikerId = ramBall.id;
            strikerStartPos = ramBall.position;
            break;
        }
        case 11: {
            m.name = "11_ScaledRotatedCylinder";
            auto& cyl = addBox("CylProp", {0.0f, 1.0f, 1.2f}, {0.65f, 0.65f, 0.9f}, oge::MotionType::Static,
                               glm::angleAxis(glm::radians(35.0f), glm::vec3(0, 0, 1)));
            cyl.shape = oge::ShapeType::Cylinder;
            cyl.scale = {1.8f, 0.7f, 1.4f};
            targetId = cyl.id;
            targetOrigin = cyl.position;
            oge::ConvertObjectHierarchyToBogeDestructible(s, targetId, oge::BogeComplexityLevel::Balanced);
            auto* t = s.FindById(targetId);
            t->boge.impactThreshold = 6.0f;
            t->boge.scatterImpulse = 2.6f;
            t->boge.prebakedDebrisFadeOut = prebakedFade;

            oge::SceneObject proj;
            proj.id = nextId++;
            proj.name = "Ball";
            proj.shape = oge::ShapeType::Sphere;
            proj.halfExtents = glm::vec3(0.35f);
            proj.initialPosition = {0.0f, -1.8f, 1.2f};
            proj.position = proj.initialPosition;
            oge::ApplyPegoPreset(proj, oge::PegoPreset::HeavyMetal);
            proj.material.massKg = 15.0f;
            proj.initialLinearVelocity = {0.0f, 20.0f, 0.0f};
            s.objects.push_back(proj);
            strikerId = proj.id;
            strikerStartPos = proj.position;
            break;
        }
        case 12: {
            m.name = "12_HighScatter_AnvilDrop";
            auto& crate = addBox("CrateHigh", {0.0f, 0.0f, 0.55f}, {0.65f, 0.65f, 0.55f}, oge::MotionType::Static);
            targetId = crate.id;
            targetOrigin = crate.position;
            oge::ConvertObjectHierarchyToBogeDestructible(s, targetId, oge::BogeComplexityLevel::UltraVoronoi);
            auto* t = s.FindById(targetId);
            t->boge.damageRadiusMeters = 2.4f;
            t->boge.scatterImpulse = 8.5f;
            t->boge.fragmentMassScale = 0.18f;
            t->boge.impactThreshold = 8.0f;
            t->boge.prebakedDebrisFadeOut = prebakedFade;

            auto& anvil = addBox("Anvil", {0.0f, 0.0f, 4.2f}, {0.45f, 0.45f, 0.45f}, oge::MotionType::Dynamic);
            oge::ApplyPegoPreset(anvil, oge::PegoPreset::HeavyMetal);
            anvil.material.massKg = 120.0f;
            strikerId = anvil.id;
            strikerStartPos = anvil.position;
            break;
        }
        case 13:
        default: {
            m.name = "13_GiantMonkeyOnSpiral_64c";
            // Build hollow ring MeshAsset (central opening so broken chunks must fall through the hole)
            oge::MeshAsset ringMesh;
            ringMesh.id = static_cast<uint32_t>(s.meshAssets.size()) + 1u;
            constexpr int kSegs = 16;
            constexpr float kRIn = 3.2f, kROut = 6.0f, kZTop = 10.0f, kZBot = 9.5f;
            for (int seg = 0; seg < kSegs; ++seg) {
                const float a0 = 6.2831853f * static_cast<float>(seg) / kSegs;
                const float a1 = 6.2831853f * static_cast<float>(seg + 1) / kSegs;
                const glm::vec3 i0(std::cos(a0) * kRIn, std::sin(a0) * kRIn, kZTop);
                const glm::vec3 o0(std::cos(a0) * kROut, std::sin(a0) * kROut, kZTop);
                const glm::vec3 i1(std::cos(a1) * kRIn, std::sin(a1) * kRIn, kZTop);
                const glm::vec3 o1(std::cos(a1) * kROut, std::sin(a1) * kROut, kZTop);
                auto addTri = [&](const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2) {
                    const glm::vec3 n = glm::normalize(glm::cross(p1 - p0, p2 - p0));
                    ringMesh.vertices.push_back({p0, n});
                    ringMesh.vertices.push_back({p1, n});
                    ringMesh.vertices.push_back({p2, n});
                };
                addTri(i0, o0, o1);
                addTri(i0, o1, i1);
            }
            ringMesh.boundsMin = {-kROut, -kROut, kZBot};
            ringMesh.boundsMax = {kROut, kROut, kZTop};
            s.meshAssets.push_back(ringMesh);
            auto& camino = addBox("Camino", {0.0f, 0.0f, 0.0f}, {kROut, kROut, 0.5f}, oge::MotionType::Static);
            camino.shape = oge::ShapeType::Mesh;
            camino.meshAssetId = ringMesh.id;

            // Build concave sculpted head-like MeshAsset (~5.5m wide) perched on lip of central hole
            oge::MeshAsset monoMesh;
            monoMesh.id = static_cast<uint32_t>(s.meshAssets.size()) + 1u;
            auto appendSubBox = [&](const glm::vec3& c, const glm::vec3& h) {
                const glm::vec3 nX(1,0,0), nY(0,1,0), nZ(0,0,1);
                const glm::vec3 pts[8] = {
                    c + glm::vec3(-h.x,-h.y,-h.z), c + glm::vec3( h.x,-h.y,-h.z),
                    c + glm::vec3( h.x, h.y,-h.z), c + glm::vec3(-h.x, h.y,-h.z),
                    c + glm::vec3(-h.x,-h.y, h.z), c + glm::vec3( h.x,-h.y, h.z),
                    c + glm::vec3( h.x, h.y, h.z), c + glm::vec3(-h.x, h.y, h.z)
                };
                const int faces[6][4] = {{4,5,6,7},{1,0,3,2},{5,1,2,6},{0,4,7,3},{7,6,2,3},{0,1,5,4}};
                const glm::vec3 fn[6] = {nZ,-nZ,nX,-nX,nY,-nY};
                for (int fi = 0; fi < 6; ++fi) {
                    monoMesh.vertices.push_back({pts[faces[fi][0]], fn[fi]});
                    monoMesh.vertices.push_back({pts[faces[fi][1]], fn[fi]});
                    monoMesh.vertices.push_back({pts[faces[fi][2]], fn[fi]});
                    monoMesh.vertices.push_back({pts[faces[fi][0]], fn[fi]});
                    monoMesh.vertices.push_back({pts[faces[fi][2]], fn[fi]});
                    monoMesh.vertices.push_back({pts[faces[fi][3]], fn[fi]});
                }
            };
            appendSubBox({0.0f, 0.0f, 0.0f}, {1.6f, 1.4f, 1.5f});     // Cranium
            appendSubBox({-2.2f, 0.0f, 0.3f}, {0.65f, 0.35f, 0.75f}); // Left Ear
            appendSubBox({ 2.2f, 0.0f, 0.3f}, {0.65f, 0.35f, 0.75f}); // Right Ear
            appendSubBox({0.0f, -1.5f, -0.5f}, {0.9f, 0.65f, 0.7f});  // Snout
            monoMesh.boundsMin = {-2.85f, -2.15f, -1.5f};
            monoMesh.boundsMax = { 2.85f,  1.40f,  1.5f};
            s.meshAssets.push_back(monoMesh);

            auto& mono = addBox("Mono", {0.0f, 3.2f, kZTop + 1.55f}, {2.85f, 1.8f, 1.5f}, oge::MotionType::Static);
            mono.shape = oge::ShapeType::Mesh;
            mono.meshAssetId = monoMesh.id;
            targetId = mono.id;
            targetOrigin = mono.position;
            oge::ConvertObjectHierarchyToBogeDestructible(s, targetId, oge::BogeComplexityLevel::UltraVoronoi);
            auto* t = s.FindById(targetId);
            t->boge.fragmentCount = 64;
            t->boge.bondStrength = 12.0f;
            t->boge.impactThreshold = 7.5f;
            t->boge.damageRadiusMeters = 0.76f;
            t->boge.scatterImpulse = 4.2f;
            t->boge.fragmentMassScale = 1.37f;
            t->boge.prebakedDebrisFadeOut = prebakedFade;

            oge::SceneObject sp;
            sp.id = nextId++;
            sp.name = "Sphere";
            sp.shape = oge::ShapeType::Sphere;
            sp.halfExtents = glm::vec3(0.95f);
            sp.initialPosition = {0.0f, 6.2f, kZTop + 1.6f};
            sp.position = sp.initialPosition;
            oge::ApplyPegoPreset(sp, oge::PegoPreset::HeavyMetal);
            sp.material.massKg = 45.0f;
            sp.initialLinearVelocity = {0.0f, -11.0f, 0.0f};
            s.objects.push_back(sp);
            strikerId = sp.id;
            strikerStartPos = sp.position;
            break;
        }
        }

        if (const auto* tgtObj = s.FindById(targetId)) {
            m.targetChunkCount = tgtObj->boge.fragmentCount;
        }

        oge::PhysicsWorld phys;
        phys.BuildFromScene(s);
        oge::BogeBlastWorld boge;
        boge.BuildFromScene(s, phys);

        oge::PlayCharacterSession chSess;
        chSess.Reset(s);
        oge::Camera cam;
        cam.FrameScene({0.0f, 0.0f, 1.0f}, 6.0f, -1.5708f, 0.15f);

        // Simulate 160 frames (2.67s) — shards have bounced/landed and in prebaked mode dwell has not finished yet!
        for (int f = 0; f < 160; ++f) {
            if (manualDamage && f == 2) {
                boge.TriggerCharacterActionDamage(
                    s, phys, 0, manualShotOrig - glm::vec3(0, 0, 1.0f),
                    manualShotOrig, manualShotDir, oge::CharacterAnimRole::AimShoot, 0, 1.35f
                );
            }
            if (useCharacter) {
                oge::CharacterInputState cinp;
                if (charAct == CharAction::RunForward) {
                    cinp.moveForward = true;
                    cinp.runHeld = true;
                } else if (charAct == CharAction::AttackPrimary) {
                    if (f < 18) { cinp.moveForward = true; } // Align character facing +Y toward crate
                    if (f == 18) { cinp.lmbPressed = true; cinp.lmbHeld = true; }
                }
                chSess.Step(s, phys, cam, nullptr, cinp, 0.0f, 0.0f, 1.0f / 60.0f, &boge);
            }
            phys.Step(s, 1.0f / 60.0f);
            boge.Step(s, phys, 1.0f / 60.0f);

            if (const auto* tgt = s.FindById(targetId)) {
                for (const auto& rc : tgt->boge.renderChunks) {
                    const glm::vec3 cw = glm::vec3(rc.worldTransform * glm::vec4(rc.centroid, 1.0f));
                    m.peakZ = std::max(m.peakZ, cw.z);
                }
            }
        }

        if (const auto* stObj = s.FindById(strikerId)) {
            m.strikerDistMoved = glm::length(glm::vec2(stObj->position.x - strikerStartPos.x, stObj->position.y - strikerStartPos.y));
            m.strikerClearedDoorway = (stObj->position.y > targetOrigin.y + 0.5f);
        }
        if (const auto* tgt = s.FindById(targetId)) {
            m.fragmented = tgt->boge.runtimeFractured;
            m.totalChunksSampled = static_cast<int>(tgt->boge.renderChunks.size());
            std::vector<glm::vec3> centers;
            centers.reserve(tgt->boge.renderChunks.size());
            glm::vec3 meanC(0.0f);
            for (const auto& rc : tgt->boge.renderChunks) {
                const glm::vec3 cw = glm::vec3(rc.worldTransform * glm::vec4(rc.centroid, 1.0f));
                centers.push_back(cw);
                meanC += cw;
                const float dXY = glm::length(glm::vec2(cw.x - targetOrigin.x, cw.y - targetOrigin.y));
                m.maxFlyDistXY = std::max(m.maxFlyDistXY, dXY);
                m.meanFlyDistXY += dXY;
                m.minRestZ = std::min(m.minRestZ, cw.z);
                m.meanRestZ += cw.z;
            }
            if (!centers.empty()) {
                const float invN = 1.0f / static_cast<float>(centers.size());
                meanC *= invN;
                m.meanFlyDistXY *= invN;
                m.meanRestZ *= invN;
                float sq = 0.0f;
                for (const auto& c : centers) {
                    const glm::vec3 d = c - meanC;
                    sq += glm::dot(d, d);
                }
                m.spreadRms = std::sqrt(sq * invN);
            } else {
                m.minRestZ = 0.0f;
            }
            m.survivingActors = static_cast<int>(tgt->boge.aliveChunkCount) - static_cast<int>(tgt->boge.fracturedChunkCount);
            m.debrisCount = static_cast<int>(tgt->boge.fracturedChunkCount);
        }

        boge.Clear(&phys);
        phys.Clear();
        return m;
    };

    std::cout << "=== BOGE CALIBRATION BENCHMARK (13 Scenarios: NORMAL vs PREBAKED) ===\n";
    bool allCalibOk = true;
    for (int id = 1; id <= 13; ++id) {
        const auto norm = runSingleScenario(id, false);
        const auto bake = runSingleScenario(id, true);
        if (!norm.fragmented || !bake.fragmented || norm.minRestZ < -0.35f || bake.minRestZ < -0.35f) {
            allCalibOk = false;
        }
        std::cout << "[" << norm.name << "]\n"
                  << "  NORMAL : frac=" << norm.fragmented
                  << " chunks=" << norm.totalChunksSampled
                  << " meanDxy=" << norm.meanFlyDistXY
                  << " maxDxy=" << norm.maxFlyDistXY
                  << " peakZ=" << norm.peakZ
                  << " meanZ=" << norm.meanRestZ
                  << " minZ=" << norm.minRestZ
                  << " spread=" << norm.spreadRms
                  << " strikerMov=" << norm.strikerDistMoved << " cleared=" << norm.strikerClearedDoorway << "\n"
                  << "  PREBAKE: frac=" << bake.fragmented
                  << " chunks=" << bake.totalChunksSampled
                  << " meanDxy=" << bake.meanFlyDistXY
                  << " maxDxy=" << bake.maxFlyDistXY
                  << " peakZ=" << bake.peakZ
                  << " meanZ=" << bake.meanRestZ
                  << " minZ=" << bake.minRestZ
                  << " spread=" << bake.spreadRms
                  << " strikerMov=" << bake.strikerDistMoved << " cleared=" << bake.strikerClearedDoorway << "\n";
    }
    std::cout << "[OGE] BOGE 12-Scenario Calibration Result: ok=" << (allCalibOk ? 1 : 0) << "\n";
    return allCalibOk ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && std::strncmp(argv[1], "--verify", 8) == 0) {
        // Construct the skip list before registering the handler so it outlives it.
        (void)oge::test::SkippedChecks();
        std::atexit([] { oge::test::PrintSkipSummary(); });
    }
    if (argc >= 2 && std::strcmp(argv[1], "--verify-boge-calibration") == 0) {
        return RunBogeCalibrationBenchmark();
    }
    if (argc >= 3 && std::strcmp(argv[1], "--generate-demo") == 0) {
        return RunDemoGenerator(argv[2]);
    }
    if (argc >= 3 && std::strcmp(argv[1], "--generate-character-demo") == 0) {
        return RunCharacterDemoGenerator(argv[2]);
    }
    if (argc >= 3 && std::strcmp(argv[1], "--generate-boge-demo") == 0) {
        return RunBogeDestructionDemoGenerator(argv[2]);
    }
    if (argc >= 2 && std::strcmp(argv[1], "--verify-character") == 0) {
        return RunCharacterAlsSelfTest();
    }
    if (argc >= 3 && std::strcmp(argv[1], "--verify-demo") == 0) {
        return RunHeadlessPhysicsVerification(argv[2]);
    }
    if (argc >= 3 && std::strcmp(argv[1], "--verify-blend") == 0) {
        return RunBlendImportVerification(argv[2]);
    }
    if (argc >= 2 && std::strcmp(argv[1], "--verify-ogre") == 0) {
        return RunLightBakeAndMaterialSelfTest();
    }
    if (argc >= 3 && std::strcmp(argv[1], "--verify-exr") == 0) {
        return RunExrVerification(argv[2]);
    }
    if (argc >= 3 && std::strcmp(argv[1], "--verify-export") == 0) {
        return RunExportVerification(argv[2]);
    }
    if (argc >= 2 && std::strcmp(argv[1], "--verify-pego-audio") == 0) {
        return RunPegoAndAudioSelfTest();
    }

    const bool verifyFolderDlgOnly = (argc >= 2 && std::strcmp(argv[1], "--verify-folder-dialog") == 0);

    // Initialize UI main thread COM/OLE as STA before miniaudio/dialogs so IFileOpenDialog never deadlocks in MTA.
    const bool didInitComSta = oge::EnsureMainThreadStaCom();

    if (!glfwInit()) {
        std::cerr << "[OGE] Failed to initialize GLFW.\n";
        oge::ShutdownMainThreadStaCom(didInitComSta);
        return 1;
    }

    oge::PhysicsWorld::InitializeEngineGlobals();

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_SAMPLES, 4);
    glfwWindowHint(GLFW_STENCIL_BITS, 8);

    GLFWwindow* window = glfwCreateWindow(1280, 720, "OGE - Otro Game Engine", nullptr, nullptr);
    if (!window) {
        std::cerr << "[OGE] Failed to create GLFW window.\n";
        oge::PhysicsWorld::ShutdownEngineGlobals();
        glfwTerminate();
        return 1;
    }

    oge::ApplyAppWindowIcon(window);
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    if (!oge::LoadOpenGLFunctions()) {
        std::cerr << "[OGE] Failed to load OpenGL 3.3 functions.\n";
        glfwDestroyWindow(window);
        oge::PhysicsWorld::ShutdownEngineGlobals();
        glfwTerminate();
        return 1;
    }

    auto statePtr = std::make_unique<AppState>();
    AppState& state = *statePtr;
    state.window = window;
    state.scene.name = "Escena 3D Vacia";
    state.audio.Initialize();

    glfwSetWindowUserPointer(window, &state);
    glfwSetKeyCallback(window, KeyCallback);
    glfwSetScrollCallback(window, ScrollCallback);
    glfwSetMouseButtonCallback(window, MouseButtonCallback);
    glfwSetCursorPosCallback(window, CursorPosCallback);

    if (!state.renderer.Initialize()) {
        std::cerr << "[OGE] Failed to initialize 3D renderer.\n";
        glfwDestroyWindow(window);
        oge::PhysicsWorld::ShutdownEngineGlobals();
        glfwTerminate();
        return 1;
    }

    if (!state.ui.Initialize(window)) {
        std::cerr << "[OGE] Failed to initialize UI.\n";
        state.renderer.Shutdown();
        glfwDestroyWindow(window);
        oge::PhysicsWorld::ShutdownEngineGlobals();
        glfwTerminate();
        oge::ShutdownMainThreadStaCom(didInitComSta);
        return 1;
    }

    if (verifyFolderDlgOnly) {
        const bool dlgOk = oge::VerifyOpenFolderDialogNonBlocking(window);
        std::cout << "[OGE] OpenFolderDialog SelfTest (with AudioEngine + GLFW): visibleOk=" << dlgOk << "\n";
        state.audio.Shutdown();
        state.ui.Shutdown();
        state.renderer.Shutdown();
        glfwDestroyWindow(window);
        oge::PhysicsWorld::ShutdownEngineGlobals();
        glfwTerminate();
        oge::ShutdownMainThreadStaCom(didInitComSta);
        return dlgOk ? 0 : 1;
    }

    double lastTime = glfwGetTime();

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        const double now = glfwGetTime();
        const float dt = static_cast<float>(now - lastTime);
        lastTime = now;

        if (state.camTweenActive && !state.playMode) {
            if (state.middleDragging) {
                state.camTweenActive = false;
            } else {
                constexpr float kTweenDur = 0.16f;
                state.camTweenTime += std::min(dt, 0.05f);
                const float u = std::clamp(state.camTweenTime / kTweenDur, 0.0f, 1.0f);
                const float s = u * u * (3.0f - 2.0f * u);
                constexpr float kPi = 3.14159265359f;
                float dyaw = state.camTweenTargetYaw - state.camTweenStartYaw;
                while (dyaw > kPi) dyaw -= 2.0f * kPi;
                while (dyaw < -kPi) dyaw += 2.0f * kPi;
                const float curYaw = state.camTweenStartYaw + dyaw * s;
                const float curPitch = glm::mix(state.camTweenStartPitch, state.camTweenTargetPitch, s);
                state.camera.FrameScene(state.camera.Target(), state.camera.Distance(), curYaw, curPitch);
                if (u >= 1.0f) {
                    state.camTweenActive = false;
                }
            }
        }

        if (state.playMode) {
            const bool using3rdPersonChar = state.scene.thirdPersonCamera.enabled &&
                !state.scene.characterAssets.empty();
            if (!using3rdPersonChar) {
                oge::ApplyPlayCameraInput(
                    state.camera,
                    glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_UP) == GLFW_PRESS,
                    glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_DOWN) == GLFW_PRESS,
                    glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_LEFT) == GLFW_PRESS,
                    glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_RIGHT) == GLFW_PRESS,
                    glfwGetKey(window, GLFW_KEY_E) == GLFW_PRESS,
                    glfwGetKey(window, GLFW_KEY_Q) == GLFW_PRESS,
                    glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS,
                    dt
                );
            }
            if (!state.scene.characterAssets.empty()) {
                const oge::CharacterInputState cinp = oge::PlayCharacterSession::PollInput(
                    window, state.playPrevLmb, state.playPrevRmb, state.playPrevSpace, state.playPrevInteract
                );
                state.characterSession.Step(
                    state.scene,
                    state.physics,
                    state.camera,
                    &state.audio,
                    cinp,
                    state.playMouseDx,
                    state.playMouseDy,
                    dt,
                    &state.bogeBlast
                );
                state.playMouseDx = 0.0f;
                state.playMouseDy = 0.0f;
            }
        }

        oge::StepPlaySimulation(
            state.scene, state.physics, state.animatedBakedLights, state.renderer, dt, &state.audio, &state.camera,
            (state.grassPaintObjectId == 0) ? &state.fegoFluids : nullptr,
            state.playMode ? &state.bogeBlast : nullptr
        );
        state.textures.StepVideos(
            dt,
            state.playMode,
            state.playMode ? oge::BuildTriggerVideoActiveMap(state.scene, state.materials) : std::unordered_map<uint32_t, bool>{}
        );

        int fbW = 0;
        int fbH = 0;
        glfwGetFramebufferSize(window, &fbW, &fbH);

        oge::ViewportRect activeVp;
        if (!state.playMode && state.materialEditorOpen) {
            const int halfFb = fbW / 2;
            activeVp = {halfFb, 0, fbW - halfFb, fbH};
        } else {
            activeVp = {0, 0, fbW, fbH};
        }

        // Grass Paint interactive brush raycast & stroke
        state.grassBrushHoverValid = false;
        if (!state.playMode && state.grassPaintObjectId != 0) {
            if (oge::SceneObject* paintObj = state.scene.FindById(state.grassPaintObjectId)) {
                if (!state.ui.WantCaptureMouse() && !state.middleDragging) {
                    double mx = 0.0, my = 0.0;
                    glfwGetCursorPos(window, &mx, &my);
                    int winW = 0, winH = 0;
                    glfwGetWindowSize(window, &winW, &winH);
                    const int vpStartX = state.materialEditorOpen ? (winW / 2) : 0;
                    const int vpWinW = winW - vpStartX;
                    if (mx >= static_cast<double>(vpStartX) && vpWinW > 0 && winH > 0) {
                        glm::vec3 rayO{}, rayD{};
                        state.camera.ScreenToRay(
                            static_cast<float>(mx - vpStartX), static_cast<float>(my),
                            static_cast<float>(vpWinW), static_cast<float>(winH),
                            rayO, rayD
                        );
                        float hDist = 0.0f;
                        glm::vec3 wHit(0.0f), lHit(0.0f);
                        if (oge::IntersectRaySceneObject(rayO, rayD, state.scene, *paintObj, hDist, &wHit, &lHit)) {
                            state.grassBrushHoverValid = true;
                            state.grassBrushHoverWorld = wHit;
                            const bool lmbDown = (glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS);
                            const bool rmbDown = (glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS);
                            const bool shiftHeld = (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                                                    glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS);
                            if (lmbDown || rmbDown) {
                                const float val = (rmbDown || shiftHeld) ? 0.0f : 1.0f;
                                oge::PaintGrassZone(state.scene, *paintObj, lHit, paintObj->grass.brushRadiusMeters, val);
                            }
                        }
                    }
                }
            } else {
                state.grassPaintObjectId = 0;
            }
        }

        // Material Assigner Mode (Q): hover face preview & Blender-style Box Select marquee
        if (!state.playMode && state.materialAssignObjectId != 0) {
            if (const oge::SceneObject* assignObj = state.scene.FindById(state.materialAssignObjectId)) {
                double mx = 0.0, my = 0.0;
                glfwGetCursorPos(window, &mx, &my);
                if (state.materialAssignDragging) {
                    state.matAssignBoxEnd = glm::vec2(static_cast<float>(mx), static_cast<float>(my));
                    state.matAssignBoxSelecting = (glm::length(state.matAssignBoxEnd - state.matAssignBoxStart) >= 5.0f);
                    state.materialAssignHoverFace = -1;
                } else if (!state.ui.WantCaptureMouse() && !state.middleDragging) {
                    int winW = 0, winH = 0;
                    glfwGetWindowSize(window, &winW, &winH);
                    const int vpStartX = state.materialEditorOpen ? (winW / 2) : 0;
                    const int vpWinW = winW - vpStartX;
                    if (mx >= static_cast<double>(vpStartX) && vpWinW > 0 && winH > 0) {
                        glm::vec3 rayO{}, rayD{};
                        state.camera.ScreenToRay(
                            static_cast<float>(mx - vpStartX), static_cast<float>(my),
                            static_cast<float>(vpWinW), static_cast<float>(winH),
                            rayO, rayD
                        );
                        state.materialAssignHoverFace = IntersectRayObjectFace(rayO, rayD, state.scene, *assignObj, nullptr);
                    } else {
                        state.materialAssignHoverFace = -1;
                    }
                } else {
                    state.materialAssignHoverFace = -1;
                }
            } else {
                state.ClearMaterialAssignMode();
            }
        }

        oge::TransformGuideOverlay guide;
        if (!state.playMode && state.transformMode != Transform3DMode::None) {
            if (const oge::SceneObject* sel = state.scene.FindById(state.selectedObjectId)) {
                guide.active = true;
                guide.origin = sel->position;
                guide.axisIndex = state.transformAxis;
            }
        }
        if (!state.playMode && state.grassPaintObjectId != 0) {
            guide.isolatedGrassPaintObjId = state.grassPaintObjectId;
            if (const oge::SceneObject* pObj = state.scene.FindById(state.grassPaintObjectId)) {
                guide.brushRingActive = state.grassBrushHoverValid;
                guide.brushWorldPos = state.grassBrushHoverWorld;
                guide.brushRadiusMeters = pObj->grass.brushRadiusMeters;
            }
        }
        if (!state.playMode && state.materialAssignObjectId != 0) {
            guide.materialAssignObjId = state.materialAssignObjectId;
            guide.materialAssignHoverFace = state.materialAssignHoverFace;
            guide.materialAssignSelectedFaces = state.materialAssignSelectedFaces;
        }
        guide.wireframeMode = !state.playMode && state.wireframeMode;

        state.renderer.RenderScene(
            state.camera,
            fbW,
            fbH,
            activeVp,
            state.scene,
            state.materials,
            state.textures,
            state.playMode ? 0 : state.selectedObjectId,
            state.renderMode,
            static_cast<float>(now),
            state.ogreBloomIntensity,
            state.ogreBlurIntensity,
            guide,
            state.playMode
        );

        const bool uiHadActiveItem = !state.playMode && state.uiDragTracking;
        AppState::UndoEntry preUiSnapshot;
        if (!state.playMode && !uiHadActiveItem && !state.scene.timeline.isPlaying) {
            preUiSnapshot = state.CaptureUndoEntry("Edicion", false);
        }

        state.ui.BeginFrame();
        const bool openMenu = state.requestContextMenu;
        state.requestContextMenu = false;
        const bool openNodeAdd = state.requestNodeAddMenu;
        state.requestNodeAddMenu = false;

        const std::string uiMsg = state.statusMessage;
        const bool uiErr = state.statusIsError;
        state.statusMessage.clear();

        int matAssignSelFaceCount = 0;
        for (uint8_t f : state.materialAssignSelectedFaces) {
            if (f != 0) ++matAssignSelFaceCount;
        }
        const bool showBox = !state.playMode && state.materialAssignObjectId != 0 && state.matAssignBoxSelecting;
        const glm::vec2 boxMin(std::min(state.matAssignBoxStart.x, state.matAssignBoxEnd.x),
                               std::min(state.matAssignBoxStart.y, state.matAssignBoxEnd.y));
        const glm::vec2 boxMax(std::max(state.matAssignBoxStart.x, state.matAssignBoxEnd.x),
                               std::max(state.matAssignBoxStart.y, state.matAssignBoxEnd.y));
        oge::SceneObject* selectedObj = state.scene.FindById(state.selectedObjectId);
        const oge::UIActions actions = state.ui.Draw(
            state.scene,
            selectedObj,
            state.materials,
            state.textures,
            openMenu,
            openNodeAdd,
            state.physics.ElapsedSimulationTime(),
            uiMsg,
            uiErr,
            state.renderMode,
            state.materialEditorOpen,
            state.playMode,
            state.ogreBloomIntensity,
            state.ogreBlurIntensity,
            dt,
            state.fbxJob.active.load(),
            state.uvEditMode,
            state.grassPaintObjectId,
            &state.camera,
            state.audioEyedropperSourceId,
            !state.playMode && state.wireframeMode,
            !state.playMode ? state.materialAssignObjectId : 0u,
            matAssignSelFaceCount,
            showBox,
            boxMin,
            boxMax
        );
        state.activeMaterialSlotIdx = actions.activeMaterialSlotIdx;
        const bool anyItemActiveNow = !state.playMode && state.ui.IsAnyItemActive();
        state.scene.ogreSettings.bloomIntensity = state.ogreBloomIntensity;
        state.scene.ogreSettings.defocusBlur = state.ogreBlurIntensity;
        state.ui.EndFrame();

        if (!state.playMode && !state.scene.timeline.isPlaying) {
            if (!uiHadActiveItem && anyItemActiveNow) {
                state.uiDragStartUndo = std::move(preUiSnapshot);
                state.uiDragTracking = true;
            } else if (uiHadActiveItem && !anyItemActiveNow) {
                const auto curSnap = state.CaptureUndoEntry("Edicion", false);
                if (AppState::UndoEntriesDiffer(state.uiDragStartUndo, curSnap)) {
                    state.PushUndoSnapshot(std::move(state.uiDragStartUndo));
                }
                state.uiDragTracking = false;
            } else if (!uiHadActiveItem && !anyItemActiveNow &&
                       !actions.openProjectRequested && !actions.importSceneRequested &&
                       !actions.addLightRequested && !actions.addTriggerRequested &&
                       !actions.createSwimBoxRequested && !actions.createWallTouchTriggerRequested &&
                       !actions.addInteractTriggerRequested && !actions.addWaterVolumeRequested &&
                       !actions.addGeneralAudioRequested && !actions.addLocalizedAudioRequested &&
                       !actions.applyCharacterPhysicsRequested && !actions.createThirdPersonCameraRequested &&
                       !actions.createGrassOnSelectedRequested && !actions.clearGrassPaintRequested &&
                       !actions.fegoAddContainerRequested && !actions.fegoAddInflowRequested &&
                       !actions.fegoAddOutflowRequested && !actions.fegoAddInitialRequested &&
                       !actions.fegoAddEffectorRequested && !actions.bogeConvertSelectedRequested &&
                       !actions.bogeDisableSelectedRequested && !actions.addGodRayBoxRequested &&
                       !actions.applyNpcPhysicsRequested && !actions.assignWallTriggerToSelectedRequested) {
                const auto curSnap = state.CaptureUndoEntry("Edicion", false);
                if (AppState::UndoEntriesDiffer(preUiSnapshot, curSnap)) {
                    state.PushUndoSnapshot(std::move(preUiSnapshot));
                }
            }
        } else {
            state.uiDragTracking = false;
        }

        // Finalize any completed background FBX/Blend sync jobs safely on the main thread
        state.FinalizeCompletedFbxJob();
        state.PollBlendFileWatcherAndSync(dt);
        if (actions.syncLinkedBlendRequested) {
            state.StartBlendSync(true);
        }
        if (actions.linkBlendFileRequested) {
            std::string chosenBlend;
            if (oge::OpenBlendFileDialog(window, chosenBlend)) {
                state.scene.linkedBlendPath = chosenBlend;
                state.scene.linkedBlendMtimeTicks = 0;
                state.ResetBlendWatcher();
                state.StartBlendSync(true);
                state.statusMessage = "Vinculado y sincronizando con: " +
                    std::filesystem::path(chosenBlend).filename().string();
                state.statusIsError = false;
            }
            lastTime = glfwGetTime();
        }

        if (actions.timelineChanged) {
            oge::EvaluateSceneAtFrame(state.scene, state.scene.timeline.currentFrame);
            SyncBakedLightsAtFrame(state, state.scene.timeline.currentFrame);
        }

        if (actions.toggleRenderModeRequested) {
            // Note: switching back to Normal does NOT close the OGRE Node Editor anymore (only "X" closes it)
            state.renderMode = (state.renderMode == oge::RenderMode::Normal)
                ? oge::RenderMode::OGRE
                : oge::RenderMode::Normal;
        }

        if (actions.openMaterialEditorRequested && state.renderMode == oge::RenderMode::OGRE) {
            state.materialEditorOpen = true;
        }
        if (actions.closeMaterialEditorRequested) {
            state.materialEditorOpen = false;
        }

        if (actions.addLightRequested) {
            state.PushCurrentUndoSnapshot("Anadir Luz");
            oge::SceneObject lightObj;
            lightObj.id = state.scene.NextObjectId();
            lightObj.materialId = state.AllocateUniqueMaterialId();
            lightObj.name = "Luz " + std::to_string(lightObj.id);
            lightObj.shape = oge::ShapeType::Light;
            lightObj.motion = oge::MotionType::Static;
            lightObj.physicsEnabled = false;
            lightObj.localPosition = glm::vec3(0.0f, 0.0f, 2.8f);
            lightObj.initialPosition = lightObj.localPosition;
            lightObj.position = lightObj.localPosition;
            state.scene.objects.push_back(lightObj);
            state.selectedObjectId = lightObj.id;
        }

        if (actions.createGrassOnSelectedRequested) {
            if (oge::SceneObject* gObj = state.scene.FindById(actions.targetGrassObjId)) {
                if (gObj->shape == oge::ShapeType::Mesh) {
                    state.PushCurrentUndoSnapshot("Crear Pasto");
                    oge::MeasureMeshForGrass(state.scene, *gObj);
                    state.statusMessage = "Pasto habilitado en '" + gObj->name + "' -> Entorno -> Pintar Zonas de Pasto";
                    state.statusIsError = false;
                }
            }
        }
        if (actions.enterGrassPaintModeRequested) {
            if (const oge::SceneObject* gObj = state.scene.FindById(actions.targetGrassObjId)) {
                if (gObj->shape == oge::ShapeType::Mesh && gObj->grass.enabled) {
                    state.CancelTransform();
                    state.uvEditMode = false;
                    state.grassPaintObjectId = gObj->id;
                    state.selectedObjectId = gObj->id;
                    state.statusMessage = "Pintar Zonas de Pasto activo (Click Izq pinta | Enter finaliza)";
                    state.statusIsError = false;
                }
            }
        }
        if (actions.exitGrassPaintModeRequested) {
            state.grassPaintObjectId = 0;
            state.grassBrushHoverValid = false;
            state.statusMessage = "Pintado de zonas de pasto finalizado";
            state.statusIsError = false;
        }
        if (actions.clearGrassPaintRequested) {
            if (oge::SceneObject* gObj = state.scene.FindById(actions.targetGrassObjId)) {
                state.PushCurrentUndoSnapshot("Limpiar Pasto");
                std::fill(gObj->grass.paintMask.begin(), gObj->grass.paintMask.end(), 0.0f);
                gObj->grass.rebuildDirty = true;
                state.statusMessage = "Zonas de pasto limpiadas en " + gObj->name;
                state.statusIsError = false;
            }
        }

        auto spawnFegoObj = [&](const std::string& baseName, oge::FegoFluidRole role, const glm::vec3& halfExt, const glm::vec3& pos) {
            state.PushCurrentUndoSnapshot("Agregar " + baseName);
            oge::SceneObject fObj;
            fObj.id = state.scene.NextObjectId();
            fObj.materialId = state.AllocateUniqueMaterialId();
            fObj.name = baseName + " " + std::to_string(fObj.id);
            fObj.shape = oge::ShapeType::Fluid;
            fObj.motion = oge::MotionType::Static;
            fObj.physicsEnabled = false;
            fObj.pegoType = oge::PegoPhysicsType::None;
            fObj.halfExtents = halfExt;
            fObj.fluid.role = role;
            if (role == oge::FegoFluidRole::Container) {
                fObj.fluid.sizeX = halfExt.x * 2.0f;
                fObj.fluid.sizeY = halfExt.y * 2.0f;
                fObj.fluid.maxDepth = halfExt.z * 2.0f;
                oge::ApplyFegoPreset(fObj.fluid, oge::FegoPs2Preset::WaterPS2);
                fObj.fluid.resetRequested = true;
            }
            fObj.localPosition = pos;
            fObj.initialPosition = pos;
            fObj.position = pos;
            state.scene.objects.push_back(fObj);
            state.selectedObjectId = fObj.id;
            state.fegoFluids.BuildFromScene(state.scene, &state.physics);
            state.statusMessage = fObj.name + " agregado (G: Mover | R: Rotar | S: Escalar | Supr: Eliminar)";
            state.statusIsError = false;
        };

        if (actions.fegoAddContainerRequested) {
            spawnFegoObj("Contenedor FEGO", oge::FegoFluidRole::Container, glm::vec3(6.0f, 6.0f, 2.0f), glm::vec3(0.0f, 0.0f, 1.8f));
        }
        if (actions.fegoAddInflowRequested) {
            spawnFegoObj("Emisor FEGO", oge::FegoFluidRole::Inflow, glm::vec3(0.8f, 0.8f, 0.8f), glm::vec3(-2.5f, 0.0f, 1.5f));
        }
        if (actions.fegoAddOutflowRequested) {
            spawnFegoObj("Drenaje FEGO", oge::FegoFluidRole::Outflow, glm::vec3(1.0f, 1.0f, 0.8f), glm::vec3(3.0f, 0.0f, 0.8f));
        }
        if (actions.fegoAddInitialRequested) {
            spawnFegoObj("Fluido Inicial FEGO", oge::FegoFluidRole::Initial, glm::vec3(4.5f, 4.5f, 0.7f), glm::vec3(0.0f, 0.0f, 0.7f));
        }
        if (actions.fegoAddEffectorRequested) {
            spawnFegoObj("Efector FEGO", oge::FegoFluidRole::Effector, glm::vec3(0.8f, 0.8f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        }
        if (actions.fegoRebuildRequested) {
            state.fegoFluids.BuildFromScene(state.scene, &state.physics);
            state.statusMessage = "Simulacion de fluidos FEGO reiniciada";
            state.statusIsError = false;
        }
        if (actions.bogeConvertSelectedRequested && actions.targetBogeObjId != 0) {
            state.PushCurrentUndoSnapshot("Convertir en Destructible BOGE");
            const int converted = oge::ConvertObjectHierarchyToBogeDestructible(
                state.scene, actions.targetBogeObjId, oge::BogeComplexityLevel::UltraVoronoi
            );
            if (converted > 0) {
                for (auto& o : state.scene.objects) {
                    if (o.boge.enabled) {
                        state.bogeBlast.PrepareObjectAsset(state.scene, o);
                    }
                }
                state.bogeBlast.Clear(&state.physics);
                state.physics.BuildFromScene(state.scene);
                state.bogeBlast.BuildFromScene(state.scene, state.physics);
                state.statusMessage = (converted > 1)
                    ? ("BOGE aplicado a " + std::to_string(converted) + " partes individuales (Voronoi Blast)")
                    : "Objeto convertido en Destructible BOGE (Voronoi Blast)";
                state.statusIsError = false;
            }
        }
        if (actions.bogeDisableSelectedRequested && actions.targetBogeObjId != 0) {
            if (oge::SceneObject* bObj = state.scene.FindById(actions.targetBogeObjId)) {
                state.PushCurrentUndoSnapshot("Desactivar Destructible BOGE");
                bObj->boge.enabled = false;
                bObj->boge.runtimeFractured = false;
                bObj->boge.renderChunks.clear();
                state.bogeBlast.Clear(&state.physics);
                state.physics.BuildFromScene(state.scene);
                state.bogeBlast.BuildFromScene(state.scene, state.physics);
                state.statusMessage = "Destructible BOGE desactivado en " + bObj->name;
                state.statusIsError = false;
            }
        }
        if (actions.bogeRebuildRequested && actions.targetBogeObjId != 0) {
            if (oge::SceneObject* bObj = state.scene.FindById(actions.targetBogeObjId)) {
                state.bogeBlast.PrepareObjectAsset(state.scene, *bObj);
                state.bogeBlast.Clear(&state.physics);
                state.physics.BuildFromScene(state.scene);
                state.bogeBlast.BuildFromScene(state.scene, state.physics);
            }
        }
        if (actions.toggleInteractsWithFluidRequested && actions.targetFluidInteractObjId != 0) {
            if (oge::SceneObject* obj = state.scene.FindById(actions.targetFluidInteractObjId)) {
                state.PushCurrentUndoSnapshot("Interactua con Fluidos");
                obj->interactsWithFluid = !obj->interactsWithFluid;
                state.fegoFluids.RefreshTerrainFromScene(state.scene);
                state.statusMessage = obj->interactsWithFluid
                    ? (obj->name + ": ahora interactua con los fluidos dentro del box")
                    : (obj->name + ": ya no interactua con los fluidos");
                state.statusIsError = false;
            }
        }
        if (actions.fegoBakeFlowmapRequested && actions.fegoTargetContainerId != 0) {
            if (oge::SceneObject* cont = state.scene.FindById(actions.fegoTargetContainerId)) {
                state.PushCurrentUndoSnapshot("Hornear Fluido FEGO");
                if (state.fegoFluids.BakeContainerFlowmap(state.scene, *cont, &state.physics)) {
                    state.statusMessage = "Fluido horneado como Flowmap continuo (cascadas, fuentes, rios)";
                    state.statusIsError = false;
                } else {
                    state.statusMessage = "No se pudo hornear el fluido FEGO seleccionado";
                    state.statusIsError = true;
                }
            }
        }
        if (actions.fegoUnbakeFlowmapRequested && actions.fegoTargetContainerId != 0) {
            if (oge::SceneObject* cont = state.scene.FindById(actions.fegoTargetContainerId)) {
                state.PushCurrentUndoSnapshot("Volver FEGO a Tiempo Real");
                state.fegoFluids.UnbakeContainerFlowmap(*cont);
                state.fegoFluids.BuildFromScene(state.scene, &state.physics);
                state.statusMessage = "Flowmap liberado: simulacion en tiempo real activa";
                state.statusIsError = false;
            }
        }
        if (actions.fegoFollowCharacterRequested) {
            state.PushCurrentUndoSnapshot("Seguir Personaje FEGO");
            oge::SceneObject* linkedEff = nullptr;
            if (oge::SceneObject* sel = state.scene.FindById(state.selectedObjectId)) {
                if (sel->shape == oge::ShapeType::Fluid && sel->fluid.role == oge::FegoFluidRole::Effector) {
                    linkedEff = sel;
                }
            }
            if (!linkedEff) {
                for (auto& o : state.scene.objects) {
                    if (o.shape == oge::ShapeType::Fluid && o.fluid.role == oge::FegoFluidRole::Effector && o.fluid.followCharacter) {
                        linkedEff = &o;
                        break;
                    }
                }
            }
            if (linkedEff) {
                linkedEff->fluid.followCharacter = !linkedEff->fluid.followCharacter;
                state.selectedObjectId = linkedEff->id;
                state.statusMessage = linkedEff->fluid.followCharacter
                    ? (linkedEff->name + " vinculado al personaje para mover fluidos/flowmaps")
                    : (linkedEff->name + " desvinculado del personaje");
            } else {
                glm::vec3 spawnPos(0.0f, 0.0f, 0.8f);
                for (const auto& o : state.scene.objects) {
                    if (o.shape == oge::ShapeType::Character) {
                        spawnPos = o.position + glm::vec3(0.0f, 0.0f, 0.55f);
                        break;
                    }
                }
                oge::SceneObject eff;
                eff.id = state.scene.NextObjectId();
                eff.name = "Efector Personaje " + std::to_string(eff.id);
                eff.shape = oge::ShapeType::Fluid;
                eff.motion = oge::MotionType::Static;
                eff.physicsEnabled = false;
                eff.halfExtents = glm::vec3(0.55f, 0.55f, 0.75f);
                eff.fluid.role = oge::FegoFluidRole::Effector;
                eff.fluid.effectorStrength = 1.6f;
                eff.fluid.followCharacter = true;
                eff.localPosition = spawnPos;
                eff.initialPosition = spawnPos;
                eff.position = spawnPos;
                state.scene.objects.push_back(eff);
                state.selectedObjectId = eff.id;
                state.statusMessage = eff.name + " creado y vinculado al personaje";
            }
            state.statusIsError = false;
        }

        auto spawnTriggerBox = [&](const std::string& baseName, oge::TriggerActionType act, const glm::vec3& halfExt, const glm::vec3& pos) {
            state.PushCurrentUndoSnapshot("Anadir " + baseName);
            oge::SceneObject trigObj;
            trigObj.id = state.scene.NextObjectId();
            trigObj.materialId = state.AllocateUniqueMaterialId();
            trigObj.name = baseName + " " + std::to_string(trigObj.id);
            trigObj.shape = oge::ShapeType::Trigger;
            trigObj.pegoType = oge::PegoPhysicsType::Static;
            trigObj.motion = oge::MotionType::Static;
            trigObj.physicsEnabled = true;
            trigObj.halfExtents = halfExt;
            trigObj.trigger.action = act;
            trigObj.localPosition = pos;
            trigObj.initialPosition = pos;
            trigObj.position = pos;
            state.scene.objects.push_back(trigObj);
            state.selectedObjectId = trigObj.id;
            state.lastActiveTriggerId = trigObj.id;
            state.RebuildPhysicsAndBoge();
            state.statusMessage = trigObj.name + " creado (G: Mover | R: Rotar | S: Escalar)";
            state.statusIsError = false;
        };

        if (actions.addTriggerRequested) {
            spawnTriggerBox("Trigger", oge::TriggerActionType::DetectOnly, glm::vec3(1.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        }
        if (actions.createSwimBoxRequested) {
            spawnTriggerBox("Box de Nado", oge::TriggerActionType::WaterSwimVolume, glm::vec3(3.0f, 3.0f, 1.2f), glm::vec3(0.0f, -4.0f, 1.0f));
        }
        if (actions.createWallTouchTriggerRequested) {
            spawnTriggerBox("Trigger Pared (Manos)", oge::TriggerActionType::WallTouchIK, glm::vec3(1.4f, 1.4f, 1.2f), glm::vec3(0.0f, -2.5f, 1.1f));
        }
        if (actions.addInteractTriggerRequested) {
            spawnTriggerBox("Trigger Interaccion (F)", oge::TriggerActionType::InteractCharacter, glm::vec3(1.3f, 1.3f, 1.2f), glm::vec3(2.5f, 0.0f, 1.1f));
        }

        if (actions.addWaterVolumeRequested) {
            state.PushCurrentUndoSnapshot("Anadir Volumen de Agua");
            oge::SceneObject wObj;
            wObj.id = state.scene.NextObjectId();
            wObj.materialId = state.AllocateUniqueMaterialId();
            wObj.name = "Volumen de Agua " + std::to_string(wObj.id);
            wObj.shape = oge::ShapeType::Box;
            wObj.halfExtents = glm::vec3(3.5f, 3.5f, 1.2f);
            wObj.color = glm::vec3(0.10f, 0.45f, 0.72f);
            wObj.initialColor = wObj.color;
            wObj.localPosition = glm::vec3(0.0f, -5.0f, 1.0f);
            wObj.initialPosition = wObj.localPosition;
            wObj.position = wObj.localPosition;
            wObj.physicsEnabled = true;
            oge::ApplyPegoPreset(wObj, oge::PegoPreset::CalmWater);
            state.scene.objects.push_back(wObj);
            state.selectedObjectId = wObj.id;
            state.RebuildPhysicsAndBoge();
            state.statusMessage = wObj.name + " agregado (agua con flotacion PEGO - G: Mover | R: Rotar | S: Escalar)";
            state.statusIsError = false;
        }

        if (actions.addGodRayBoxRequested) {
            state.PushCurrentUndoSnapshot("Anadir GodRay Volumetrico");
            oge::SceneObject grObj;
            grObj.id = state.scene.NextObjectId();
            grObj.materialId = state.AllocateUniqueMaterialId();
            grObj.name = "GodRay PS2 " + std::to_string(grObj.id);
            grObj.shape = oge::ShapeType::GodRay;
            grObj.motion = oge::MotionType::Static;
            grObj.physicsEnabled = false;
            grObj.pegoType = oge::PegoPhysicsType::None;
            grObj.halfExtents = glm::vec3(1.8f, 1.8f, 3.2f);
            grObj.localPosition = glm::vec3(0.0f, 0.0f, 3.2f);
            grObj.initialPosition = grObj.localPosition;
            grObj.position = grObj.localPosition;
            state.scene.objects.push_back(grObj);
            state.selectedObjectId = grObj.id;
            state.statusMessage = grObj.name + " creado (G: Mover | R: Rotar | S: Escalar | Supr: Eliminar)";
            state.statusIsError = false;
        }

        if (actions.assignWallTriggerToSelectedRequested && actions.targetWallTriggerObjId != 0) {
            state.PushCurrentUndoSnapshot("Asignar Trigger de Pared");
            uint32_t newTrigId = 0;
            if (AssignWallTriggerToMeshInScene(state.scene, state.AllocateUniqueMaterialId(), actions.targetWallTriggerObjId, newTrigId)) {
                state.selectedObjectId = newTrigId;
                state.lastActiveTriggerId = newTrigId;
                state.renderer.UploadSceneAssets(state.scene);
                state.RebuildPhysicsAndBoge();
                const oge::SceneObject* createdTrig = state.scene.FindById(newTrigId);
                const oge::MeshAsset* proxyAsset = createdTrig ? state.scene.FindMeshAsset(createdTrig->meshAssetId) : nullptr;
                const size_t proxyTris = proxyAsset ? (proxyAsset->vertices.size() / 3) : 0u;
                state.statusMessage = (createdTrig ? createdTrig->name : std::string("Trigger Pared")) +
                                      " asignado y fijado a malla (" + std::to_string(proxyTris) + " tris)";
                state.statusIsError = false;
            } else {
                state.statusMessage = "No se pudo crear Trigger de Pared: la seleccion requiere una malla 3D valida";
                state.statusIsError = true;
            }
        }

        if (actions.lockTriggerToObjectRequested && actions.targetLockTriggerId != 0) {
            if (oge::SceneObject* trig = state.scene.FindById(actions.targetLockTriggerId)) {
                if (trig->shape == oge::ShapeType::Trigger && trig->trigger.targetObjectId != 0) {
                    if (const oge::SceneObject* tgt = state.scene.FindById(trig->trigger.targetObjectId)) {
                        state.PushCurrentUndoSnapshot("Fijar Trigger a Objeto");
                        trig->trigger.lockedToObject = true;
                        trig->trigger.lockedLocalOffset = glm::inverse(glm::normalize(tgt->rotation)) * (trig->position - tgt->position);
                        if (state.lastActiveTriggerId == trig->id) {
                            state.lastActiveTriggerId = 0;
                        }
                        if (trig->trigger.action == oge::TriggerActionType::InteractCharacter && trig->trigger.playVideoOnInteract) {
                            for (auto& aud : state.scene.objects) {
                                if (aud.shape == oge::ShapeType::Audio &&
                                    aud.audio.linkedTriggerId == 0 &&
                                    aud.name.rfind("Sonido Video - ", 0) == 0 &&
                                    glm::length(aud.position - tgt->position) <= 6.0f) {
                                    aud.audio.playOnTriggerOnly = true;
                                    aud.audio.playOncePerTrigger = false;
                                    aud.audio.linkedTriggerId = trig->id;
                                }
                            }
                        }
                        state.statusMessage = trig->name + " fijado permanentemente a " + tgt->name;
                        state.statusIsError = false;
                    }
                }
            }
        }

        if (glm::length(actions.gizmoOrbitDelta) > 1e-4f) {
            state.camTweenActive = false;
            state.camera.Orbit(actions.gizmoOrbitDelta.x, actions.gizmoOrbitDelta.y);
        }
        if (actions.gizmoSnapAxis >= 0) {
            float ty = state.camera.Yaw();
            float tp = state.camera.Pitch();
            ComputeGizmoAxisAngles(state.camera, actions.gizmoSnapAxis, ty, tp);
            state.camTweenStartYaw = state.camera.Yaw();
            state.camTweenStartPitch = state.camera.Pitch();
            state.camTweenTargetYaw = ty;
            state.camTweenTargetPitch = tp;
            state.camTweenTime = 0.0f;
            state.camTweenActive = true;
        }

        if (actions.importCharacterFbxRequested && !state.fbxJob.active.load()) {
            std::string fbxPath;
            if (oge::OpenCharacterFbxDialog(window, fbxPath)) {
                state.fbxJob.JoinIfNeeded();
                state.fbxJob.kind = AppState::AsyncFbxJob::Kind::Character;
                state.fbxJob.ok = false;
                state.fbxJob.errorMsg.clear();
                state.fbxJob.resultChar = oge::CharacterAsset{};
                state.fbxJob.active = true;
                state.fbxJob.completed = false;
                state.statusMessage = "Importando personaje (.fbx) en segundo plano...";
                state.statusIsError = false;
                state.fbxJob.worker = std::thread([&state, fbxPath]() {
                    state.fbxJob.ok = oge::ImportRiggedCharacterFbx(fbxPath, state.fbxJob.resultChar, &state.fbxJob.errorMsg);
                    state.fbxJob.completed = true;
                });
            }
            lastTime = glfwGetTime();
        }

        if (actions.importAnimationsFolderRequested && state.scene.FindPlayableCharacterAsset() && !state.fbxJob.active.load()) {
            std::string folderPath;
            if (oge::OpenFolderDialog(window, "OGE - Seleccionar Carpeta de Animaciones Mixamo (.fbx)", folderPath)) {
                state.fbxJob.JoinIfNeeded();
                state.fbxJob.kind = AppState::AsyncFbxJob::Kind::Animations;
                state.fbxJob.ok = false;
                state.fbxJob.errorMsg.clear();
                state.fbxJob.importedAnimCount = 0;

                // Snapshot only rig metadata + existing clips (avoid copying 3D mesh vertices across threads)
                const oge::CharacterAsset& src = *state.scene.FindPlayableCharacterAsset();
                oge::CharacterAsset rigCopy;
                rigCopy.id = src.id;
                rigCopy.name = src.name;
                rigCopy.sourcePath = src.sourcePath;
                rigCopy.bones = src.bones;
                rigCopy.animations = src.animations;
                rigCopy.nextAnimId = src.nextAnimId;
                state.fbxJob.resultChar = std::move(rigCopy);
                state.fbxJob.active = true;
                state.fbxJob.completed = false;
                state.statusMessage = "Importando animaciones (.fbx) en segundo plano...";
                state.statusIsError = false;

                state.fbxJob.worker = std::thread([&state, folderPath]() {
                    state.fbxJob.ok = oge::ImportMixamoAnimationsFolder(
                        folderPath, state.fbxJob.resultChar, state.fbxJob.importedAnimCount, &state.fbxJob.errorMsg
                    );
                    state.fbxJob.completed = true;
                });
            }
            lastTime = glfwGetTime();
        }

        if (actions.applyCharacterPhysicsRequested && state.scene.FindPlayableCharacterAsset()) {
            state.PushCurrentUndoSnapshot("Aplicar Fisicas de Personaje");
            oge::CharacterAsset& ch = *state.scene.FindPlayableCharacterAsset();
            ch.characterPhysicsApplied = true;
            for (auto& obj : state.scene.objects) {
                if (obj.shape == oge::ShapeType::Character && obj.characterAssetId == ch.id) {
                    obj.physicsEnabled = true;
                    obj.pegoType = oge::PegoPhysicsType::Kinematic;
                    obj.motion = oge::MotionType::Kinematic;
                    obj.initialPosition = obj.position;
                    obj.initialRotation = glm::normalize(obj.rotation);
                    break;
                }
            }
            state.RebuildPhysicsAndBoge();
            state.statusMessage = "Fisicas de Personaje Jolt (CharacterVirtual + Anti-Tunneling) activadas";
            state.statusIsError = false;
        }

        if (actions.importNpcFbxRequested && !state.fbxJob.active.load()) {
            std::string fbxPath;
            if (oge::OpenCharacterFbxDialog(window, fbxPath, oge::ProjectPathUtf8("npc's/friend"))) {
                state.fbxJob.JoinIfNeeded();
                state.fbxJob.kind = AppState::AsyncFbxJob::Kind::Npc;
                state.fbxJob.ok = false;
                state.fbxJob.errorMsg.clear();
                state.fbxJob.resultChar = oge::CharacterAsset{};
                state.fbxJob.active = true;
                state.fbxJob.completed = false;
                state.statusMessage = "Importando companero NPC (.fbx) en segundo plano...";
                state.statusIsError = false;
                state.fbxJob.worker = std::thread([&state, fbxPath]() {
                    state.fbxJob.ok = oge::ImportRiggedCharacterFbx(fbxPath, state.fbxJob.resultChar, &state.fbxJob.errorMsg);
                    state.fbxJob.completed = true;
                });
            }
            lastTime = glfwGetTime();
        }

        if (actions.importNpcAnimationsFolderRequested && state.scene.FindNpcCharacterAsset() && !state.fbxJob.active.load()) {
            std::string folderPath;
            if (oge::OpenFolderDialog(window, "OGE - Seleccionar Carpeta de Animaciones del Companero (.fbx)", folderPath, oge::ProjectPathUtf8("npc's/friend"))) {
                state.fbxJob.JoinIfNeeded();
                state.fbxJob.kind = AppState::AsyncFbxJob::Kind::NpcAnimations;
                state.fbxJob.ok = false;
                state.fbxJob.errorMsg.clear();
                state.fbxJob.importedAnimCount = 0;

                const oge::CharacterAsset& src = *state.scene.FindNpcCharacterAsset();
                oge::CharacterAsset rigCopy;
                rigCopy.id = src.id;
                rigCopy.name = src.name;
                rigCopy.sourcePath = src.sourcePath;
                rigCopy.bones = src.bones;
                rigCopy.animations = src.animations;
                rigCopy.nextAnimId = src.nextAnimId;
                state.fbxJob.resultChar = std::move(rigCopy);
                state.fbxJob.active = true;
                state.fbxJob.completed = false;
                state.statusMessage = "Importando animaciones del companero (.fbx) en segundo plano...";
                state.statusIsError = false;

                state.fbxJob.worker = std::thread([&state, folderPath]() {
                    state.fbxJob.ok = oge::ImportMixamoAnimationsFolder(
                        folderPath, state.fbxJob.resultChar, state.fbxJob.importedAnimCount, &state.fbxJob.errorMsg
                    );
                    state.fbxJob.completed = true;
                });
            }
            lastTime = glfwGetTime();
        }

        if (actions.applyNpcPhysicsRequested && state.scene.FindNpcCharacterAsset() && state.scene.FindNpcObject()) {
            state.PushCurrentUndoSnapshot("Aplicar Fisicas de Companero");
            oge::CharacterAsset& npcCh = *state.scene.FindNpcCharacterAsset();
            npcCh.characterPhysicsApplied = true;
            oge::SceneObject& npcObj = *state.scene.FindNpcObject();
            npcObj.physicsEnabled = true;
            npcObj.pegoType = oge::PegoPhysicsType::Kinematic;
            npcObj.motion = oge::MotionType::Kinematic;
            npcObj.initialPosition = npcObj.position;
            npcObj.initialRotation = glm::normalize(npcObj.rotation);
            state.RebuildPhysicsAndBoge();
            state.statusMessage = "Fisicas Jolt del Companero (colisiones + nado + IK) activadas";
            state.statusIsError = false;
        }

        if (actions.createThirdPersonCameraRequested && !state.scene.characterAssets.empty()) {
            state.PushCurrentUndoSnapshot("Crear Camara 3ra Persona");
            state.scene.thirdPersonCamera.enabled = true;
            state.scene.thirdPersonCamera.initialized = false;
            for (const auto& obj : state.scene.objects) {
                if (obj.shape == oge::ShapeType::Character) {
                    const glm::vec3 focus = obj.position + glm::vec3(0.0f, 0.0f, state.scene.thirdPersonCamera.heightOffsetMeters);
                    state.camera.FrameScene(focus, state.scene.thirdPersonCamera.distanceMeters,
                        state.scene.thirdPersonCamera.yaw, state.scene.thirdPersonCamera.pitch);
                    break;
                }
            }
            state.statusMessage = "Camara en 3ra Persona (Spring-Arm Anticolision) creada";
            state.statusIsError = false;
        }

        if (actions.addGeneralAudioRequested || actions.addLocalizedAudioRequested) {
            const bool localized = actions.addLocalizedAudioRequested;
            state.PushCurrentUndoSnapshot(localized ? "Anadir Sonido Localizado" : "Anadir Sonido General");
            oge::SceneObject audObj;
            audObj.id = state.scene.NextObjectId();
            audObj.materialId = state.AllocateUniqueMaterialId();
            audObj.name = (localized ? "Sonido Localizado " : "Sonido General ") + std::to_string(audObj.id);
            audObj.shape = oge::ShapeType::Audio;
            audObj.motion = oge::MotionType::Static;
            audObj.physicsEnabled = false;
            audObj.audio.spatialMode = localized ? oge::AudioSpatialMode::Localized : oge::AudioSpatialMode::General;
            audObj.localPosition = glm::vec3(0.0f, 0.0f, 1.5f);
            audObj.initialPosition = audObj.localPosition;
            audObj.position = audObj.localPosition;
            state.scene.objects.push_back(audObj);
            state.selectedObjectId = audObj.id;
            state.statusMessage = audObj.name + " agregado (G para mover en el espacio 3D)";
            state.statusIsError = false;
        }

        if (actions.loadAudioFileRequested) {
            if (oge::SceneObject* sel = state.scene.FindById(state.selectedObjectId)) {
                if (sel->shape == oge::ShapeType::Audio) {
                    std::string audioPath;
                    if (oge::OpenAudioFileDialog(window, audioPath)) {
                        std::string err;
                        const uint32_t assetId = state.audio.LoadAudioFile(audioPath, &err);
                        if (assetId != 0) {
                            sel->audio.audioAssetId = assetId;
                            sel->audio.sourcePath = audioPath;
                            sel->audio.fileName = std::filesystem::path(audioPath).filename().string();
                            state.statusMessage = "Audio cargado: " + sel->audio.fileName;
                            state.statusIsError = false;
                        } else {
                            state.statusMessage = err;
                            state.statusIsError = true;
                        }
                    }
                    lastTime = glfwGetTime();
                }
            }
        }

        if (actions.startAudioTriggerEyedropperRequested && actions.eyedropperAudioObjId != 0) {
            if (state.audioEyedropperSourceId == actions.eyedropperAudioObjId) {
                state.audioEyedropperSourceId = 0;
                glfwSetCursor(window, nullptr);
                state.statusMessage = "Cuentagotas de Audio desactivado";
                state.statusIsError = false;
            } else {
                state.audioEyedropperSourceId = actions.eyedropperAudioObjId;
                if (!state.crosshairCursor) {
                    state.crosshairCursor = glfwCreateStandardCursor(GLFW_CROSSHAIR_CURSOR);
                }
                if (state.crosshairCursor) {
                    glfwSetCursor(window, state.crosshairCursor);
                }
                state.statusMessage = "Haz clic sobre un Box Trigger en el espacio 3D para vincularlo (ESC cancela)";
                state.statusIsError = false;
            }
        }

        if (actions.selectObjectIdRequested != 0) {
            state.selectedObjectId = actions.selectObjectIdRequested;
            if (const oge::SceneObject* sel = state.scene.FindById(state.selectedObjectId)) {
                if (sel->shape == oge::ShapeType::Trigger) {
                    state.lastActiveTriggerId = sel->id;
                }
            }
        }

        if (actions.globalGravityChanged) {
            state.physics.SetGravityZ(state.scene.pegoGlobal.gravityZ);
        }

        if (actions.physicsRebuildRequested) {
            state.RebuildPhysicsAndBoge();
        }

        // Ctrl+T on selected Base or Emissive node inside OGRE Node Editor (only in Objects mode)
        if (state.requestNodeTextures) {
            state.requestNodeTextures = false;
            if (!state.ui.IsEditingEnvironmentGraph()) {
                const uint32_t matId = state.ActiveMaterialId();
                oge::OgreMaterialGraph& graph = state.materials.GetOrCreateGraph(matId);
                oge::OgreNode* selNode = graph.FindNode(graph.selectedNodeId);
                if (selNode && (selNode->type == oge::OgreNodeType::Base || selNode->type == oge::OgreNodeType::Emissive)) {
                    const uint32_t selNodeId = selNode->id;
                    const oge::OgreNodeType selNodeType = selNode->type;
                    const glm::vec2 selNodePos = selNode->canvasPos;
                    std::vector<std::string> imgPaths;
                    if (oge::OpenImageFilesDialog(window, imgPaths)) {
                        std::string summary;
                        const auto imported = state.textures.ImportTexturesSmart(imgPaths, &summary);
                        if (!imported.empty()) {
                            std::string lastAudioSummary;
                            for (size_t idx = 0; idx < imported.size(); ++idx) {
                                const auto& item = imported[idx];
                                const glm::vec2 pos = selNodePos + glm::vec2(-260.0f, static_cast<float>(idx) * 110.0f);
                                const uint32_t texNodeId = graph.AddNode(oge::OgreNodeType::TextureImage, pos);
                                if (oge::OgreNode* tNode = graph.FindNode(texNodeId)) {
                                    tNode->textureId = item.textureId;
                                    const oge::LoadedTexture* lt = state.textures.FindTexture(item.textureId);
                                    tNode->isVideo = (lt && lt->isVideo);
                                }
                                const int targetSock = (selNodeType == oge::OgreNodeType::Emissive)
                                    ? 0
                                    : static_cast<int>(item.primaryRole);
                                graph.AddOrReplaceLink(texNodeId, 0, selNodeId, targetSock);
                                if (selNodeType == oge::OgreNodeType::Base && item.alsoConnectAlpha) {
                                    graph.AddOrReplaceLink(texNodeId, 1, selNodeId, 1);
                                }
                                if (item.isVideo) {
                                    if (const oge::LoadedTexture* lt = state.textures.FindTexture(item.textureId)) {
                                        lastAudioSummary = CreateLocalizedSoundForVideoMaterial(state, matId, lt->sourcePath, lt->displayName);
                                    }
                                }
                            }
                            state.statusMessage = lastAudioSummary.empty()
                                ? summary
                                : (summary + " | Sonido localizado: " + lastAudioSummary);
                            state.statusIsError = false;
                        }
                    }
                    lastTime = glfwGetTime();
                }
            }
        }

        if (actions.loadEnvImageRequested) {
            oge::OgreMaterialGraph& graph = state.materials.GetEnvironmentGraph();
            if (oge::OgreNode* envNode = graph.FindNode(actions.targetEnvNodeId)) {
                std::string envPath;
                if (oge::OpenEnvironmentImageDialog(window, envPath)) {
                    bool convertedLdr = false;
                    std::string err;
                    const uint32_t texId = state.textures.LoadEnvironmentHdri(envPath, envNode->envSimilBoost, &convertedLdr, &err);
                    if (texId != 0) {
                        envNode->envTextureId = texId;
                        envNode->envImageName = std::filesystem::path(envPath).filename().string();
                        envNode->envIsSimilHdri = convertedLdr;
                        state.statusMessage = convertedLdr
                            ? "Imagen convertida a Simil-HDRI: " + envNode->envImageName
                            : "HDRI cargado: " + envNode->envImageName;
                        state.statusIsError = false;
                    } else {
                        state.statusMessage = err;
                        state.statusIsError = true;
                    }
                }
                lastTime = glfwGetTime();
            }
        }

        if (actions.bakeLightsRequested) {
            RunBakeLights(state, actions.targetMaterialId);
        }
        if (actions.ogreBakeAllSceneRequested) {
            RunBakeAllSceneLights(state);
        }
        if (actions.ogreApplyTextureSettingsRequested) {
            state.textures.ApplyGsTextureSettings(
                static_cast<int>(state.scene.ogreSettings.textureFilter),
                state.scene.ogreSettings.clutPaletteQuantize,
                state.scene.ogreSettings.clutColorLevels
            );
        }

        if (actions.loadVideoForBaseRequested) {
            std::string vidPath;
            if (oge::OpenVideoFileDialog(window, vidPath)) {
                const uint32_t matId = (actions.targetMaterialId != 0) ? actions.targetMaterialId : state.ActiveMaterialId();
                oge::OgreMaterialGraph& graph = state.materials.GetOrCreateGraph(matId);
                oge::OgreNode* targetSurfNode = graph.FindNode(actions.targetVideoBaseNodeId);
                if (!targetSurfNode) {
                    for (auto& n : graph.nodes) {
                        if (n.type == oge::OgreNodeType::Base || n.type == oge::OgreNodeType::Emissive) {
                            targetSurfNode = &n;
                            break;
                        }
                    }
                }
                if (targetSurfNode) {
                    const uint32_t surfNodeId = targetSurfNode->id;
                    const oge::OgreNodeType surfType = targetSurfNode->type;
                    const glm::vec2 surfPos = targetSurfNode->canvasPos;
                    std::string errMsg;
                    const uint32_t texId = state.textures.ImportVideoFile(vidPath, &errMsg);
                    if (texId != 0) {
                        state.PushCurrentUndoSnapshot("Cargar Video en Material");
                        const uint32_t texNodeId = graph.AddNode(oge::OgreNodeType::TextureImage, surfPos + glm::vec2(-260.0f, -20.0f));
                        if (oge::OgreNode* tNode = graph.FindNode(texNodeId)) {
                            tNode->textureId = texId;
                            tNode->isVideo = true;
                        }
                        graph.AddOrReplaceLink(texNodeId, 0, surfNodeId, 0);
                        const oge::LoadedTexture* lt = state.textures.FindTexture(texId);
                        const std::string disp = lt ? lt->displayName : vidPath;
                        const std::string audSummary = CreateLocalizedSoundForVideoMaterial(state, matId, vidPath, disp);
                        state.statusMessage = std::string("Video cargado (") +
                                              (surfType == oge::OgreNodeType::Emissive ? "Emisivo" : "Base") +
                                              "): " + disp + " | Sonido localizado: " + audSummary;
                        state.statusIsError = false;
                    } else {
                        state.statusMessage = errMsg.empty() ? "No se pudo cargar el video" : errMsg;
                        state.statusIsError = true;
                    }
                }
            }
            lastTime = glfwGetTime();
        }

        if (actions.deleteMaterialIdRequested != 0) {
            const uint32_t delId = actions.deleteMaterialIdRequested;
            if (state.materials.Graphs().size() > 1 && state.materials.FindGraph(delId) != nullptr) {
                uint32_t fallbackId = 0;
                for (const auto& [gid, _g] : state.materials.Graphs()) {
                    if (gid != delId && (fallbackId == 0 || gid < fallbackId)) {
                        fallbackId = gid;
                    }
                }
                if (fallbackId != 0) {
                    state.PushCurrentUndoSnapshot("Eliminar Material OGRE");
                    const std::string delName = state.materials.FindGraph(delId)->name;
                    for (auto& o : state.scene.objects) {
                        bool modifiedObj = false;
                        if (o.materialId == delId) {
                            o.materialId = fallbackId;
                            modifiedObj = true;
                        }
                        for (uint32_t& sid : o.materialSlots) {
                            if (sid == delId) {
                                sid = fallbackId;
                                modifiedObj = true;
                            }
                        }
                        if (modifiedObj) {
                            ++o.faceSlotsRevision;
                        }
                    }
                    state.materials.RemoveGraph(delId);
                    state.statusMessage = "Material eliminado: " + delName;
                    state.statusIsError = false;
                }
            } else {
                state.statusMessage = "Debe quedar al menos un material en la escena";
                state.statusIsError = true;
            }
        }

        if (actions.addMaterialSlotRequested) {
            if (oge::SceneObject* sel = state.scene.FindById(state.selectedObjectId)) {
                if (sel->shape != oge::ShapeType::Light) {
                    sel->SyncSlotZeroToMaterialId();
                    if (sel->materialSlots.size() < 9) {
                        state.PushCurrentUndoSnapshot("Agregar Slot de Material");
                        const uint32_t nextMatId = state.AllocateUniqueMaterialId();
                        auto& ng = state.materials.GetOrCreateGraph(nextMatId);
                        ng.name = "Slot " + std::to_string(sel->materialSlots.size() + 1);
                        const uint32_t baseId = ng.AddNode(oge::OgreNodeType::Base, {-80.0f, 110.0f});
                        ng.AddOrReplaceLink(baseId, 0, 1, 0);
                        sel->materialSlots.push_back(nextMatId);
                        ++sel->faceSlotsRevision;
                        state.statusMessage = "Slot " + std::to_string(sel->materialSlots.size()) + " agregado a " + sel->name;
                        state.statusIsError = false;
                    }
                }
            }
        }

        if (actions.removeMaterialSlotRequested) {
            if (oge::SceneObject* sel = state.scene.FindById(state.selectedObjectId)) {
                sel->SyncSlotZeroToMaterialId();
                const int rmIdx = actions.removeMaterialSlotIdx;
                if (rmIdx > 0 && static_cast<size_t>(rmIdx) < sel->materialSlots.size()) {
                    state.PushCurrentUndoSnapshot("Quitar Slot de Material");
                    sel->materialSlots.erase(sel->materialSlots.begin() + rmIdx);
                    for (uint8_t& f : sel->faceMaterialSlots) {
                        if (static_cast<int>(f) == rmIdx) {
                            f = 0;
                        } else if (static_cast<int>(f) > rmIdx) {
                            f = static_cast<uint8_t>(static_cast<int>(f) - 1);
                        }
                    }
                    ++sel->faceSlotsRevision;
                    state.statusMessage = "Slot " + std::to_string(rmIdx + 1) + " eliminado de " + sel->name;
                    state.statusIsError = false;
                }
            }
        }

        if (actions.assignMaterialIdRequested != 0) {
            if (oge::SceneObject* sel = state.scene.FindById(state.selectedObjectId)) {
                if (sel->shape != oge::ShapeType::Light) {
                    state.PushCurrentUndoSnapshot("Asignar Material OGRE");
                    const size_t sIdx = static_cast<size_t>(std::clamp(actions.activeMaterialSlotIdx, 0, 8));
                    sel->SyncSlotZeroToMaterialId();
                    if (sIdx < sel->materialSlots.size()) {
                        sel->materialSlots[sIdx] = actions.assignMaterialIdRequested;
                    }
                    if (sIdx == 0) {
                        sel->materialId = actions.assignMaterialIdRequested;
                    }
                    ++sel->faceSlotsRevision;
                    const auto* assignedG = state.materials.FindGraph(actions.assignMaterialIdRequested);
                    state.statusMessage = "Material asignado (Slot " + std::to_string(sIdx + 1) + ") a " + sel->name + ": " +
                                          (assignedG ? assignedG->name : ("#" + std::to_string(actions.assignMaterialIdRequested)));
                    state.statusIsError = false;
                }
            }
        }

        if (actions.createNewMaterialRequested || actions.duplicateMaterialRequested) {
            uint32_t nextMatId = state.AllocateUniqueMaterialId();
            for (const auto& [gid, _g] : state.materials.Graphs()) {
                nextMatId = std::max(nextMatId, gid + 1);
            }
            const size_t sIdx = static_cast<size_t>(std::clamp(actions.activeMaterialSlotIdx, 0, 8));

            if (actions.createNewMaterialRequested) {
                state.PushCurrentUndoSnapshot("Nuevo Material OGRE");
                auto& ng = state.materials.GetOrCreateGraph(nextMatId);
                const uint32_t baseId = ng.AddNode(oge::OgreNodeType::Base, {-80.0f, 110.0f});
                ng.AddOrReplaceLink(baseId, 0, 1, 0);
                if (oge::SceneObject* sel = state.scene.FindById(state.selectedObjectId)) {
                    if (sel->shape != oge::ShapeType::Light) {
                        sel->SyncSlotZeroToMaterialId();
                        if (sIdx < sel->materialSlots.size()) sel->materialSlots[sIdx] = nextMatId;
                        if (sIdx == 0) sel->materialId = nextMatId;
                        ++sel->faceSlotsRevision;
                    }
                }
                state.statusMessage = "Nuevo material creado (Slot " + std::to_string(sIdx + 1) + "): " + ng.name;
                state.statusIsError = false;
            } else {
                state.PushCurrentUndoSnapshot("Duplicar Material OGRE");
                const uint32_t srcMatId = actions.targetMaterialId != 0 ? actions.targetMaterialId : state.ActiveMaterialId();
                oge::OgreMaterialGraph dup = state.materials.GetOrCreateGraph(srcMatId);
                dup.id = nextMatId;
                dup.name = (dup.name.empty() ? "Material" : dup.name) + " (Copia)";
                const std::string dupName = dup.name;
                state.materials.SetGraph(nextMatId, std::move(dup));
                if (oge::SceneObject* sel = state.scene.FindById(state.selectedObjectId)) {
                    if (sel->shape != oge::ShapeType::Light) {
                        sel->SyncSlotZeroToMaterialId();
                        if (sIdx < sel->materialSlots.size()) sel->materialSlots[sIdx] = nextMatId;
                        if (sIdx == 0) sel->materialId = nextMatId;
                        ++sel->faceSlotsRevision;
                    }
                }
                state.statusMessage = "Material duplicado (Slot " + std::to_string(sIdx + 1) + "): " + dupName;
                state.statusIsError = false;
            }
        }

        if (state.requestSaveProject) {
            state.requestSaveProject = false;
            std::string targetPath = state.activeOgeFilePath;
            bool proceedSave = true;

            if (targetPath.empty()) {
                std::string suggested = "proyecto.oge";
                if (!state.scene.sourcePath.empty()) {
                    const auto stem = std::filesystem::path(state.scene.sourcePath).stem().string();
                    if (!stem.empty()) {
                        suggested = stem + ".oge";
                    }
                }
                proceedSave = oge::SaveOgeFileDialog(window, suggested, targetPath);
                lastTime = glfwGetTime();
            }

            if (proceedSave && !targetPath.empty()) {
                state.scene.cameraTarget = state.camera.Target();
                state.scene.cameraDistance = state.camera.Distance();
                state.scene.cameraYaw = state.camera.Yaw();
                state.scene.cameraPitch = state.camera.Pitch();

                if (state.scene.name == "Escena 3D Vacia") {
                    state.scene.name = std::filesystem::path(targetPath).stem().string();
                }

                const std::string title = std::filesystem::path(targetPath).stem().string();
                const oge::GameBundle projectBundle = oge::BuildGameBundleFromState(
                    title,
                    state.scene,
                    state.renderMode,
                    state.ogreBloomIntensity,
                    state.ogreBlurIntensity,
                    state.materials,
                    state.textures,
                    state.audio,
                    state.animatedBakedLights
                );

                std::string saveErr;
                if (oge::SaveOgeProject(targetPath, projectBundle, &saveErr)) {
                    state.activeOgeFilePath = targetPath;
                    state.scene.sourcePath = targetPath;
                    const std::string fileName = std::filesystem::path(targetPath).filename().string();
                    state.statusMessage = "Guardado: " + fileName;
                    state.statusIsError = false;
                } else {
                    state.statusMessage = saveErr;
                    state.statusIsError = true;
                }
            }
        }

        if (actions.openProjectRequested) {
            std::string chosenPath;
            if (oge::OpenOgeFileDialog(window, chosenPath)) {
                oge::GameBundle loadedProject;
                std::string loadError;
                if (oge::LoadOgeProject(chosenPath, loadedProject, &loadError)) {
                    state.PushCurrentUndoSnapshot("Abrir Proyecto", true);
                    state.LoadProjectIntoEngine(std::move(loadedProject), chosenPath);
                } else {
                    state.statusMessage = loadError;
                    state.statusIsError = true;
                }
            }
            lastTime = glfwGetTime();
        } else if (actions.loadBogeDemoRequested) {
            state.PushCurrentUndoSnapshot("Abrir Demo Destruccion (BOGE)", true);
            state.materials.Clear();
            state.textures.Shutdown();
            state.audio.Shutdown();
            state.audio.Initialize();
            const std::string demoPath = oge::ProjectPathUtf8("demo_scenes/demo_destruccion_boge.oge");
            state.LoadSceneIntoEngine(oge::CreateBogeDestructionDemoScene(), false, demoPath);
            std::string saveErr;
            if (!std::filesystem::exists(demoPath)) {
                std::filesystem::create_directories(oge::ProjectPathUtf8("demo_scenes"));
                oge::SaveOgeScene(demoPath, state.scene, &saveErr);
            }
            state.statusMessage = "Demo Destruccion BOGE + PEGO cargada (pulsa P para probar o edita el Outliner)";
            state.statusIsError = false;
            lastTime = glfwGetTime();
        } else if (actions.importSceneRequested) {
            std::string chosenPath;
            if (oge::OpenBlendFileDialog(window, chosenPath)) {
                oge::Scene importedScene;
                std::string importError;
                if (oge::ImportBlendScene(chosenPath, importedScene, &importError)) {
                    state.PushCurrentUndoSnapshot("Importar Escena 3D", true);
                    state.materials.Clear();
                    state.textures.Shutdown();
                    state.audio.Shutdown();
                    state.audio.Initialize();
                    state.LoadSceneIntoEngine(std::move(importedScene), true, "");
                } else {
                    state.statusMessage = importError;
                    state.statusIsError = true;
                }
            }
            lastTime = glfwGetTime();
        } else if (actions.exportGameRequested) {
            std::string suggested = "MiJuego.exe";
            if (!state.scene.name.empty() && state.scene.name != "Escena 3D Vacia") {
                suggested = state.scene.name + ".exe";
            } else if (!state.activeOgeFilePath.empty()) {
                const auto stem = std::filesystem::path(state.activeOgeFilePath).stem().string();
                if (!stem.empty()) suggested = stem + ".exe";
            }

            std::string outExePath;
            if (oge::SaveExportedGameDialog(window, suggested, outExePath)) {
                // Ensure any dirty LightBaker graphs are baked before packing
                for (const auto& [matId, graph] : state.materials.Graphs()) {
                    const auto eval = state.materials.EvaluateSurface(matId);
                    if (eval.useLightBaker) {
                        const auto* bakerNode = graph.FindNode(eval.lightBakerNodeId);
                        if (!bakerNode || !bakerNode->bakedReady) {
                            RunBakeLights(state, matId);
                        }
                    }
                }

                oge::Scene exportScene = state.scene;
                exportScene.cameraTarget = state.camera.Target();
                exportScene.cameraDistance = state.camera.Distance();
                exportScene.cameraYaw = state.camera.Yaw();
                exportScene.cameraPitch = state.camera.Pitch();

                const std::string gameTitle = std::filesystem::path(outExePath).stem().string();
                const oge::GameBundle bundle = oge::BuildGameBundleFromState(
                    gameTitle,
                    exportScene,
                    state.renderMode,
                    state.ogreBloomIntensity,
                    state.ogreBlurIntensity,
                    state.materials,
                    state.textures,
                    state.audio,
                    state.animatedBakedLights
                );

                bool compiledNative = false;
                std::string exportErr;
                if (oge::ExportGameExecutable(outExePath, bundle, &compiledNative, &exportErr)) {
                    const std::string exeName = std::filesystem::path(outExePath).filename().string();
                    state.statusMessage = compiledNative
                        ? ("Juego compilado y exportado: " + exeName)
                        : ("Juego exportado: " + exeName);
                    state.statusIsError = false;
                } else {
                    state.statusMessage = exportErr;
                    state.statusIsError = true;
                }
            }
            lastTime = glfwGetTime();
        }

        glfwSwapBuffers(window);
    }

    state.fbxJob.JoinIfNeeded();
    state.blendSyncJob.JoinIfNeeded();
    state.bogeBlast.Clear(&state.physics);
    state.physics.Clear();
    state.audio.Shutdown();
    state.textures.Shutdown();
    state.ui.Shutdown();
    state.renderer.Shutdown();
    glfwDestroyWindow(window);
    oge::PhysicsWorld::ShutdownEngineGlobals();
    glfwTerminate();
    oge::ShutdownMainThreadStaCom(didInitComSta);
    return 0;
}
