// OGE editor entry point: window creation, main loop and UI action handling.
// Editor state lives in editor/app_state.hpp, operations in editor/editor_*.cpp,
// and the engine self-tests in the separate OGE_Tests executable (src/tests/).

#include "editor/editor_actions.hpp"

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

using namespace oge_editor;

int main(int argc, char** argv) {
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
