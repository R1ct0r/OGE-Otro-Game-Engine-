// Character controller self-test (--verify-character-controls): PEGO CharacterVirtual behaviour
// (standing, jumping from rest, walking, steps) without needing the FBX character files.

#include "tests/self_tests.hpp"

#include "character/als_animator.hpp"
#include "physics/physics_world.hpp"
#include "runtime/game_runner.hpp"
#include "runtime/npc_navigation.hpp"
#include "scene/camera.hpp"
#include "character/fbx_importer.hpp"
#include "scene/oge_format.hpp"
#include "scene/pego_demo_scenes.hpp"
#include "core/paths.hpp"
#include <filesystem>
#include "scene/scene.hpp"
#include <iostream>
#include <string>

namespace oge_editor {

namespace {

oge::SceneObject MakeCtrlFloor() {
    oge::SceneObject floor;
    floor.id = 1;
    floor.name = "Suelo";
    floor.shape = oge::ShapeType::Box;
    floor.halfExtents = glm::vec3(30.0f, 30.0f, 0.25f);
    floor.initialPosition = floor.position = glm::vec3(0.0f, 0.0f, -0.25f);
    oge::ApplyPegoPreset(floor, oge::PegoPreset::Concrete);
    return floor;
}

oge::SceneObject MakeCtrlCharacter(const glm::vec3& pos) {
    oge::SceneObject ch;
    ch.id = 2;
    ch.name = "Jugador";
    ch.shape = oge::ShapeType::Character;
    ch.halfExtents = glm::vec3(0.4f, 0.4f, 0.9f);
    ch.initialPosition = ch.position = pos;
    ch.physicsEnabled = true;
    ch.pegoType = oge::PegoPhysicsType::Kinematic;
    ch.motion = oge::MotionType::Kinematic;
    return ch;
}

oge::SceneObject* FindObj(oge::Scene& s, uint32_t id) {
    for (auto& o : s.objects) {
        if (o.id == id) return &o;
    }
    return nullptr;
}

/// Jump while standing still: the jump must lift the character at least 0.8 m (jump speed 5 m/s -> ~1.27 m).
bool JumpFromRestTest(const glm::vec3& start, const char* label) {
    oge::Scene scene;
    scene.objects.push_back(MakeCtrlFloor());
    scene.objects.push_back(MakeCtrlCharacter(start));
    oge::PhysicsWorld physics;
    if (!physics.BuildFromScene(scene)) return false;
    oge::SceneObject* c = FindObj(scene, 2);
    const float dt = 1.0f / 60.0f;
    for (int f = 0; f < 60; ++f) {
        physics.Step(scene, dt);
        physics.StepCharacter(scene, *c, glm::vec3(0.0f), false, 5.0f, false, 0.35f, dt);
    }
    const float restZ = c->position.z;
    const bool groundedAtRest = physics.GetCharacterState(2).grounded;
    float peak = restZ;
    for (int f = 0; f < 90; ++f) {
        physics.Step(scene, dt);
        physics.StepCharacter(scene, *c, glm::vec3(0.0f), f == 0, 5.0f, false, 0.35f, dt);
        peak = std::max(peak, c->position.z);
    }
    const bool ok = groundedAtRest && (peak - restZ) > 0.8f;
    std::cout << "[OGE] Salto desde reposo (" << label << "): apoyado=" << groundedAtRest << " reposo z=" << restZ
              << " altura del salto=" << (peak - restZ) << " m -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

/// Jump buffer: Space pressed ~0.25 m before landing must still jump once the feet touch the ground.
bool JumpBufferTest() {
    oge::Scene scene;
    scene.objects.push_back(MakeCtrlFloor());
    scene.objects.push_back(MakeCtrlCharacter(glm::vec3(0.0f, 0.0f, 1.2f)));
    oge::PhysicsWorld physics;
    if (!physics.BuildFromScene(scene)) return false;
    oge::SceneObject* c = FindObj(scene, 2);
    const float dt = 1.0f / 60.0f;
    bool pressed = false;
    bool landed = false;
    float peakAfterLanding = 0.0f;
    for (int f = 0; f < 150; ++f) {
        const bool press = !pressed && c->position.z < 0.25f && physics.GetCharacterState(2).linearVelocity.z < -0.5f;
        if (press) pressed = true;
        physics.Step(scene, dt);
        physics.StepCharacter(scene, *c, glm::vec3(0.0f), press, 5.0f, false, 0.35f, dt);
        if (pressed && c->position.z < 0.05f) landed = true;
        if (landed) peakAfterLanding = std::max(peakAfterLanding, c->position.z);
    }
    const bool ok = pressed && peakAfterLanding > 0.8f;
    std::cout << "[OGE] Salto anticipado (pulsado justo antes de aterrizar): altura=" << peakAfterLanding << " m -> "
              << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

/// Coyote time: Space pressed 3 frames after walking off a ledge must still jump.
bool CoyoteJumpTest() {
    oge::Scene scene;
    oge::SceneObject floor = MakeCtrlFloor();
    floor.halfExtents = glm::vec3(5.0f, 5.0f, 0.25f);
    floor.initialPosition = floor.position = glm::vec3(-5.0f, 0.0f, 1.75f); // top at z=2, edge at x=0
    oge::SceneObject below = MakeCtrlFloor();
    below.id = 3;
    scene.objects.push_back(floor);
    scene.objects.push_back(below);
    scene.objects.push_back(MakeCtrlCharacter(glm::vec3(-1.5f, 0.0f, 2.0f)));
    oge::PhysicsWorld physics;
    if (!physics.BuildFromScene(scene)) return false;
    oge::SceneObject* c = FindObj(scene, 2);
    const float dt = 1.0f / 60.0f;
    for (int f = 0; f < 30; ++f) {
        physics.Step(scene, dt);
        physics.StepCharacter(scene, *c, glm::vec3(0.0f), false, 5.0f, false, 0.35f, dt);
    }
    int airFrames = -1;
    float maxVz = -100.0f;
    bool pressedJump = false;
    for (int f = 0; f < 120; ++f) {
        const bool airborne = !physics.GetCharacterState(2).grounded;
        if (airborne && airFrames < 0) airFrames = 0;
        const bool press = (airFrames == 3);
        if (press) pressedJump = true;
        if (airFrames >= 0) ++airFrames;
        physics.Step(scene, dt);
        physics.StepCharacter(scene, *c, glm::vec3(3.0f, 0.0f, 0.0f), press, 5.0f, false, 0.35f, dt);
        if (pressedJump) maxVz = std::max(maxVz, physics.GetCharacterState(2).linearVelocity.z);
        if (pressedJump && airFrames > 12) break;
    }
    const bool ok = pressedJump && maxVz > 3.5f;
    std::cout << "[OGE] Salto tras salir del borde (coyote): vel. vertical max=" << maxVz << " m/s -> "
              << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

/// NPC ledge jump: a 0.8 m box is jumpable (and the jump really lands on it), a 2 m wall and a
/// 0.2 m step (handled by walking up) are not.
bool NpcLedgeJumpTest() {
    auto runCase = [](float boxHeight, bool simulateJump, float& outLedgeH, float& outEndZ) {
        oge::Scene scene;
        scene.objects.push_back(MakeCtrlFloor());
        oge::SceneObject box = MakeCtrlFloor();
        box.id = 3;
        box.name = "Caja";
        box.halfExtents = glm::vec3(1.0f, 1.5f, boxHeight * 0.5f);
        box.initialPosition = box.position = glm::vec3(1.6f, 0.0f, boxHeight * 0.5f); // front face at x=0.6
        scene.objects.push_back(box);
        scene.objects.push_back(MakeCtrlCharacter(glm::vec3(0.0f, 0.0f, 0.0f)));
        oge::PhysicsWorld physics;
        outLedgeH = 0.0f;
        outEndZ = 0.0f;
        if (!physics.BuildFromScene(scene)) return false;
        oge::SceneObject* c = FindObj(scene, 2);
        const float dt = 1.0f / 60.0f;
        for (int f = 0; f < 20; ++f) {
            physics.Step(scene, dt);
            physics.StepCharacter(scene, *c, glm::vec3(0.0f), false, 5.0f, false, 0.35f, dt);
        }
        const float maxH = oge::MaxJumpableLedgeHeight(5.0f, scene.pegoGlobal.gravityZ);
        const bool found = oge::FindJumpableLedge(scene, physics, 2, c->position, glm::vec2(1.0f, 0.0f), maxH, outLedgeH);
        if (found && simulateJump) {
            for (int f = 0; f < 100; ++f) {
                physics.Step(scene, dt);
                const glm::vec3 v = (f < 39) ? glm::vec3(2.2f, 0.0f, 0.0f) : glm::vec3(0.0f);
                physics.StepCharacter(scene, *c, v, f == 0, 5.0f, false, 0.35f, dt);
            }
            outEndZ = c->position.z;
        }
        return found;
    };
    float h = 0.0f, endZ = 0.0f;
    const bool okLow = runCase(0.8f, true, h, endZ) && std::abs(h - 0.8f) < 0.05f && endZ > 0.7f;
    std::cout << "[OGE] NPC salta a cornisa de 0.8 m: altura detectada=" << h << " z final=" << endZ << " -> "
              << (okLow ? "OK" : "FALLO") << "\n";
    float h2 = 0.0f, e2 = 0.0f;
    const bool okHigh = !runCase(2.0f, false, h2, e2);
    float h3 = 0.0f, e3 = 0.0f;
    const bool okStep = !runCase(0.2f, false, h3, e3);
    std::cout << "[OGE] NPC no salta muro de 2 m ni escalon de 0.2 m -> " << ((okHigh && okStep) ? "OK" : "FALLO") << "\n";
    return okLow && okHigh && okStep;
}

/// Character demo: builds, has the player + companion NPC (when the ChICO files exist), the NPC keeps only
/// locomotion clips, the 0.6/0.9 m ledges are jumpable and the 1.6 m wall is not, and it survives save/load.
bool CharacterDemoTest() {
    bool ok = true;
    for (int i = 0; i < oge::kCharacterDemoCount; ++i) {
        oge::Scene demo;
        if (!oge::CreateCharacterDemoScene(i, demo)) return false;
        const oge::SceneObject* player = demo.FindCharacterObject();
        const oge::SceneObject* npc = demo.FindNpcObject();
        const bool hasChico = std::filesystem::exists(oge::ProjectPath("character_and_animations/ChICO.fbx"));
        bool npcClipsOk = true;
        if (const oge::CharacterAsset* na = demo.FindNpcCharacterAsset()) {
            for (const auto& c : na->animations) {
                if (c.role == oge::CharacterAnimRole::AttackPrimary || c.role == oge::CharacterAnimRole::AimShoot) npcClipsOk = false;
            }
            if (na->animations.empty()) npcClipsOk = false;
        }
        const bool charsOk = !hasChico || (player && npc && npcClipsOk);
        if (const oge::CharacterAsset* pa = demo.FindPlayableCharacterAsset()) {
            size_t offSum = 0, noBone = 0;
            for (const auto& v : pa->bindVertices) {
                float sum = 0.0f;
                for (int k = 0; k < 4; ++k) {
                    if (v.boneWeights[k] > 1e-5f && v.boneIds[k] >= 0 && static_cast<size_t>(v.boneIds[k]) < pa->bones.size()) sum += v.boneWeights[k];
                }
                if (sum < 1e-4f) ++noBone;
                else if (std::abs(sum - 1.0f) > 0.01f) ++offSum;
            }
            std::cout << "[OGE] (info) " << pa->name << ": vertices=" << pa->bindVertices.size() << " con pesos que no suman 1=" << offSum
                      << " sin hueso valido=" << noBone << "\n";
        }

        // Ledge reachability, using the same rule the NPC uses
        bool ledgesOk = true;
        {
            oge::PhysicsWorld physics;
            ledgesOk = physics.BuildFromScene(demo);
            const float maxH = oge::MaxJumpableLedgeHeight(5.0f, demo.pegoGlobal.gravityZ);
            const float xs[4] = {4.0f, 8.5f, 13.0f, 17.5f};
            const bool want[4] = {false, true, true, false};
            for (int k = 0; k < 4 && ledgesOk; ++k) {
                float h = 0.0f;
                const glm::vec3 feet(xs[k] - 2.3f, -4.0f, 0.0f);
                const bool got = oge::FindJumpableLedge(demo, physics, 0, feet, glm::vec2(1.0f, 0.0f), maxH, h);
                if (got != want[k]) ledgesOk = false;
            }
        }

        const std::string tmp = oge::PathToUtf8(std::filesystem::temp_directory_path() / "oge_char_demo_test.oge");
        oge::Scene back;
        std::string err;
        const bool ioOk = oge::SaveOgeScene(tmp, demo, &err) && oge::LoadOgeScene(tmp, back, &err) &&
                          back.objects.size() == demo.objects.size() && (back.FindNpcObject() != nullptr) == (npc != nullptr);
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
        const bool demoOk = charsOk && ledgesOk && ioOk && demo.objects.size() >= 20;
        std::cout << "[OGE] Demo Personaje " << (i + 1) << " '" << oge::CharacterDemoTitle(i) << "': objetos=" << demo.objects.size()
                  << " jugador=" << (player != nullptr) << " companero=" << (npc != nullptr) << " cornisas=" << ledgesOk
                  << " guardar/abrir=" << ioOk << " -> " << (demoOk ? "OK" : "FALLO") << "\n";
        ok = ok && demoOk;
    }
    return ok;
}

/// Full game session on the character demo: the player stands on the 0.9 m ledge and the companion NPC,
/// waiting below, must climb up after them (real AI + animation + physics path).
bool CompanionClimbsLedgeInDemoTest(bool& skipped) {
    skipped = !std::filesystem::exists(oge::ProjectPath("character_and_animations/ChICO.fbx"));
    if (skipped) return true;
    oge::Scene scene;
    if (!oge::CreateCharacterDemoScene(0, scene)) return false;
    scene.pegoGlobal.simulationActive = true;
    oge::SceneObject* player = scene.FindCharacterObject();
    oge::SceneObject* npc = nullptr;
    for (auto& o : scene.objects) {
        if (o.shape == oge::ShapeType::Npc) npc = &o;
    }
    if (!player || !npc) return false;
    player->initialPosition = player->position = glm::vec3(13.0f, -4.0f, 0.92f);
    npc->initialPosition = npc->position = glm::vec3(10.75f, -4.0f, 0.0f);
    const uint32_t npcId = npc->id;
    oge::PhysicsWorld physics;
    if (!physics.BuildFromScene(scene)) return false;
    oge::PlayCharacterSession session;
    session.Reset(scene);
    oge::Camera cam;
    cam.FrameScene(glm::vec3(12.0f, -4.0f, 1.0f), 7.0f, 1.57f, 0.25f);
    const float dt = 1.0f / 60.0f;
    bool sawJumpLabel = false;
    float npcMaxZ = 0.0f;
    for (int f = 0; f < 360; ++f) {
        oge::CharacterInputState in;
        session.Step(scene, physics, cam, nullptr, in, 0.0f, 0.0f, dt);
        physics.Step(scene, dt);
        if (const oge::SceneObject* n = scene.FindById(npcId)) {
            if (n->npc.runtimeStateLabel.find("cornisa") != std::string::npos) sawJumpLabel = true;
            npcMaxZ = std::max(npcMaxZ, n->position.z);
        }
    }
    const oge::SceneObject* n = scene.FindById(npcId);
    const float endZ = n ? n->position.z : 0.0f;
    const bool ok = sawJumpLabel && endZ > 0.8f;
    std::cout << "[OGE] Companero sube a la cornisa de 0.9 m tras el jugador (sesion de juego completa): z final=" << endZ
              << " salto=" << sawJumpLabel << " -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

/// Crouch under a low ceiling: releasing Ctrl inside the tunnel keeps the character crouched (no standing
/// through the ceiling); once out of the tunnel it stands up by itself.
bool CrouchUnderCeilingTest() {
    oge::Scene scene;
    scene.objects.push_back(MakeCtrlFloor());
    oge::SceneObject roof = MakeCtrlFloor();
    roof.id = 3;
    roof.name = "Techo";
    roof.halfExtents = glm::vec3(1.5f, 2.0f, 0.1f);
    roof.initialPosition = roof.position = glm::vec3(0.0f, 0.0f, 1.45f); // underside at 1.35 m
    scene.objects.push_back(roof);
    scene.objects.push_back(MakeCtrlCharacter(glm::vec3(-3.0f, 0.0f, 0.0f)));
    oge::PhysicsWorld physics;
    if (!physics.BuildFromScene(scene)) return false;
    oge::SceneObject* c = FindObj(scene, 2);
    const float dt = 1.0f / 60.0f;
    auto step = [&](const glm::vec3& v, bool crouch, int frames) {
        for (int f = 0; f < frames; ++f) {
            physics.Step(scene, dt);
            physics.StepCharacter(scene, *c, v, false, 5.0f, crouch, 0.35f, dt);
        }
    };
    step(glm::vec3(0.0f), false, 20);
    step(glm::vec3(1.5f, 0.0f, 0.0f), true, 120);       // crouch-walk to x ~0 (under the roof)
    const float underX = c->position.x;
    step(glm::vec3(0.0f), false, 30);                   // release Ctrl under the roof
    const bool stayedCrouched = physics.IsCharacterCrouched(2);
    step(glm::vec3(1.5f, 0.0f, 0.0f), false, 150);      // walk out (no Ctrl)
    const bool stoodUp = !physics.IsCharacterCrouched(2);
    const bool ok = std::abs(underX) < 1.2f && stayedCrouched && stoodUp && c->position.x > 2.0f;
    std::cout << "[OGE] Agachado bajo techo bajo: x bajo techo=" << underX << " sigue agachado=" << stayedCrouched
              << " se levanta al salir=" << stoodUp << " -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

oge::CharacterAnimClip MakePhaseClip(uint32_t id, oge::CharacterAnimRole role, int frames) {
    oge::CharacterAnimClip c;
    c.id = id;
    c.role = role;
    c.name = "clip" + std::to_string(id);
    c.fps = 24.0f;
    c.frameCount = frames;
    c.boneCount = 1;
    for (int f = 0; f < frames; ++f) {
        oge::AnimBonePoseSample smp;
        smp.hasTrack = true;
        smp.localPos = glm::vec3(static_cast<float>(f) / static_cast<float>(frames - 1), 0.0f, 0.0f); // x = phase
        c.samples.push_back(smp);
    }
    return c;
}

/// Walk -> Run must keep the step phase (the bone's x stores the cycle phase 0..1).
bool LocomotionPhaseMatchTest() {
    oge::CharacterAsset ch;
    ch.id = 1;
    ch.bones.resize(1);
    ch.bones[0].name = "mixamorig:Hips";
    ch.bindVertices.resize(3);
    ch.walkSpeed = 1.5f;
    ch.runSpeed = 4.0f;
    ch.animations.push_back(MakePhaseClip(10, oge::CharacterAnimRole::Idle, 25));
    ch.animations.push_back(MakePhaseClip(11, oge::CharacterAnimRole::Walk, 25)); // 1.0 s cycle
    ch.animations.push_back(MakePhaseClip(12, oge::CharacterAnimRole::Run, 13));  // 0.5 s cycle
    oge::AlsAnimator anim;
    anim.Reset(ch);
    oge::CharacterInputState in;
    in.moveForward = true;
    oge::CharacterPhysicsState ph;
    ph.isGrounded = true;
    ph.horizontalVelocity = glm::vec3(0.0f, -ch.walkSpeed, 0.0f);
    const float dt = 1.0f / 100.0f;
    for (int i = 0; i < 30; ++i) anim.Update(ch, in, ph, nullptr, dt); // walk phase ~0.29
    in.runHeld = true;
    ph.horizontalVelocity = glm::vec3(0.0f, -ch.runSpeed, 0.0f);
    for (int i = 0; i < 25; ++i) anim.Update(ch, in, ph, nullptr, dt); // +0.25 s of run = +0.5 phase
    const float phase = anim.CurrentBoneLocalPos(0).x;
    // Kept phase: ~0.29 + 0.5 = ~0.79. Restarted at frame 0 it would be ~0.5.
    const bool ok = phase > 0.68f && phase < 0.9f;
    std::cout << "[OGE] Fase de pasos caminar->correr: fase=" << phase << " (esperado ~0.79) -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

/// Landing: a hard fall plays a short landing (jump clip end) before idle; a tiny drop goes straight to idle.
bool LandingRecoveryTest() {
    oge::CharacterAsset ch;
    ch.id = 1;
    ch.bones.resize(1);
    ch.bones[0].name = "mixamorig:Hips";
    ch.bindVertices.resize(3);
    ch.animations.push_back(MakePhaseClip(10, oge::CharacterAnimRole::Idle, 25));
    ch.animations.push_back(MakePhaseClip(13, oge::CharacterAnimRole::Jump, 30));
    auto run = [&](float fallVz, float airSec, bool moving, float& outLandingSec) {
        oge::AlsAnimator anim;
        anim.Reset(ch);
        oge::CharacterInputState in;
        in.moveForward = moving;
        oge::CharacterPhysicsState ph;
        const float dt = 1.0f / 100.0f;
        ph.isGrounded = true;
        for (int i = 0; i < 20; ++i) anim.Update(ch, in, ph, nullptr, dt);
        ph.isGrounded = false;
        ph.verticalVelocity = fallVz;
        for (int i = 0; i < static_cast<int>(airSec / dt); ++i) anim.Update(ch, in, ph, nullptr, dt);
        ph.isGrounded = true;
        ph.verticalVelocity = 0.0f;
        outLandingSec = 0.0f;
        bool backToNormal = false;
        for (int i = 0; i < 100; ++i) {
            anim.Update(ch, in, ph, nullptr, dt);
            if (anim.CurrentStateLabel() == "Aterrizando") outLandingSec += dt;
            else backToNormal = true;
        }
        return backToNormal;
    };
    float hard = 0.0f, soft = 0.0f, moving = 0.0f;
    const bool a = run(-8.0f, 0.8f, false, hard);
    const bool b = run(-1.0f, 0.15f, false, soft);
    const bool c = run(-8.0f, 0.8f, true, moving);
    const bool ok = a && b && c && hard > 0.25f && hard < 0.45f && soft == 0.0f && moving > 0.0f && moving <= 0.13f;
    std::cout << "[OGE] Aterrizaje: caida fuerte=" << hard << " s, en movimiento=" << moving << " s, pequeno escalon=" << soft
              << " s -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

/// Skinning robustness: weights summing to 0.5 must still follow the bone fully, and a vertex whose only
/// bone index is invalid must stay at its rest position (not collapse onto the origin).
bool SkinningWeightsTest() {
    oge::CharacterAsset ch;
    ch.id = 1;
    ch.bones.resize(1);
    ch.bones[0].name = "Root";
    oge::CharacterAnimClip idle;
    idle.id = 10;
    idle.role = oge::CharacterAnimRole::Idle;
    idle.fps = 24.0f;
    idle.frameCount = 2;
    idle.boneCount = 1;
    for (int f = 0; f < 2; ++f) {
        oge::AnimBonePoseSample smp;
        smp.hasTrack = true;
        smp.localPos = glm::vec3(1.0f, 0.0f, 0.0f); // bone moved +1 m in X
        idle.samples.push_back(smp);
    }
    ch.animations.push_back(idle);
    ch.bindVertices.resize(3);
    for (auto& v : ch.bindVertices) v.position = glm::vec3(0.0f, 0.0f, 1.0f);
    ch.bindVertices[0].boneIds = glm::ivec4(0, 0, 0, 0);
    ch.bindVertices[0].boneWeights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
    ch.bindVertices[1].boneIds = glm::ivec4(0, 0, 0, 0);
    ch.bindVertices[1].boneWeights = glm::vec4(0.5f, 0.0f, 0.0f, 0.0f);
    ch.bindVertices[2].boneIds = glm::ivec4(99, 0, 0, 0);
    ch.bindVertices[2].boneWeights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
    oge::AlsAnimator anim;
    anim.Reset(ch);
    oge::CharacterInputState in;
    oge::CharacterPhysicsState ph;
    oge::AlsStepResult r;
    for (int i = 0; i < 60; ++i) r = anim.Update(ch, in, ph, nullptr, 1.0f / 60.0f);
    if (r.vertices.size() != 3) return false;
    const glm::vec3 want(1.0f, 0.0f, 1.0f);
    const bool full = glm::length(r.vertices[0].position - want) < 1e-3f;
    const bool half = glm::length(r.vertices[1].position - want) < 1e-3f;
    const bool bad = glm::length(r.vertices[2].position - glm::vec3(0.0f, 0.0f, 1.0f)) < 1e-3f;
    const bool ok = full && half && bad;
    std::cout << "[OGE] Deformacion: peso completo=" << full << " pesos que no suman 1=" << half << " hueso invalido=" << bad
              << " -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

/// Feet follow the slope: ChICO standing on a 20 deg ramp tilts its feet ~20 deg; on flat ground ~0.
bool FootSlopeAlignTest(bool& skipped) {
    const std::filesystem::path chico = oge::ProjectPath("character_and_animations/ChICO.fbx");
    skipped = !std::filesystem::exists(chico);
    if (skipped) return true;
    oge::CharacterAsset ch;
    std::string err;
    if (!oge::ImportRiggedCharacterFbx(chico.string(), ch, &err)) return false;
    int animCount = 0;
    oge::ImportMixamoAnimationsFolder(oge::ProjectPath("character_and_animations").string(), ch, animCount, &err);
    ch.enableFootIK = true;
    auto tiltOn = [&](float slopeDeg, float& outPen) {
        oge::Scene scene;
        oge::SceneObject ground = MakeCtrlFloor();
        ground.halfExtents = glm::vec3(5.0f, 3.0f, 0.25f);
        ground.initialRotation = ground.rotation = glm::angleAxis(glm::radians(-slopeDeg), glm::vec3(0, 1, 0));
        ground.initialPosition = ground.position = glm::vec3(0.0f);
        scene.objects.push_back(ground);
        oge::PhysicsWorld physics;
        outPen = 0.0f;
        if (!physics.BuildFromScene(scene)) return -1.0f;
        const oge::RaycastHit top = physics.RaycastScene(scene, glm::vec3(0, 0, 3), glm::vec3(0, 0, -1), 6.0f);
        oge::SceneRaycastCallback ray = [&](const glm::vec3& o, const glm::vec3& d, float m) {
            const oge::RaycastHit h = physics.RaycastScene(scene, o, d, m);
            oge::RaycastHitResult r;
            r.hit = h.hit;
            r.point = h.position;
            r.normal = h.normal;
            r.distance = h.distance;
            return r;
        };
        oge::AlsAnimator anim;
        anim.Reset(ch);
        oge::CharacterInputState in;
        oge::CharacterPhysicsState ph;
        ph.isGrounded = true;
        ph.worldPosition = top.position;
        oge::AlsStepResult r;
        for (int i = 0; i < 90; ++i) r = anim.Update(ch, in, ph, ray, 1.0f / 60.0f);
        // Deepest sole vertex below the ground plane (character space: origin at the feet, no yaw)
        float pen = 0.0f;
        for (const auto& v : r.vertices) pen = std::max(pen, -glm::dot(v.position, top.normal));
        outPen = pen;
        return anim.LastFootTiltDeg();
    };
    float penFlat = 0.0f, penRamp = 0.0f;
    const float flat = tiltOn(0.0f, penFlat);
    const float ramp = tiltOn(20.0f, penRamp);
    const bool ok = flat >= 0.0f && flat < 2.0f && ramp > 15.0f && ramp < 22.0f && penRamp < penFlat + 0.03f;
    std::cout << "[OGE] Pies siguen la pendiente: plano=" << flat << " grados, rampa 20 grados=" << ramp
              << " (hundimiento de la suela: plano=" << penFlat << " m, rampa=" << penRamp << " m) -> "
              << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

} // namespace

/// Swimming: (a) water whose surface is BELOW z = 0 (a pool dug into the ground) floats the character at the
/// right depth (it used to float as if the surface were at z = 0: 0.5 m too high, water at the hips);
/// (b) in water too shallow to float (waist deep) the character wades on the bottom instead of "swimming"
/// standing up, and walks slower.
bool SwimDepthTest() {
    auto run = [](float floorTopZ, float surfaceZ, bool& outInWater, float& outFeet, float& outWade) {
        oge::Scene scene;
        oge::SceneObject floor;
        floor.id = 1;
        floor.name = "Fondo";
        floor.shape = oge::ShapeType::Box;
        floor.halfExtents = glm::vec3(20.0f, 20.0f, 0.25f);
        floor.position = floor.initialPosition = glm::vec3(0.0f, 0.0f, floorTopZ - 0.25f);
        oge::ApplyPegoPreset(floor, oge::PegoPreset::Concrete);
        scene.objects.push_back(floor);
        oge::SceneObject water;
        water.id = 2;
        water.name = "Agua";
        water.shape = oge::ShapeType::Box;
        const float halfZ = (surfaceZ - floorTopZ) * 0.5f;
        water.halfExtents = glm::vec3(8.0f, 8.0f, halfZ);
        water.position = water.initialPosition = glm::vec3(0.0f, 0.0f, surfaceZ - halfZ);
        oge::ApplyPegoPreset(water, oge::PegoPreset::CalmWater);
        scene.objects.push_back(water);
        oge::SceneObject ch;
        ch.id = 3;
        ch.name = "Jugador";
        ch.shape = oge::ShapeType::Character;
        ch.halfExtents = glm::vec3(0.22f, 0.22f, 0.95f);
        ch.position = ch.initialPosition = glm::vec3(0.0f, 0.0f, surfaceZ - 0.3f);
        ch.physicsEnabled = true;
        ch.pegoType = oge::PegoPhysicsType::Kinematic;
        ch.motion = oge::MotionType::Kinematic;
        scene.objects.push_back(ch);
        oge::PhysicsWorld physics;
        if (!physics.BuildFromScene(scene)) return false;
        oge::SceneObject* c = nullptr;
        for (auto& o : scene.objects) {
            if (o.id == 3) c = &o;
        }
        const float dt = 1.0f / 60.0f;
        for (int f = 0; f < 240; ++f) {
            physics.Step(scene, dt);
            physics.StepCharacter(scene, *c, glm::vec3(0.0f), false, 5.0f, false, 0.35f, dt);
        }
        const oge::PegoCharacterState st = physics.GetCharacterState(c->id);
        outInWater = st.inWater;
        outFeet = c->position.z;
        outWade = st.wadingDepth;
        return true;
    };
    // (a) deep pool below ground level: surface at -0.5 m, bottom at -4 m
    bool deepSwim = false, shallowSwim = true;
    float deepFeet = 0.0f, deepWade = 0.0f, shallowFeet = 0.0f, shallowWade = 0.0f;
    if (!run(-4.0f, -0.5f, deepSwim, deepFeet, deepWade)) return false;
    const float swimDepth = std::clamp(1.9f * 0.68f, 1.02f, 1.48f);
    const float deepErr = std::abs((-0.5f - swimDepth) - deepFeet);
    // (b) waist-deep water: bottom at -1.3 m, surface at -0.45 m (0.85 m of water)
    if (!run(-1.3f, -0.45f, shallowSwim, shallowFeet, shallowWade)) return false;
    const bool ok = deepSwim && deepErr < 0.08f && !shallowSwim && std::abs(shallowFeet + 1.3f) < 0.06f && shallowWade > 0.7f;
    std::cout << "[OGE] Nado: piscina bajo el suelo -> nadando=" << deepSwim << " pies a " << (-0.5f - deepFeet)
              << " m bajo la superficie (esperado " << swimDepth << ") | agua a la cintura -> nadando=" << shallowSwim
              << " pies en el fondo z=" << shallowFeet << " agua sobre los pies=" << shallowWade << " m (camina) -> "
              << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

/// Editor figure of the 3rd-person camera: drawn exactly where the game camera starts (P), only when the
/// camera exists, with the Blender-like shape (4 pyramid edges + frame + up triangle = 11 lines).
bool CameraGizmoTest(bool& skipped) {
    skipped = !std::filesystem::exists(oge::ProjectPath("character_and_animations/ChICO.fbx"));
    if (skipped) return true;
    oge::Scene scene;
    if (!oge::CreateCharacterDemoScene(0, scene)) return false;
    std::vector<glm::vec3> lines;
    oge::Scene noCam = scene;
    noCam.thirdPersonCamera.enabled = false;
    const bool hiddenWithoutCamera = !oge::BuildThirdPersonCameraGizmo(noCam, 16.0f / 9.0f, lines) && lines.empty();

    oge::PhysicsWorld physics;
    if (!physics.BuildFromScene(scene)) return false;
    oge::PlayCharacterSession session;
    session.Reset(scene);
    oge::Camera cam;
    cam.FrameScene(glm::vec3(0.0f), 10.0f, 0.0f, 0.3f);
    oge::CharacterInputState in;
    session.Step(scene, physics, cam, nullptr, in, 0.0f, 0.0f, 1.0f / 60.0f);
    glm::vec3 gizmoPos(0.0f), focus(0.0f);
    const bool built = oge::BuildThirdPersonCameraGizmo(scene, 16.0f / 9.0f, lines, &gizmoPos, &focus);
    const float err = glm::length(gizmoPos - cam.Position());
    const bool ok = hiddenWithoutCamera && built && lines.size() == 22 && err < 0.05f;
    std::cout << "[OGE] Figura de la camara 3ra persona: lineas=" << lines.size() / 2 << " | distancia a la camara real del juego="
              << err << " m | sin camara no se dibuja=" << hiddenWithoutCamera << " -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

int RunCharacterControlsSelfTest() {
    oge::PhysicsWorld::InitializeEngineGlobals();
    bool ok = true;
    ok = JumpFromRestTest(glm::vec3(0.0f, 0.0f, 0.0f), "en el suelo") && ok;
    ok = JumpFromRestTest(glm::vec3(0.0f, 0.0f, 0.02f), "2 cm sobre el suelo") && ok;
    ok = JumpFromRestTest(glm::vec3(0.0f, 0.0f, 1.0f), "cayendo desde 1 m") && ok;
    ok = JumpBufferTest() && ok;
    ok = CoyoteJumpTest() && ok;
    ok = NpcLedgeJumpTest() && ok;
    ok = CrouchUnderCeilingTest() && ok;
    ok = SwimDepthTest() && ok;
    ok = CharacterDemoTest() && ok;
    bool footSkipped = false;
    ok = FootSlopeAlignTest(footSkipped) && ok;
    bool climbSkipped = false;
    ok = CompanionClimbsLedgeInDemoTest(climbSkipped) && ok;
    bool gizmoSkipped = false;
    ok = CameraGizmoTest(gizmoSkipped) && ok;
    if (climbSkipped) std::cout << "[OGE] (omitida: faltan character_and_animations/ChICO.fbx)\n";
    oge::PhysicsWorld::ShutdownEngineGlobals();
    ok = LocomotionPhaseMatchTest() && ok;
    ok = LandingRecoveryTest() && ok;
    ok = SkinningWeightsTest() && ok;
    std::cout << (ok ? "[OGE] Controles del personaje OK\n" : "[OGE] Controles del personaje FALLO\n");
    return ok ? 0 : 1;
}

} // namespace oge_editor
