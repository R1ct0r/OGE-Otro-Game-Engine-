// BOGE (NVIDIA Blast) NORMAL vs PREBAKED calibration benchmark (--verify-boge-calibration).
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

} // namespace oge_editor
