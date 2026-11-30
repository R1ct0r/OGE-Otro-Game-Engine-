#include "animation/scene_evaluator.hpp"
#include "audio/audio_engine.hpp"
#include "character/fbx_importer.hpp"
#include "core/file_dialog.hpp"
#include "core/gl_loader.hpp"
#include "environment/env_systems.hpp"
#include "export/game_exporter.hpp"
#include "import/blend_importer.hpp"
#include "material/light_baker.hpp"
#include "material/ogre_material.hpp"
#include "material/texture_manager.hpp"
#include "physics/fego_fluid.hpp"
#include "physics/physics_world.hpp"
#include "render/renderer.hpp"
#include "runtime/game_pack.hpp"
#include "runtime/game_runner.hpp"
#include "scene/camera.hpp"
#include "scene/demo_scene.hpp"
#include "scene/oge_format.hpp"
#include "scene/scene.hpp"
#include "ui/editor_ui.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <filesystem>
#include <iostream>
#include <limits>
#include <string>
#include <thread>
#include <unordered_map>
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

    // 3D modal transform, UV edit, and Grass Paint state
    bool uvEditMode = false;
    uint32_t grassPaintObjectId = 0;
    bool grassBrushHoverValid = false;
    glm::vec3 grassBrushHoverWorld{0.0f};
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
                oa.audio.spatialMode != ob.audio.spatialMode ||
                std::abs(oa.audio.volume - ob.audio.volume) > 1e-3f ||
                oa.audio.audioAssetId != ob.audio.audioAssetId ||
                oa.grass.enabled != ob.grass.enabled ||
                oa.grass.objectCullingEnabled != ob.grass.objectCullingEnabled ||
                std::abs(oa.grass.heightMeters - ob.grass.heightMeters) > 1e-3f ||
                std::abs(oa.grass.densityPerSqM - ob.grass.densityPerSqM) > 1e-2f ||
                oa.grass.paintMask.size() != ob.grass.paintMask.size() ||
                oa.fluid.role != ob.fluid.role ||
                oa.fluid.preset != ob.fluid.preset ||
                std::abs(oa.fluid.sizeX - ob.fluid.sizeX) > 1e-3f ||
                std::abs(oa.fluid.sizeY - ob.fluid.sizeY) > 1e-3f ||
                std::abs(oa.fluid.maxDepth - ob.fluid.maxDepth) > 1e-3f ||
                std::abs(oa.fluid.emitRateMetersPerSec - ob.fluid.emitRateMetersPerSec) > 1e-3f ||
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
            if (!gb || ga.nodes.size() != gb->nodes.size() || ga.links.size() != gb->links.size()) return true;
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
            if (obj.shape == oge::ShapeType::Character) {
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
            if (e.hasFullStructuralAssets) {
                renderer.UploadSceneAssets(scene);
            }
            oge::SyncBakedLightsForScene(animatedBakedLights, scene.timeline.currentFrame, renderer);
            physics.BuildFromScene(scene);
            fegoFluids.BuildFromScene(scene, &physics);
            characterSession.Reset(scene);
        }
        statusMessage = "Deshecho: " + e.label;
        statusIsError = false;
        return true;
    }

    // Background non-blocking FBX importer state (prevents Windows AppHang while Blender parses large FBX batches)
    struct AsyncFbxJob {
        enum class Kind { None, Character, Animations };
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
                charObj.materialId = charObj.id;
                charObj.skinnedCharacterVertices.resize(ref.bindVertices.size());
                for (size_t vi = 0; vi < ref.bindVertices.size(); ++vi) {
                    charObj.skinnedCharacterVertices[vi].position = ref.bindVertices[vi].position;
                    charObj.skinnedCharacterVertices[vi].normal = ref.bindVertices[vi].normal;
                    charObj.skinnedCharacterVertices[vi].color = ref.bindVertices[vi].color;
                }
                scene.objects.push_back(std::move(charObj));
                selectedObjectId = scene.objects.back().id;
                characterSession.Reset(scene);
                statusMessage = "Personaje '" + ref.name + "' importado (" + std::to_string(ref.bones.size()) + " huesos)";
                statusIsError = false;
            } else {
                statusMessage = err.empty() ? "Error al importar el personaje FBX." : err;
                statusIsError = true;
            }
        } else if (finishedKind == AsyncFbxJob::Kind::Animations) {
            if (ok && !scene.characterAssets.empty()) {
                PushCurrentUndoSnapshot("Importar Animaciones (.fbx)", true);
                oge::CharacterAsset& ch = scene.characterAssets.front();
                ch.animations = std::move(doneChar.animations);
                ch.nextAnimId = doneChar.nextAnimId;
                characterSession.Reset(scene);
                statusMessage = std::to_string(animCount) + " animaciones importadas y asignadas al rig";
                statusIsError = false;
            } else {
                statusMessage = err.empty() ? "No se pudieron importar animaciones FBX." : err;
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

    uint32_t ActiveMaterialId() const {
        const oge::SceneObject* sel = scene.FindById(selectedObjectId);
        if (sel && sel->shape != oge::ShapeType::Light) {
            return sel->materialId;
        }
        return 1;
    }

    void LoadSceneIntoEngine(oge::Scene&& newScene, bool autoPlayTimeline, const std::string& ogeSavePath) {
        fbxJob.JoinIfNeeded();
        scene = std::move(newScene);
        activeOgeFilePath = ogeSavePath;
        selectedObjectId = 0;
        lastActiveTriggerId = 0;
        uvEditMode = false;
        grassPaintObjectId = 0;
        grassBrushHoverValid = false;
        transformMode = Transform3DMode::None;
        animatedBakedLights.clear();
        statusMessage.clear();
        statusIsError = false;

        bool hasAnimations = false;
        for (auto& obj : scene.objects) {
            if (obj.materialId == 0) {
                obj.materialId = (obj.id > 0) ? obj.id : 1;
            }
            obj.grass.rebuildDirty = true;
            if (!obj.animationChannels.empty() || !obj.drivers.empty() ||
                !obj.instanceFrames.empty() || !obj.meshFrames.empty()) {
                hasAnimations = true;
            }
        }
        scene.timeline.isPlaying = autoPlayTimeline && hasAnimations;

        renderer.UploadSceneAssets(scene);
        oge::EvaluateSceneAtFrame(scene, scene.timeline.currentFrame);
        physics.BuildFromScene(scene);
        fegoFluids.BuildFromScene(scene, &physics);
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
            if (obj->shape == oge::ShapeType::Trigger || obj->shape == oge::ShapeType::Character) {
                rebuildPhysics = true;
            }
            if (obj->shape == oge::ShapeType::Fluid) {
                if (obj->fluid.role == oge::FegoFluidRole::Container) {
                    obj->fluid.resetRequested = true;
                }
            }
        }
        transformMode = Transform3DMode::None;
        transformAxis = -1;
        if (rebuildPhysics) {
            physics.BuildFromScene(scene);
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
        grassPaintObjectId = 0;
        grassBrushHoverValid = false;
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
        oge::EvaluateSceneAtFrame(scene, scene.timeline.currentFrame);
        oge::SyncBakedLightsForScene(animatedBakedLights, scene.timeline.currentFrame, renderer);
        physics.BuildFromScene(scene);
        fegoFluids.BuildFromScene(scene, &physics);
        characterSession.Reset(scene);
        statusMessage.clear();
    }

    void ExitPlayMode() {
        if (!playMode) return;
        playMode = false;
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
        physics.BuildFromScene(scene);
        fegoFluids.BuildFromScene(scene, &physics);
        characterSession.Reset(scene);

        statusMessage = "Modo Prueba finalizado";
        statusIsError = false;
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

bool SupportsFreeViewportTransform(oge::ShapeType shape) {
    return shape == oge::ShapeType::Light ||
           shape == oge::ShapeType::Trigger ||
           shape == oge::ShapeType::Audio ||
           shape == oge::ShapeType::Character ||
           shape == oge::ShapeType::Fluid;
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
            if (const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId)) {
                if (sel->shape == oge::ShapeType::Trigger || sel->shape == oge::ShapeType::Fluid) {
                    const bool isTrigger = (sel->shape == oge::ShapeType::Trigger);
                    state->PushCurrentUndoSnapshot(isTrigger ? "Eliminar Trigger" : "Eliminar Objeto FEGO");
                    const uint32_t delId = sel->id;
                    const std::string delName = sel->name;
                    auto& objs = state->scene.objects;
                    objs.erase(std::remove_if(objs.begin(), objs.end(), [delId](const oge::SceneObject& o) {
                        return o.id == delId;
                    }), objs.end());
                    state->selectedObjectId = 0;
                    if (state->lastActiveTriggerId == delId) {
                        state->lastActiveTriggerId = 0;
                    }
                    if (isTrigger) {
                        state->physics.BuildFromScene(state->scene);
                    } else {
                        state->fegoFluids.BuildFromScene(state->scene, &state->physics);
                    }
                    state->statusMessage = delName + " eliminado (Ctrl+Z para deshacer)";
                    state->statusIsError = false;
                }
            }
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
        if (const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId)) {
            oge::SceneObject* trig = state->scene.FindById(state->lastActiveTriggerId);
            if (!trig || trig->shape != oge::ShapeType::Trigger) {
                trig = nullptr;
                for (auto it = state->scene.objects.rbegin(); it != state->scene.objects.rend(); ++it) {
                    if (it->shape == oge::ShapeType::Trigger) {
                        trig = &(*it);
                        break;
                    }
                }
            }
            if (trig) {
                state->PushCurrentUndoSnapshot("Mover Trigger al Centro de Masa");
                const glm::vec3 comWorld = oge::ComputeObjectCenterOfMassWorld(state->scene, *sel);
                trig->position = comWorld;
                trig->initialPosition = comWorld;
                trig->localPosition = comWorld;
                state->lastActiveTriggerId = trig->id;
                state->physics.BuildFromScene(state->scene);
                state->statusMessage = trig->name + " movido al centro de masa de " + sel->name;
                state->statusIsError = false;
            } else {
                state->statusMessage = "No hay Trigger en la escena (agregalo con Shift+A)";
                state->statusIsError = true;
            }
        }
        return;
    }

    if (key == GLFW_KEY_G && (mods & GLFW_MOD_CONTROL) == 0) {
        if (state->materialEditorOpen && state->ui.IsMouseOverNodeEditor()) {
            state->PushCurrentUndoSnapshot("Mover Nodo OGRE");
            state->ui.TriggerNodeGrab(state->materials, state->ActiveMaterialId());
            return;
        }
        if (const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId)) {
            if (state->uvEditMode ? SupportsUvEdit(sel->shape) : SupportsFreeViewportTransform(sel->shape)) {
                StartModalTransform(window, *state, *sel, Transform3DMode::Grab);
            }
        }
        return;
    }

    if (key == GLFW_KEY_R && (mods & GLFW_MOD_CONTROL) == 0) {
        if (!state->ui.IsMouseOverNodeEditor()) {
            if (const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId)) {
                if (state->uvEditMode ? SupportsUvEdit(sel->shape) : SupportsFreeViewportTransform(sel->shape)) {
                    StartModalTransform(window, *state, *sel, Transform3DMode::Rotate);
                }
            }
        }
        return;
    }

    if (key == GLFW_KEY_S && (mods & GLFW_MOD_CONTROL) == 0 && (mods & GLFW_MOD_SHIFT) == 0) {
        if (!state->ui.IsMouseOverNodeEditor()) {
            if (const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId)) {
                if (state->uvEditMode ? SupportsUvEdit(sel->shape)
                    : (sel->shape == oge::ShapeType::Trigger || sel->shape == oge::ShapeType::Fluid)) {
                    StartModalTransform(window, *state, *sel, Transform3DMode::Scale);
                }
            }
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

    if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_PRESS) {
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

        float closestDist = std::numeric_limits<float>::max();
        uint32_t closestId = 0;

        for (const auto& obj : state->scene.objects) {
            float hitDist = 0.0f;
            if (oge::IntersectRaySceneObject(rayOrigin, rayDir, state->scene, obj, hitDist)) {
                if (hitDist < closestDist) {
                    closestDist = hitDist;
                    closestId = obj.id;
                }
            }
        }

        state->selectedObjectId = closestId;
        if (const oge::SceneObject* picked = state->scene.FindById(closestId)) {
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

void RunBakeLights(AppState& state, uint32_t materialId) {
    oge::OgreMaterialGraph& graph = state.materials.GetOrCreateGraph(materialId);
    const oge::EvaluatedOgreSurface surf = state.materials.EvaluateSurface(materialId);
    if (!surf.useLightBaker) return;

    int lightCount = 0;
    for (const auto& obj : state.scene.objects) {
        if (obj.shape == oge::ShapeType::Light) ++lightCount;
    }

    int totalVerts = 0;
    size_t bakedFramesCount = 1;
    for (const auto& obj : state.scene.objects) {
        if (obj.shape == oge::ShapeType::Light || obj.shape == oge::ShapeType::Curve || obj.shape == oge::ShapeType::Empty) {
            continue;
        }
        if (obj.materialId != materialId) continue;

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
    std::cout << "[OGE] Imported .blend '" << scene.name << "': objects=" << scene.objects.size()
              << ", meshAssets=" << scene.meshAssets.size() << '\n';
    return scene.objects.empty() ? 1 : 0;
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

    // Verify Audio attenuation + occlusion
    oge::Camera cam;
    cam.FrameScene(glm::vec3(0.0f, -8.0f, 1.5f), 2.0f, -1.57f, 0.0f); // Positioned at y ~ -10 looking +Y through MuroOclusor
    oge::AudioEngine audio;
    for (int step = 0; step < 30; ++step) {
        audio.Update(scene, cam, 1.0f / 60.0f);
    }
    const auto* gOut = scene.FindById(7);
    const auto* lOut = scene.FindById(8);
    const bool audioOk = gOut && lOut &&
        std::abs(gOut->audio.effectiveGain - 0.8f) < 0.01f &&
        gOut->audio.occludingHits == 0 &&
        lOut->audio.occludingHits >= 1 &&
        lOut->audio.effectiveGain < gOut->audio.effectiveGain * 0.5f;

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
                        projIn.materials.EvaluateSurface(42).surfaceType == oge::OgreNodeType::Emissive;
    std::error_code ecDel;
    std::filesystem::remove(tempOgePath, ecDel);

    std::cout << "[OGE] PEGO SelfTest: softVerts=" << (sbObj ? sbObj->softBodyDeformedVertices.size() : 0)
              << ", motorDelta=" << (rotObj ? glm::length(rotObj->rotation - rotObj->initialRotation) : 0.0f)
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
    const bool swimActiveOk = (session.LastDebugState().find("Nadando") != std::string::npos);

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

    // 7. Test read-only in-memory import on 1A.oge (if present) and UTF-8 accented folder path
    bool scene1aImportOk = true;
    if (std::filesystem::exists("C:/OGE/demo_scenes/1A.oge") &&
        std::filesystem::exists("C:/OGE/character_and_animations")) {
        oge::Scene s1a;
        std::string err1a;
        int cnt1a = 0;
        scene1aImportOk = oge::LoadOgeScene("C:/OGE/demo_scenes/1A.oge", s1a, &err1a) &&
                          !s1a.characterAssets.empty() &&
                          oge::ImportMixamoAnimationsFolder(
                              "C:/OGE/character_and_animations",
                              s1a.characterAssets.front(),
                              cnt1a,
                              &err1a) &&
                          cnt1a > 0;
        if (!scene1aImportOk) std::cerr << "[OGE] 1A.oge import error: " << err1a << "\n";
    }

    bool utf8FolderImportOk = true;
    if (std::filesystem::exists("C:/OGE/character_and_animations/Idle.fbx")) {
        std::error_code ecU;
        const std::filesystem::path utfDir = std::filesystem::temp_directory_path(ecU) / L"oge_anim_\u00F1_\u00E1rbol";
        std::filesystem::create_directories(utfDir, ecU);
        std::filesystem::copy_file(
            "C:/OGE/character_and_animations/Idle.fbx",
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
    }

    // 8. Test AppState::FinalizeCompletedFbxJob end-to-end (Character + Animations async flow)
    bool asyncJobUiFlowOk = true;
    if (std::filesystem::exists("C:/OGE/character_and_animations/ChICO.fbx")) {
        AppState jobState;
        jobState.fbxJob.kind = AppState::AsyncFbxJob::Kind::Character;
        jobState.fbxJob.ok = false;
        jobState.fbxJob.errorMsg.clear();
        jobState.fbxJob.resultChar = oge::CharacterAsset{};
        jobState.fbxJob.active = true;
        jobState.fbxJob.completed = false;
        jobState.fbxJob.worker = std::thread([&jobState]() {
            jobState.fbxJob.ok = oge::ImportRiggedCharacterFbx(
                "C:/OGE/character_and_animations/ChICO.fbx",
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
                    "C:/OGE/character_and_animations",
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

        if (geomNodesInstancedPhysicsOk && std::filesystem::exists("C:/OGE/demo_scenes/2A.oge")) {
            oge::Scene s2a;
            std::string err2a;
            if (oge::LoadOgeScene("C:/OGE/demo_scenes/2A.oge", s2a, &err2a)) {
                glm::vec3 sampleInstPos(0.0f);
                bool foundInst = false;
                for (auto& o : s2a.objects) {
                    if (!o.instanceFrames.empty() && !o.instanceFrames.front().transforms.empty()) {
                        o.pegoType = oge::PegoPhysicsType::Static;
                        o.physicsEnabled = true;
                        o.motion = oge::MotionType::Static;
                        const glm::mat4 m = glm::translate(glm::mat4(1.0f), o.position) *
                            glm::mat4_cast(o.rotation) * glm::scale(glm::mat4(1.0f), o.scale) *
                            o.instanceFrames.front().transforms.front();
                        sampleInstPos = glm::vec3(m[3]);
                        foundInst = true;
                        break;
                    }
                }
                if (foundInst) {
                    oge::PhysicsWorld p2a;
                    p2a.BuildFromScene(s2a);
                    const auto hit2a = p2a.RaycastScene(s2a, sampleInstPos + glm::vec3(0, 0, 20.0f), glm::vec3(0, 0, -1), 40.0f);
                    geomNodesInstancedPhysicsOk = geomNodesInstancedPhysicsOk && hit2a.hit;
                }
            }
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
        undoDeleteUvOk = deletedTrig && restoredTrig && uvApplied && uvUndone;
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

    // 13. Test FEGO PS2 fluid simulation (Container + Inflow + Outflow + Initial + Effector + Lava preset + v8 save/load)
    bool fegoFluidPs2Ok = false;
    {
        oge::Scene fScene;
        oge::SceneObject cont;
        cont.id = 1;
        cont.name = "Contenedor FEGO";
        cont.shape = oge::ShapeType::Fluid;
        cont.fluid.role = oge::FegoFluidRole::Container;
        cont.fluid.sizeX = 10.0f;
        cont.fluid.sizeY = 10.0f;
        cont.fluid.maxDepth = 4.0f;
        cont.fluid.ps2Resolution = 2.0f;
        oge::ApplyFegoPreset(cont.fluid, oge::FegoPs2Preset::WaterPS2);
        cont.position = glm::vec3(0, 0, 2.0f);
        fScene.objects.push_back(cont);

        oge::SceneObject inflow;
        inflow.id = 2;
        inflow.name = "Emisor FEGO";
        inflow.shape = oge::ShapeType::Fluid;
        inflow.fluid.role = oge::FegoFluidRole::Inflow;
        inflow.fluid.emitRateMetersPerSec = 2.5f;
        inflow.halfExtents = glm::vec3(1.2f, 1.2f, 1.2f);
        inflow.position = glm::vec3(0.0f, 0.0f, 1.2f);
        fScene.objects.push_back(inflow);

        oge::FegoFluidWorld fego;
        fego.BuildFromScene(fScene, nullptr);
        for (int i = 0; i < 45; ++i) {
            fego.Step(fScene, nullptr, 1.0f / 60.0f, static_cast<float>(i) / 60.0f);
        }
        const auto& cOut = fScene.objects[0];
        const bool simVertsOk = !cOut.fluidRenderVertices.empty() &&
                                cOut.fluid.gridCellsX > 8 && cOut.fluid.gridCellsX <= 56;
        bool allFinite = true;
        for (const auto& rv : cOut.fluidRenderVertices) {
            if (!std::isfinite(rv.position.z) || !std::isfinite(rv.color.r)) {
                allFinite = false;
                break;
            }
        }
        oge::ApplyFegoPreset(fScene.objects[0].fluid, oge::FegoPs2Preset::LavaPS2);
        const bool lavaPresetOk = (fScene.objects[0].fluid.emissiveBoost > 1.0f);

        const std::string tempFego = (std::filesystem::temp_directory_path() / "oge_fego_v8_test.oge").string();
        std::string fErr;
        oge::Scene fReload;
        const bool rtFego = oge::SaveOgeScene(tempFego, fScene, &fErr) &&
                            oge::LoadOgeScene(tempFego, fReload, &fErr) &&
                            fReload.objects.size() == 2 &&
                            fReload.objects[0].shape == oge::ShapeType::Fluid &&
                            fReload.objects[0].fluid.preset == oge::FegoPs2Preset::LavaPS2 &&
                            fReload.objects[1].fluid.role == oge::FegoFluidRole::Inflow;
        std::filesystem::remove(tempFego, ecDel);
        fegoFluidPs2Ok = simVertsOk && allFinite && lavaPresetOk && rtFego;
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
              << ", fegoFluidPs2Ok=" << fegoFluidPs2Ok << "\n";

    physics.Clear();
    oge::PhysicsWorld::ShutdownEngineGlobals();
    return (walkedMoved && aimPaused && aimKeptOnOneBtn && aimReleased && jumpedOk && crateFloatsOk &&
            springArmPulledIn && skinValidOk && stairsClimbedOk && stairEdgeStayOk &&
            fTriggerSuppressOk && fStillSuppressedOk && fAnimAfterCooldownOk &&
            swimActiveOk && roundtripOk && scene1aImportOk && utf8FolderImportOk &&
            asyncJobUiFlowOk && geomNodesInstancedPhysicsOk && cameraCullingAndV7Ok &&
            undoDeleteUvOk && entornoRainGrassCullingOk && fegoFluidPs2Ok) ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 3 && std::strcmp(argv[1], "--generate-demo") == 0) {
        return RunDemoGenerator(argv[2]);
    }
    if (argc >= 3 && std::strcmp(argv[1], "--generate-character-demo") == 0) {
        return RunCharacterDemoGenerator(argv[2]);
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

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    if (!oge::LoadOpenGLFunctions()) {
        std::cerr << "[OGE] Failed to load OpenGL 3.3 functions.\n";
        glfwDestroyWindow(window);
        oge::PhysicsWorld::ShutdownEngineGlobals();
        glfwTerminate();
        return 1;
    }

    AppState state;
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
                    dt
                );
                state.playMouseDx = 0.0f;
                state.playMouseDy = 0.0f;
            }
        }

        oge::StepPlaySimulation(
            state.scene, state.physics, state.animatedBakedLights, state.renderer, dt, &state.audio, &state.camera,
            (state.grassPaintObjectId == 0) ? &state.fegoFluids : nullptr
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
            state.grassPaintObjectId
        );
        const bool anyItemActiveNow = !state.playMode && state.ui.IsAnyItemActive();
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
                       !actions.fegoAddEffectorRequested) {
                const auto curSnap = state.CaptureUndoEntry("Edicion", false);
                if (AppState::UndoEntriesDiffer(preUiSnapshot, curSnap)) {
                    state.PushUndoSnapshot(std::move(preUiSnapshot));
                }
            }
        } else {
            state.uiDragTracking = false;
        }

        // Finalize any completed background FBX import job safely on the main thread
        state.FinalizeCompletedFbxJob();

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

        auto spawnTriggerBox = [&](const std::string& baseName, oge::TriggerActionType act, const glm::vec3& halfExt, const glm::vec3& pos) {
            state.PushCurrentUndoSnapshot("Anadir " + baseName);
            oge::SceneObject trigObj;
            trigObj.id = state.scene.NextObjectId();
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
            state.physics.BuildFromScene(state.scene);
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
            state.physics.BuildFromScene(state.scene);
            state.statusMessage = wObj.name + " agregado (agua con flotacion PEGO)";
            state.statusIsError = false;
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

        if (actions.importAnimationsFolderRequested && !state.scene.characterAssets.empty() && !state.fbxJob.active.load()) {
            std::string folderPath;
            if (oge::OpenFolderDialog(window, "OGE - Seleccionar Carpeta de Animaciones Mixamo (.fbx)", folderPath)) {
                state.fbxJob.JoinIfNeeded();
                state.fbxJob.kind = AppState::AsyncFbxJob::Kind::Animations;
                state.fbxJob.ok = false;
                state.fbxJob.errorMsg.clear();
                state.fbxJob.importedAnimCount = 0;

                // Snapshot only rig metadata + existing clips (avoid copying 3D mesh vertices across threads)
                const oge::CharacterAsset& src = state.scene.characterAssets.front();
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

        if (actions.applyCharacterPhysicsRequested && !state.scene.characterAssets.empty()) {
            state.PushCurrentUndoSnapshot("Aplicar Fisicas de Personaje");
            oge::CharacterAsset& ch = state.scene.characterAssets.front();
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
            state.physics.BuildFromScene(state.scene);
            state.statusMessage = "Fisicas de Personaje Jolt (CharacterVirtual + Anti-Tunneling) activadas";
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
            state.physics.BuildFromScene(state.scene);
        }

        // Ctrl+T on selected Base node inside OGRE Node Editor (only in Objects mode)
        if (state.requestNodeTextures) {
            state.requestNodeTextures = false;
            if (!state.ui.IsEditingEnvironmentGraph()) {
                const uint32_t matId = state.ActiveMaterialId();
                oge::OgreMaterialGraph& graph = state.materials.GetOrCreateGraph(matId);
                oge::OgreNode* selNode = graph.FindNode(graph.selectedNodeId);
                if (selNode && selNode->type == oge::OgreNodeType::Base) {
                    std::vector<std::string> imgPaths;
                    if (oge::OpenImageFilesDialog(window, imgPaths)) {
                        std::string summary;
                        const auto imported = state.textures.ImportTexturesSmart(imgPaths, &summary);
                        if (!imported.empty()) {
                            for (size_t idx = 0; idx < imported.size(); ++idx) {
                                const auto& item = imported[idx];
                                const glm::vec2 pos = selNode->canvasPos + glm::vec2(-260.0f, static_cast<float>(idx) * 110.0f);
                                const uint32_t texNodeId = graph.AddNode(oge::OgreNodeType::TextureImage, pos);
                                if (oge::OgreNode* tNode = graph.FindNode(texNodeId)) {
                                    tNode->textureId = item.textureId;
                                }
                                const int targetSock = static_cast<int>(item.primaryRole);
                                graph.AddOrReplaceLink(texNodeId, 0, selNode->id, targetSock);
                                if (item.alsoConnectAlpha) {
                                    graph.AddOrReplaceLink(texNodeId, 1, selNode->id, 1);
                                }
                            }
                            state.statusMessage = summary;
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
