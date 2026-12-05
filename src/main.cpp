// OGE editor entry point: window creation, main loop and UI action handling.
// Editor state lives in editor/app_state.hpp, operations in editor/editor_*.cpp,
// and the engine self-tests in the separate OGE_Tests executable (src/tests/).

#include "editor/editor_ui_actions.hpp"
#include "procgen/terrain_world.hpp"

#include "animation/scene_evaluator.hpp"
#include "audio/audio_engine.hpp"
#include "character/fbx_importer.hpp"
#include "core/file_dialog.hpp"
#include "core/high_performance_gpu.hpp"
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
    glfwSetDropCallback(window, DropCallback);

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

    // Installed addons (<OGE>/addons) are always active
    InitAddons(state);

    // "OGE.exe proyecto.oge": open a project passed on the command line (e.g. double-click / drag onto the exe)
    if (argc >= 2 && argv[1][0] != '-') {
        const std::filesystem::path argPath(argv[1]);
        std::error_code argEc;
        if (std::filesystem::is_regular_file(argPath, argEc) && argPath.extension() == ".oge") {
            const std::string projectPath = oge::PathToUtf8(std::filesystem::absolute(argPath, argEc));
            oge::GameBundle startupProject;
            std::string loadError;
            if (oge::LoadOgeProject(projectPath, startupProject, &loadError)) {
                state.LoadProjectIntoEngine(std::move(startupProject), projectPath);
            } else {
                state.statusMessage = loadError;
                state.statusIsError = true;
            }
        }
    }

    double lastTime = glfwGetTime();

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        const double now = glfwGetTime();
        // Capped: a single long frame (loading, a hitch) must not make characters tunnel through the floor
        const float dt = std::min(static_cast<float>(now - lastTime), 0.1f);
        lastTime = now;

        if (state.camTweenActive && !state.playMode) {
            if (state.middleDragging) {
                state.camTweenActive = false;
                state.camTweenToOrtho = false;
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
                    if (state.camTweenToOrtho) {
                        // Blender Auto Perspective: the axis view ends flattened (orthographic)
                        if (!state.camera.IsOrthographic()) state.orthoIsAuto = true;
                        state.camera.SetOrthographic(true);
                        state.camTweenToOrtho = false;
                    }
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
            if (state.cinematicPlayer.Step(state.scene, state.physics, state.camera, state.characterSession, dt, &state.audio)) {
                state.playMouseDx = 0.0f;
                state.playMouseDy = 0.0f;
            } else if (!state.scene.characterAssets.empty()) {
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
            state.cinematicPlayer.BlendToGameplay(state.camera, dt);
        }

        state.extrasPreview.Update(state.scene, state.extraPreviewObject, state.extraPreviewClip, state.playMode, dt);
        state.cinematicEditor.Update(state, dt);

        oge::StepPlaySimulation(
            state.scene, state.physics, state.animatedBakedLights, state.renderer, dt, &state.audio, &state.camera,
            (state.grassPaintObjectId == 0) ? &state.fegoFluids : nullptr,
            state.playMode ? &state.bogeBlast : nullptr,
            state.playMode ? &state.zegoLive : nullptr
        );
        oge::SyncTerrain(state.scene);
        state.camera.SetFarPlane(state.scene.terrainWorld ? state.scene.terrain.viewDistance + 250.0f : 300.0f);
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
                guide.origin = state.transformItems.size() > 1 ? state.transformPivot : sel->position;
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
        if (!state.playMode) guide.alsoSelected = state.multiSelectedIds;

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
            state.playMode || state.cinematicEditor.Editing()
        );

        const bool uiHadActiveItem = !state.playMode && state.uiDragTracking;
        AppState::UndoEntry preUiSnapshot;
        if (!state.playMode && !uiHadActiveItem && !state.scene.timeline.isPlaying) {
            preUiSnapshot = state.CaptureUndoEntry("Edicion", false);
        }

        state.UpdateZegoPanelStatus();
        {
            std::string viewLabel;
            if (!state.playMode && state.camera.IsOrthographic()) {
                constexpr float kPi = 3.14159265359f;
                constexpr float kHalfPi = 1.57079632679f;
                auto sameAngle = [](float a, float b) {
                    float d = a - b;
                    while (d > kPi) d -= 2.0f * kPi;
                    while (d < -kPi) d += 2.0f * kPi;
                    return std::abs(d) < 0.02f;
                };
                const float yaw = state.camera.Yaw();
                const float pitch = state.camera.Pitch();
                const char* side = "";
                if (std::abs(pitch - kHalfPi) < 0.02f) side = " · Superior";
                else if (std::abs(pitch + kHalfPi) < 0.02f) side = " · Inferior";
                else if (std::abs(pitch) < 0.02f) {
                    if (sameAngle(yaw, -kHalfPi)) side = " · Frontal";
                    else if (sameAngle(yaw, kHalfPi)) side = " · Posterior";
                    else if (sameAngle(yaw, 0.0f)) side = " · Derecha";
                    else if (sameAngle(yaw, kPi)) side = " · Izquierda";
                }
                viewLabel = std::string("Ortográfica") + side;
            }
            state.ui.SetViewportViewLabel(viewLabel);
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
        const bool objectBox = !state.playMode && state.boxSelecting; // Box selection of objects
        const bool showBox = objectBox || (!state.playMode && state.materialAssignObjectId != 0 && state.matAssignBoxSelecting);
        const glm::vec2 boxA = objectBox ? state.boxSelectStart : state.matAssignBoxStart;
        const glm::vec2 boxB = objectBox ? state.boxSelectEnd : state.matAssignBoxEnd;
        const glm::vec2 boxMin = glm::min(boxA, boxB);
        const glm::vec2 boxMax = glm::max(boxA, boxB);
        state.ui.SetMultiSelection(state.playMode ? std::vector<uint32_t>{} : state.SelectedObjectIds());
        state.ui.nogeScale = state.renderer.LastNogeScale();
        state.ui.nogeGpuMs = state.renderer.LastNogeGpuMs();
        oge::SceneObject* selectedObj = state.scene.FindById(state.selectedObjectId);
        const bool cinematicWasOpen = state.cinematicEditor.Open();
        const bool cinematicEditing = state.cinematicEditor.Editing();
        oge::UIActions actions;
        if (!cinematicEditing) actions = state.ui.Draw(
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
        if (!cinematicEditing) state.activeMaterialSlotIdx = actions.activeMaterialSlotIdx;
        state.cinematicEditor.DrawUi(state, cinematicEditing ? uiMsg : std::string(), uiErr);
        const bool anyItemActiveNow = !state.playMode && state.ui.IsAnyItemActive();
        state.scene.ogreSettings.bloomIntensity = state.ogreBloomIntensity;
        state.scene.ogreSettings.defocusBlur = state.ogreBlurIntensity;
        state.ui.EndFrame();

        if (!state.playMode && !state.scene.timeline.isPlaying && !cinematicWasOpen) {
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

        state.extraPreviewObject = actions.extraPreviewObject;
        state.extraPreviewClip = actions.extraPreviewClip;

        // Imports, saves and syncs wait until the cinematic is closed and the scene is back as it was
        if (!cinematicEditing && !state.cinematicEditor.Editing()) HandleUiActions(window, state, actions, dt, lastTime);

        glfwSwapBuffers(window);
    }

    state.fbxJob.JoinIfNeeded();
    state.blendSyncJob.JoinIfNeeded();
    state.bogeBlast.Clear(&state.physics);
    state.physics.Clear();
    state.audio.Shutdown();
    ShutdownAddons(state);
    state.textures.Shutdown();
    state.ui.Shutdown();
    state.renderer.Shutdown();
    glfwDestroyWindow(window);
    oge::PhysicsWorld::ShutdownEngineGlobals();
    glfwTerminate();
    oge::ShutdownMainThreadStaCom(didInitComSta);
    return 0;
}
