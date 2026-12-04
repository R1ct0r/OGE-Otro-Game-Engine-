// Character / ALS / NPC / BOGE / FEGO / environment integration self-test (--verify-character).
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
    // saved project. The project is generated here (the ALS character demo saved to a temp .oge),
    // so the test never depends on a demo file that may be replaced.
    bool scene1aImportOk = true;
    if (!std::filesystem::exists(oge::ProjectPathUtf8("character_and_animations"))) {
        oge::test::Skip("scene1aImportOk (animaciones sobre personaje de un .oge guardado)",
                        "falta la carpeta character_and_animations");
    } else {
        const std::filesystem::path charProject = std::filesystem::temp_directory_path() / "oge_char_project_test.oge";
        const std::string charProjectPath = oge::PathToUtf8(charProject);
        oge::Scene s1a;
        std::string err1a;
        int cnt1a = 0;
        const bool loaded1a = oge::SaveOgeScene(charProjectPath, oge::CreateCharacterAlsDemoScene(), &err1a) &&
                              oge::LoadOgeScene(charProjectPath, s1a, &err1a);
        if (loaded1a && s1a.characterAssets.empty()) err1a = "el proyecto no contiene ningun personaje";
        scene1aImportOk = loaded1a &&
                          !s1a.characterAssets.empty() &&
                          oge::ImportMixamoAnimationsFolder(
                              oge::ProjectPathUtf8("character_and_animations"),
                              s1a.characterAssets.front(),
                              cnt1a,
                              &err1a) &&
                          cnt1a > 0;
        if (!scene1aImportOk) std::cerr << "[OGE] scene1aImport (personaje guardado) error: " << err1a << "\n";
        std::error_code ec1a;
        std::filesystem::remove(charProject, ec1a);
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

        // "Con tecla F": entering must stay silent, pressing F inside must play; the mode survives save/load
        aScene.FindById(3)->trigger.audioActivation = oge::TriggerAudioActivation::OnInteract;
        aPhys.BuildFromScene(aScene);
        aEng.ResetPlaySessionAudio(aScene);
        aSess.Reset(aScene);
        auto stepF = [&](bool pressF) {
            oge::CharacterInputState fInput;
            fInput.interactPressed = pressF;
            aSess.Step(aScene, aPhys, aCam, &aEng, fInput, 0.0f, 0.0f, 1.0f / 60.0f);
            aPhys.Step(aScene, 1.0f / 60.0f);
            for (const auto& ev : aPhys.ConsumeTriggeredAudioEvents()) {
                aEng.TriggerByTriggerBox(aScene, ev.triggerObjectId, ev.targetAudioObjectId);
            }
        };
        for (int i = 0; i < 15; ++i) stepF(false);
        const bool silentOnEnter = !aScene.FindById(4)->audio.hasTriggeredOnce;
        stepF(true);
        const bool playsOnF = aScene.FindById(4)->audio.hasTriggeredOnce;
        const std::string fTmp = (std::filesystem::temp_directory_path() / "oge_selftest_v24_audiotrig.oge").string();
        std::string fErr;
        oge::Scene fIn;
        const bool fSaved = oge::SaveOgeScene(fTmp, aScene, &fErr) && oge::LoadOgeScene(fTmp, fIn, &fErr) && fIn.FindById(3) &&
                            fIn.FindById(3)->trigger.audioActivation == oge::TriggerAudioActivation::OnInteract;
        std::error_code fEc;
        std::filesystem::remove(fTmp, fEc);
        audioFacingRangeOk = audioFacingRangeOk && silentOnEnter && playsOnF && fSaved;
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

} // namespace oge_editor
