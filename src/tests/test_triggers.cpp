// Trigger box self-test (--verify-triggers): checks the PEGO trigger behaviours improved in point 3.
//   * "Impulso" on a rotated box pushes along the box's own up axis (angled launch pads / wind);
//     an unrotated box still behaves exactly like before (straight up).
//   * Two overlapping "Gravedad Cero" zones: leaving one while still inside the other keeps zero gravity.
//   * The player character standing on an "Impulso" pad is launched (it used to be cancelled on the ground)
//     and floats slowly inside a "Gravedad Cero" zone.

#include "tests/self_tests.hpp"

#include "animation/scene_evaluator.hpp"
#include "core/paths.hpp"
#include "physics/fego_fluid.hpp"
#include "physics/physics_world.hpp"
#include "runtime/game_runner.hpp"
#include "scene/oge_format.hpp"
#include "scene/pego_demo_scenes.hpp"
#include <cmath>
#include <filesystem>
#include "scene/scene.hpp"
#include <glm/gtc/quaternion.hpp>
#include <iostream>

namespace oge_editor {

namespace {

oge::SceneObject MakeFloor(uint32_t id) {
    oge::SceneObject floor;
    floor.id = id;
    floor.name = "Suelo";
    floor.shape = oge::ShapeType::Box;
    floor.halfExtents = glm::vec3(30.0f, 30.0f, 0.25f);
    floor.initialPosition = glm::vec3(0.0f, 0.0f, -0.25f);
    floor.position = floor.initialPosition;
    oge::ApplyPegoPreset(floor, oge::PegoPreset::Concrete);
    return floor;
}

oge::SceneObject MakeTrigger(uint32_t id, const char* name, oge::TriggerActionType action, const glm::vec3& pos,
                             const glm::vec3& half, const glm::quat& rot = glm::quat(1, 0, 0, 0)) {
    oge::SceneObject t;
    t.id = id;
    t.name = name;
    t.shape = oge::ShapeType::Trigger;
    t.halfExtents = half;
    t.initialPosition = pos;
    t.position = pos;
    t.initialRotation = rot;
    t.rotation = rot;
    t.trigger.action = action;
    t.InferPegoTypeFromLegacy();
    return t;
}

oge::SceneObject MakeBall(uint32_t id, const glm::vec3& pos) {
    oge::SceneObject b;
    b.id = id;
    b.name = "Pelota";
    b.shape = oge::ShapeType::Sphere;
    b.halfExtents = glm::vec3(0.3f);
    b.initialPosition = pos;
    b.position = pos;
    oge::ApplyPegoPreset(b, oge::PegoPreset::RubberBall);
    return b;
}

const oge::SceneObject* Find(const oge::Scene& s, uint32_t id) {
    for (const auto& o : s.objects) {
        if (o.id == id) return &o;
    }
    return nullptr;
}

bool RotatedImpulseTest() {
    oge::Scene scene;
    scene.objects.push_back(MakeFloor(1));
    // Pad tilted 45 degrees around Y: its up axis points toward +X
    const glm::quat tilt = glm::angleAxis(glm::radians(45.0f), glm::vec3(0, 1, 0));
    oge::SceneObject pad = MakeTrigger(2, "Impulso Inclinado", oge::TriggerActionType::ImpulseUp, {0, 0, 1.0f}, {1.0f, 1.0f, 0.6f}, tilt);
    pad.trigger.strength = 9.0f;
    scene.objects.push_back(pad);
    scene.objects.push_back(MakeBall(3, {0, 0, 3.0f}));
    oge::PhysicsWorld physics;
    if (!physics.BuildFromScene(scene)) return false;
    for (int f = 0; f < 60; ++f) physics.Step(scene, 1.0f / 60.0f);
    const oge::SceneObject* ball = Find(scene, 3);
    const bool ok = ball && ball->position.x > 2.0f;
    std::cout << "[OGE] Impulso inclinado 45 grados: pelota x=" << (ball ? ball->position.x : 0.0f) << " (esperado > 2 m) -> "
              << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

bool OverlappingZeroGravityTest() {
    oge::Scene scene;
    scene.objects.push_back(MakeFloor(1));
    // Zone A: z 3..6, zone B: z 0.6..4 (overlap 3..4). The ball falls through both.
    scene.objects.push_back(MakeTrigger(2, "Gravedad Cero A", oge::TriggerActionType::ZeroGravityZone, {0, 0, 4.5f}, {2, 2, 1.5f}));
    scene.objects.push_back(MakeTrigger(3, "Gravedad Cero B", oge::TriggerActionType::ZeroGravityZone, {0, 0, 2.3f}, {2, 2, 1.7f}));
    scene.objects.push_back(MakeBall(4, {0, 0, 7.5f}));
    oge::PhysicsWorld physics;
    if (!physics.BuildFromScene(scene)) return false;
    float speedInBoth = -1.0f, speedOnlyB = -1.0f;
    float prevZ = 7.5f;
    for (int f = 0; f < 400; ++f) {
        physics.Step(scene, 1.0f / 60.0f);
        const float z = Find(scene, 4)->position.z;
        const float speed = (prevZ - z) * 60.0f;
        prevZ = z;
        if (z < 3.6f && z > 3.2f && speedInBoth < 0.0f) speedInBoth = speed;
        if (z < 1.6f && z > 1.1f && speedOnlyB < 0.0f) speedOnlyB = speed;
        if (z < 0.8f) break;
    }
    // With zero gravity the fall speed stays constant; with gravity restored too early it grows by ~3 m/s here
    const bool ok = speedInBoth > 0.1f && speedOnlyB > 0.0f && std::abs(speedOnlyB - speedInBoth) < 0.6f;
    std::cout << "[OGE] Gravedad cero solapada: velocidad en A+B=" << speedInBoth << " m/s, solo en B=" << speedOnlyB
              << " m/s -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

bool CharacterTriggerTest() {
    oge::Scene scene;
    scene.objects.push_back(MakeFloor(1));
    oge::SceneObject ch;
    ch.id = 2;
    ch.name = "Jugador";
    ch.shape = oge::ShapeType::Character;
    ch.halfExtents = glm::vec3(0.4f, 0.4f, 0.9f);
    ch.initialPosition = glm::vec3(0, 0, 0.02f);
    ch.position = ch.initialPosition;
    ch.physicsEnabled = true;
    ch.pegoType = oge::PegoPhysicsType::Kinematic;
    ch.motion = oge::MotionType::Kinematic;
    scene.objects.push_back(ch);
    oge::SceneObject pad = MakeTrigger(3, "Plataforma de Salto", oge::TriggerActionType::ImpulseUp, {6, 0, 0.6f}, {1.0f, 1.0f, 0.6f});
    pad.trigger.strength = 8.0f;
    scene.objects.push_back(pad);
    scene.objects.push_back(MakeTrigger(4, "Gravedad Cero", oge::TriggerActionType::ZeroGravityZone, {-6, 0, 6.0f}, {2, 2, 6.0f}));
    oge::SceneObject pad2 = MakeTrigger(5, "Impulso en Gravedad Cero", oge::TriggerActionType::ImpulseUp, {-6, 0, 0.6f}, {1.0f, 1.0f, 0.6f});
    pad2.trigger.strength = 3.0f;
    scene.objects.push_back(pad2);
    oge::PhysicsWorld physics;
    if (!physics.BuildFromScene(scene)) return false;
    oge::SceneObject* c = nullptr;
    for (auto& o : scene.objects) {
        if (o.id == 2) c = &o;
    }
    if (!c) return false;
    const float dt = 1.0f / 60.0f;
    for (int f = 0; f < 30; ++f) {
        physics.Step(scene, dt);
        physics.StepCharacter(scene, *c, glm::vec3(0.0f), false, 5.0f, false, 0.35f, dt);
    }
    // Walk onto the pad (+X) and record the highest point reached
    float peak = c->position.z;
    for (int f = 0; f < 150; ++f) {
        physics.Step(scene, dt);
        const glm::vec3 vel = c->position.x < 6.0f ? glm::vec3(4.0f, 0, 0) : glm::vec3(0.0f);
        physics.StepCharacter(scene, *c, vel, false, 5.0f, false, 0.35f, dt);
        peak = std::max(peak, c->position.z);
    }
    const bool launchOk = peak > 1.5f;
    std::cout << "[OGE] Personaje sobre Impulso: altura maxima=" << peak << " m (esperado > 1.5) -> " << (launchOk ? "OK" : "FALLO") << "\n";

    // Walk onto a weak pad (3 m/s) inside the zero-gravity column. With normal gravity that is ~0.6 s in the
    // air (~37 frames); floating at 12% gravity it lasts several seconds.
    for (int f = 0; f < 120; ++f) {
        physics.Step(scene, dt);
        physics.StepCharacter(scene, *c, glm::vec3(0.0f), false, 5.0f, false, 0.35f, dt);
    }
    int airFrames = 0;
    for (int f = 0; f < 900; ++f) {
        physics.Step(scene, dt);
        const glm::vec3 vel = c->position.x > -6.0f ? glm::vec3(-4.0f, 0, 0) : glm::vec3(0.0f);
        physics.StepCharacter(scene, *c, vel, false, 5.0f, false, 0.35f, dt);
        if (c->position.x > -4.2f) continue; // still on the way (the first pad bounces like a trampoline)
        if (c->position.z > 0.15f) ++airFrames;
        else if (airFrames > 0) break;
    }
    const bool floatOk = airFrames > 150;
    std::cout << "[OGE] Personaje en Gravedad Cero: " << airFrames << " frames en el aire (esperado > 150) -> "
              << (floatOk ? "OK" : "FALLO") << "\n";
    return launchOk && floatOk;
}

/// PEGO demos: build, save/load roundtrip, and 4 s of simulation without NaN; the angled launcher throws its crates.
bool PegoDemosTest() {
    bool ok = true;
    for (int i = 0; i < oge::kPegoDemoCount; ++i) {
        oge::Scene demo;
        if (!oge::CreatePegoDemoScene(i, demo)) return false;
        const std::filesystem::path tmp = std::filesystem::temp_directory_path() / ("oge_pego_demo_" + std::to_string(i) + ".oge");
        std::string err;
        oge::Scene loaded;
        const bool rt = oge::SaveOgeScene(oge::PathToUtf8(tmp), demo, &err) && oge::LoadOgeScene(oge::PathToUtf8(tmp), loaded, &err) &&
                        loaded.objects.size() == demo.objects.size();
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
        oge::PhysicsWorld physics;
        bool sim = physics.BuildFromScene(loaded);
        for (int f = 0; f < 240 && sim; ++f) physics.Step(loaded, 1.0f / 60.0f);
        for (const auto& o : loaded.objects) {
            if (!std::isfinite(o.position.x) || !std::isfinite(o.position.z)) sim = false;
        }
        bool launched = true;
        if (i == 0) {
            launched = false;
            for (const auto& o : loaded.objects) {
                if (o.name == "Caja Lanzada 1" && o.position.x > 1.5f) launched = true;
            }
        }
        std::cout << "[OGE] Demo PEGO " << (i + 1) << " '" << oge::PegoDemoTitle(i) << "': objetos=" << demo.objects.size()
                  << " guardado=" << rt << " simulacion=" << sim << " lanzador=" << launched << " -> "
                  << ((rt && sim && launched) ? "OK" : "FALLO") << "\n";
        if (!rt || !sim || !launched) {
            if (!err.empty()) std::cerr << "[OGE]   " << err << "\n";
            ok = false;
        }
    }
    return ok;
}

/// FEGO <-> PEGO coupling: a box marked "interactua con fluidos" floats on FEGO water, a normal box sinks.
bool FegoBuoyancyTest() {
    oge::Scene scene;
    scene.objects.push_back(MakeFloor(1));
    oge::SceneObject cont;
    cont.id = 2;
    cont.name = "Contenedor";
    cont.shape = oge::ShapeType::Fluid;
    cont.pegoType = oge::PegoPhysicsType::None;
    cont.physicsEnabled = false;
    cont.halfExtents = glm::vec3(4.0f, 4.0f, 1.0f);
    cont.fluid.role = oge::FegoFluidRole::Container;
    cont.fluid.sizeX = 8.0f;
    cont.fluid.sizeY = 8.0f;
    cont.fluid.maxDepth = 2.0f;
    oge::ApplyFegoPreset(cont.fluid, oge::FegoPs2Preset::WaterPS2);
    cont.initialPosition = cont.position = glm::vec3(0.0f, 0.0f, 1.0f);
    scene.objects.push_back(cont);
    oge::SceneObject fill = cont;
    fill.id = 3;
    fill.name = "Agua Inicial";
    fill.fluid.role = oge::FegoFluidRole::Initial;
    fill.halfExtents = glm::vec3(4.0f, 4.0f, 0.6f);
    fill.initialPosition = fill.position = glm::vec3(0.0f, 0.0f, 0.6f);
    scene.objects.push_back(fill);
    for (int i = 0; i < 2; ++i) {
        oge::SceneObject box;
        box.id = 4 + static_cast<uint32_t>(i);
        box.name = i == 0 ? "Caja Flotante" : "Caja Normal";
        box.shape = oge::ShapeType::Box;
        box.halfExtents = glm::vec3(0.3f);
        box.initialPosition = box.position = glm::vec3(i == 0 ? -1.5f : 1.5f, 0.0f, 2.5f);
        oge::ApplyPegoPreset(box, oge::PegoPreset::Wood);
        box.interactsWithFluid = (i == 0);
        scene.objects.push_back(box);
    }
    oge::PhysicsWorld physics;
    if (!physics.BuildFromScene(scene)) return false;
    oge::FegoFluidWorld fego;
    fego.BuildFromScene(scene, &physics);
    int wetFrames = 0;
    for (int f = 0; f < 300; ++f) {
        physics.Step(scene, 1.0f / 60.0f);
        fego.Step(scene, &physics, 1.0f / 60.0f, static_cast<float>(f) / 60.0f);
        if (fego.ApplyBuoyancyToBodies(scene, physics, 1.0f / 60.0f) > 0) ++wetFrames;
    }
    float surf = 0.0f;
    glm::vec2 flow(0.0f);
    const bool hasWater = fego.SampleSurface(scene, glm::vec3(-1.5f, 0.0f, 0.0f), surf, flow);
    const float zFloat = Find(scene, 4)->position.z;
    const float zSink = Find(scene, 5)->position.z;
    const bool ok = hasWater && wetFrames > 100 && zFloat > surf - 0.35f && zFloat < surf + 0.35f && zSink < 0.45f;
    std::cout << "[OGE] FEGO flotacion: superficie=" << surf << " caja con 'interactua'=" << zFloat << " caja normal=" << zSink
              << " -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

/// Automatic animation trigger (elevator): plays on entry; "Volver al inicio al salir" returns it to the start
/// 1 s after leaving, while the classic mode ("Quedarse al final") still holds at the end.
bool AnimationTriggerTest() {
    bool ok = true;
    for (int mode = 0; mode < 2; ++mode) {
        const bool reverse = (mode == 1);
        oge::Scene scene;
        scene.timeline.fps = 24.0f;
        scene.timeline.frameStart = 1.0f;
        scene.timeline.frameEnd = 24.0f;
        oge::SceneObject ch;
        ch.id = 1;
        ch.name = "Jugador";
        ch.shape = oge::ShapeType::Character;
        ch.characterAssetId = 1;
        ch.position = glm::vec3(20.0f, 0.0f, 0.0f); // outside
        scene.objects.push_back(ch);
        oge::SceneObject lift;
        lift.id = 2;
        lift.name = "Ascensor";
        lift.shape = oge::ShapeType::Box;
        lift.halfExtents = glm::vec3(1.0f, 1.0f, 0.1f);
        oge::AnimationChannel chz;
        chz.property = oge::AnimTargetProperty::Location;
        chz.arrayIndex = 2;
        oge::Keyframe k0, k1;
        k0.frame = 1.0f;
        k0.value = 0.0f;
        k1.frame = 24.0f;
        k1.value = 3.0f;
        chz.keyframes = {k0, k1};
        lift.animationChannels.push_back(chz);
        scene.objects.push_back(lift);
        oge::SceneObject trig = MakeTrigger(3, "Subir", oge::TriggerActionType::AnimationTrigger, {0, 0, 2.0f}, {1.0f, 1.0f, 2.0f});
        trig.trigger.targetObjectId = 2;
        trig.trigger.animTriggerLoop = false;
        trig.trigger.interactPlayMode = reverse ? oge::TriggerInteractPlayMode::PlayAndReverse : oge::TriggerInteractPlayMode::PlayOnce;
        scene.objects.push_back(trig);

        oge::PrepareInteractTriggerAnimations(scene);
        auto liftAnim = [&]() -> const oge::ObjectTriggerAnimRuntime& { return Find(scene, 2)->triggerAnim; };
        const float dt = 1.0f / 60.0f;
        for (int f = 0; f < 30; ++f) oge::StepInteractTriggerAnimations(scene, dt); // nobody inside: stays at start
        const bool waited = liftAnim().state == oge::TriggerAnimState::PausedAtStart;
        scene.objects[0].position = glm::vec3(0.0f, 0.0f, 0.0f); // step in
        for (int f = 0; f < 90; ++f) oge::StepInteractTriggerAnimations(scene, dt);
        const bool reachedTop = liftAnim().currentAnimFrame >= 23.9f;
        scene.objects[0].position = glm::vec3(20.0f, 0.0f, 0.0f); // leave
        for (int f = 0; f < 150; ++f) oge::StepInteractTriggerAnimations(scene, dt);
        const float endFrame = liftAnim().currentAnimFrame;
        const bool final = reverse ? (endFrame <= 1.01f && liftAnim().state == oge::TriggerAnimState::PausedAtStart)
                                   : (endFrame >= 23.9f);
        // Re-entering replays it (reverse mode returned to the start)
        bool replay = true;
        if (reverse) {
            scene.objects[0].position = glm::vec3(0.0f, 0.0f, 0.0f);
            for (int f = 0; f < 20; ++f) oge::StepInteractTriggerAnimations(scene, dt);
            replay = liftAnim().state == oge::TriggerAnimState::PlayingForward;
        }
        const bool m = waited && reachedTop && final && replay;
        std::cout << "[OGE] Disparador de Animacion (" << (reverse ? "volver al inicio" : "quedarse al final")
                  << "): espera=" << waited << " llega=" << reachedTop << " frame final=" << endFrame
                  << " repite=" << replay << " -> " << (m ? "OK" : "FALLO") << "\n";
        ok = ok && m;
    }
    return ok;
}

} // namespace

int RunPegoDemoFilesGenerator(const std::string& outputFolder) {
    std::error_code ec;
    const std::filesystem::path folder(std::u8string(outputFolder.begin(), outputFolder.end()));
    std::filesystem::create_directories(folder, ec);
    for (int i = 0; i < oge::kPegoDemoCount; ++i) {
        oge::Scene demo;
        std::string err;
        const std::string out = oge::PathToUtf8(folder / oge::PegoDemoFileName(i));
        if (!oge::CreatePegoDemoScene(i, demo, &err) || !oge::SaveOgeScene(out, demo, &err)) {
            std::cerr << "[OGE] No se pudo generar " << out << ": " << err << "\n";
            return 1;
        }
        std::cout << "[OGE] Demo PEGO generada: " << out << "\n";
    }
    for (int i = 0; i < oge::kCharacterDemoCount; ++i) {
        oge::Scene demo;
        std::string err;
        const std::string out = oge::PathToUtf8(folder / oge::CharacterDemoFileName(i));
        if (!oge::CreateCharacterDemoScene(i, demo, &err) || !oge::SaveOgeScene(out, demo, &err)) {
            std::cerr << "[OGE] No se pudo generar " << out << ": " << err << "\n";
            return 1;
        }
        std::cout << "[OGE] Demo Personaje generada: " << out << "\n";
    }
    for (int i = 0; i < oge::kEnvironmentDemoCount; ++i) {
        oge::Scene demo;
        std::string err;
        const std::string out = oge::PathToUtf8(folder / oge::EnvironmentDemoFileName(i));
        if (!oge::CreateEnvironmentDemoScene(i, demo, &err) || !oge::SaveOgeScene(out, demo, &err)) {
            std::cerr << "[OGE] No se pudo generar " << out << ": " << err << "\n";
            return 1;
        }
        std::cout << "[OGE] Demo Entorno generada: " << out << "\n";
    }
    for (int i = 0; i < oge::kSoundDemoCount; ++i) {
        oge::Scene demo;
        std::string err;
        const std::string out = oge::PathToUtf8(folder / oge::SoundDemoFileName(i));
        if (!oge::CreateSoundDemoScene(i, demo, &err) || !oge::SaveOgeScene(out, demo, &err)) {
            std::cerr << "[OGE] No se pudo generar " << out << ": " << err << "\n";
            return 1;
        }
        std::cout << "[OGE] Demo Sonido generada: " << out << "\n";
    }
    {
        oge::Scene demo;
        std::string err;
        const std::string out = oge::PathToUtf8(folder / oge::kCinematicDemoFileName);
        if (!oge::CreateCinematicDemoScene(demo, &err) || !oge::SaveOgeScene(out, demo, &err)) {
            std::cerr << "[OGE] No se pudo generar " << out << ": " << err << "\n";
            return 1;
        }
        std::cout << "[OGE] Demo Cinematica generada: " << out << "\n";
    }
    for (int i = 0; i < oge::kZegoDemoCount; ++i) {
        oge::Scene demo;
        std::string err;
        const std::string out = oge::PathToUtf8(folder / oge::ZegoDemoFileName(i));
        if (!oge::CreateZegoDemoScene(i, demo, &err)) {
            std::cerr << "[OGE] No se pudo generar " << out << ": " << err << "\n";
            return 1;
        }
        oge::EvaluateSceneAtFrame(demo, demo.timeline.frameStart);
        std::string bakeMsg = "se simula en el juego";
        if (oge::ZegoDemoNeedsBake(i) && BakeZegoSceneBlocking(demo, bakeMsg)) {
            std::cout << "[OGE] " << bakeMsg << "\n";
        } else if (oge::ZegoDemoNeedsBake(i)) {
            std::cout << "[OGE] Demo ZEGO sin hornear (" << bakeMsg << "): hornea desde la pestana ZEGO.\n";
        }
        demo.timeline.currentFrame = demo.timeline.frameStart;
        oge::EvaluateSceneAtFrame(demo, demo.timeline.currentFrame);
        if (!oge::SaveOgeScene(out, demo, &err)) {
            std::cerr << "[OGE] No se pudo generar " << out << ": " << err << "\n";
            return 1;
        }
        std::cout << "[OGE] Demo ZEGO generada: " << out << "\n";
    }
    return 0;
}

int RunTriggerSystemSelfTest() {
    oge::PhysicsWorld::InitializeEngineGlobals();
    const bool a = RotatedImpulseTest();
    const bool b = OverlappingZeroGravityTest();
    const bool c = CharacterTriggerTest();
    const bool d = PegoDemosTest();
    const bool e = FegoBuoyancyTest();
    const bool f = AnimationTriggerTest();
    oge::PhysicsWorld::ShutdownEngineGlobals();
    if (a && b && c && d && e && f) {
        std::cout << "[OGE] Trigger boxes self-test OK\n";
        return 0;
    }
    std::cerr << "[OGE] Trigger boxes self-test FALLO\n";
    return 1;
}

} // namespace oge_editor
