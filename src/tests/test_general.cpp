// Demo generators and headless checks: physics demo, .blend import, EXR, game export, PEGO + audio.
// Moved verbatim from src/main.cpp during the Step 3 reorganisation (no behaviour change).

#include "tests/self_tests.hpp"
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

namespace oge_editor {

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

    // UV import (OGEB "UVS1" block): every mesh with an active UV map must keep one UV per vertex
    size_t uvMeshes = 0;
    for (const auto& a : scene.meshAssets) {
        if (!a.uvs.empty() && a.uvs.size() == a.vertices.size()) ++uvMeshes;
    }
    std::cout << "[OGE] .blend: " << scene.objects.size() << " objetos, " << scene.meshAssets.size()
              << " mallas, " << uvMeshes << " con UV\n";
    if (uvMeshes == 0) {
        std::cerr << "[OGE] Blend import: ninguna malla trajo coordenadas UV\n";
        return 1;
    }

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

} // namespace oge_editor
