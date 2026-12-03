#include "scene/demo_scene.hpp"

#include "character/fbx_importer.hpp"
#include "core/paths.hpp"
#include "physics/boge_world.hpp"
#include "physics/physics_world.hpp"
#include <cmath>
#include <filesystem>
#include <glm/gtc/quaternion.hpp>

namespace oge {

Scene CreateTechnicalPhysicsDemoScene() {
    Scene scene;
    scene.name = "Demo Tecnica de Fisicas (Sistema Metrico)";
    scene.cameraTarget = glm::vec3(0.0f, 0.0f, 1.0f);
    scene.cameraDistance = 19.5f;
    scene.cameraYaw = -1.12f;
    scene.cameraPitch = 0.44f;

    uint32_t nextId = 1;
    auto makeObj = [&](const std::string& name, ShapeType shape, MotionType motion) {
        SceneObject obj;
        obj.id = nextId++;
        obj.name = name;
        obj.shape = shape;
        obj.motion = motion;
        obj.physicsEnabled = true;
        obj.InferPegoTypeFromLegacy();
        return obj;
    };

    // 1. Suelo metrico estatico (26m x 26m, superficie superior exacta en Z = 0.0 m)
    {
        auto floor = makeObj("Suelo Metrico (26x26m)", ShapeType::Box, MotionType::Static);
        floor.halfExtents = glm::vec3(13.0f, 13.0f, 0.25f);
        floor.initialPosition = glm::vec3(0.0f, 0.0f, -0.25f);
        floor.color = glm::vec3(0.24f, 0.26f, 0.30f);
        floor.material.friction = 0.65f;
        floor.material.restitution = 0.15f;
        scene.objects.push_back(floor);
    }

    // Muros de contencion bajos alrededor de la arena (Static)
    {
        const struct WallSpec { const char* name; glm::vec3 pos; glm::vec3 hx; } walls[] = {
            {"Muro Norte", {0.0f,  12.85f, 0.25f}, {13.0f, 0.15f, 0.25f}},
            {"Muro Sur",   {0.0f, -12.85f, 0.25f}, {13.0f, 0.15f, 0.25f}},
            {"Muro Este",  { 12.85f, 0.0f, 0.25f}, {0.15f, 12.7f, 0.25f}},
            {"Muro Oeste", {-12.85f, 0.0f, 0.25f}, {0.15f, 12.7f, 0.25f}},
        };
        for (const auto& w : walls) {
            auto wall = makeObj(w.name, ShapeType::Box, MotionType::Static);
            wall.halfExtents = w.hx;
            wall.initialPosition = w.pos;
            wall.color = glm::vec3(0.30f, 0.33f, 0.38f);
            wall.material.friction = 0.5f;
            wall.material.restitution = 0.4f;
            scene.objects.push_back(wall);
        }
    }

    // 2. ZONA 1: Rampa inclinada + esfera pesada (45 kg) -> piramide de cajas apiladas
    {
        auto ramp = makeObj("Rampa Impacto (18 deg)", ShapeType::Box, MotionType::Static);
        ramp.halfExtents = glm::vec3(3.0f, 1.2f, 0.10f);
        ramp.initialPosition = glm::vec3(-5.5f, -2.5f, 0.90f);
        ramp.initialRotation = glm::angleAxis(glm::radians(18.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        ramp.color = glm::vec3(0.36f, 0.44f, 0.56f);
        ramp.material.friction = 0.35f;
        ramp.material.restitution = 0.1f;
        scene.objects.push_back(ramp);

        auto heavyBall = makeObj("Esfera Pesada", ShapeType::Sphere, MotionType::Dynamic);
        heavyBall.halfExtents = glm::vec3(0.55f);
        heavyBall.initialPosition = glm::vec3(-7.8f, -2.5f, 2.55f);
        heavyBall.initialLinearVelocity = glm::vec3(1.8f, 0.0f, 0.0f);
        heavyBall.color = glm::vec3(0.90f, 0.36f, 0.28f);
        heavyBall.material.massKg = 45.0f;
        heavyBall.material.friction = 0.45f;
        heavyBall.material.restitution = 0.25f;
        scene.objects.push_back(heavyBall);

        // Piramide de 6 cajas (0.7m x 0.7m x 0.7m, 10 kg c/u)
        const glm::vec3 boxPositions[] = {
            {-0.50f, -2.5f, 0.35f}, {0.25f, -2.5f, 0.35f}, {1.00f, -2.5f, 0.35f},
            {-0.125f, -2.5f, 1.05f}, {0.625f, -2.5f, 1.05f},
            {0.25f, -2.5f, 1.75f}
        };
        int boxIdx = 1;
        for (const auto& pos : boxPositions) {
            auto box = makeObj("Caja Torre " + std::to_string(boxIdx++), ShapeType::Box, MotionType::Dynamic);
            box.halfExtents = glm::vec3(0.35f, 0.35f, 0.35f);
            box.initialPosition = pos;
            box.color = glm::vec3(0.84f, 0.68f, 0.34f);
            box.material.massKg = 10.0f;
            box.material.friction = 0.65f;
            box.material.restitution = 0.05f;
            scene.objects.push_back(box);
        }
    }

    // 3. ZONA 2: Prueba de Restitucion (rebote elastico vs inelastico desde 5.5 m)
    {
        const struct BounceSpec {
            const char* name;
            float x;
            float restitution;
            glm::vec3 color;
        } spheres[] = {
            {"Esfera Sin Rebote (e=0.05)", -5.5f, 0.05f, {0.48f, 0.52f, 0.58f}},
            {"Esfera Rebote Medio (e=0.58)", -3.8f, 0.58f, {0.34f, 0.74f, 0.88f}},
            {"Esfera Elastica (e=0.92)", -2.1f, 0.92f, {0.34f, 0.86f, 0.48f}},
        };

        for (const auto& s : spheres) {
            auto pad = makeObj(std::string("Base ") + s.name, ShapeType::Box, MotionType::Static);
            pad.halfExtents = glm::vec3(0.60f, 0.60f, 0.12f);
            pad.initialPosition = glm::vec3(s.x, 4.2f, 0.12f);
            pad.color = glm::vec3(0.34f, 0.37f, 0.42f);
            pad.material.restitution = 0.98f;
            scene.objects.push_back(pad);

            auto ball = makeObj(s.name, ShapeType::Sphere, MotionType::Dynamic);
            ball.halfExtents = glm::vec3(0.38f);
            ball.initialPosition = glm::vec3(s.x, 4.2f, 5.5f);
            ball.color = s.color;
            ball.material.massKg = 5.0f;
            ball.material.friction = 0.4f;
            ball.material.restitution = s.restitution;
            ball.material.linearDamping = 0.01f;
            scene.objects.push_back(ball);
        }
    }

    // 4. ZONA 3: Cilindro rodante + Capsulas dinamicas
    {
        auto ramp2 = makeObj("Rampa Cilindro", ShapeType::Box, MotionType::Static);
        ramp2.halfExtents = glm::vec3(2.6f, 1.3f, 0.10f);
        ramp2.initialPosition = glm::vec3(6.0f, 4.2f, 0.90f);
        ramp2.initialRotation = glm::angleAxis(glm::radians(-18.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        ramp2.color = glm::vec3(0.36f, 0.44f, 0.56f);
        ramp2.material.friction = 0.6f;
        scene.objects.push_back(ramp2);

        auto cyl = makeObj("Cilindro Rodante", ShapeType::Cylinder, MotionType::Dynamic);
        cyl.halfExtents = glm::vec3(0.42f, 0.42f, 0.60f);
        cyl.initialPosition = glm::vec3(7.6f, 4.2f, 2.35f);
        cyl.initialRotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
        cyl.color = glm::vec3(0.86f, 0.48f, 0.24f);
        cyl.material.massKg = 28.0f;
        cyl.material.friction = 0.75f;
        cyl.material.restitution = 0.2f;
        scene.objects.push_back(cyl);

        const glm::vec3 capPositions[] = {
            {2.1f, 3.65f, 0.85f},
            {2.1f, 4.75f, 0.85f}
        };
        int capIdx = 1;
        for (const auto& pos : capPositions) {
            auto cap = makeObj("Capsula " + std::to_string(capIdx++), ShapeType::Capsule, MotionType::Dynamic);
            cap.halfExtents = glm::vec3(0.30f, 0.30f, 0.50f);
            cap.initialPosition = pos;
            cap.color = glm::vec3(0.68f, 0.46f, 0.86f);
            cap.material.massKg = 12.0f;
            cap.material.friction = 0.5f;
            cap.material.restitution = 0.35f;
            scene.objects.push_back(cap);
        }
    }

    // 5. ZONA 4: Brazo Kinematic giratorio + columnas dinamicas
    {
        auto sweeper = makeObj("Brazo Cinematico Giratorio", ShapeType::Box, MotionType::Kinematic);
        sweeper.halfExtents = glm::vec3(2.2f, 0.16f, 0.35f);
        sweeper.initialPosition = glm::vec3(5.5f, -3.5f, 0.40f);
        sweeper.color = glm::vec3(0.28f, 0.72f, 0.68f);
        sweeper.material.friction = 0.4f;
        sweeper.material.restitution = 0.45f;
        sweeper.kinematicBehavior = KinematicBehavior::SpinZ;
        sweeper.kinematicSpeed = 1.55f;
        scene.objects.push_back(sweeper);

        const float anglesDeg[] = {42.0f, 96.0f, 148.0f, 222.0f, 276.0f, 326.0f};
        int colIdx = 1;
        for (float deg : anglesDeg) {
            const float rad = glm::radians(deg);
            const float radius = 1.55f;
            auto pillar = makeObj("Pilar Dinamico " + std::to_string(colIdx++), ShapeType::Box, MotionType::Dynamic);
            pillar.halfExtents = glm::vec3(0.22f, 0.22f, 0.55f);
            pillar.initialPosition = glm::vec3(
                5.5f + std::cos(rad) * radius,
                -3.5f + std::sin(rad) * radius,
                0.55f
            );
            pillar.color = glm::vec3(0.82f, 0.84f, 0.88f);
            pillar.material.massKg = 6.0f;
            pillar.material.friction = 0.55f;
            pillar.material.restitution = 0.25f;
            scene.objects.push_back(pillar);
        }
    }

    return scene;
}

Scene CreateCharacterAlsDemoScene(const std::string& fbxFolder) {
    Scene scene;
    scene.name = "Demo Personaje ALS (ChICO + Mixamo)";
    scene.cameraTarget = glm::vec3(0.0f, 0.0f, 1.45f);
    scene.cameraDistance = 5.5f;
    scene.cameraYaw = 1.5708f;
    scene.cameraPitch = 0.28f;

    uint32_t nextId = 1;
    auto addBox = [&](const std::string& name, const glm::vec3& pos, const glm::vec3& hx,
                      const glm::vec3& color, MotionType motion, const glm::quat& rot = glm::quat(1.0f, 0.0f, 0.0f, 0.0f)) -> SceneObject& {
        SceneObject o;
        o.id = nextId++;
        o.name = name;
        o.shape = ShapeType::Box;
        o.motion = motion;
        o.physicsEnabled = true;
        o.halfExtents = hx;
        o.initialPosition = pos;
        o.localPosition = pos;
        o.position = pos;
        o.initialRotation = glm::normalize(rot);
        o.localRotation = o.initialRotation;
        o.rotation = o.initialRotation;
        o.color = color;
        o.initialColor = color;
        o.InferPegoTypeFromLegacy();
        scene.objects.push_back(o);
        return scene.objects.back();
    };

    // 1. Suelo principal estatico (36x36m, superficie en Z = 0)
    addBox("Suelo Principal", {0.0f, 0.0f, -0.25f}, {18.0f, 18.0f, 0.25f}, {0.22f, 0.24f, 0.28f}, MotionType::Static);

    // 2. Luz Solar Direccional
    {
        SceneObject sun;
        sun.id = nextId++;
        sun.name = "Sol Principal";
        sun.shape = ShapeType::Light;
        sun.motion = MotionType::Static;
        sun.physicsEnabled = false;
        sun.light.type = LightType::Sun;
        sun.light.intensity = 2.6f;
        sun.light.color = glm::vec3(1.0f, 0.96f, 0.88f);
        sun.initialPosition = glm::vec3(6.0f, 6.0f, 12.0f);
        sun.localPosition = sun.initialPosition;
        sun.position = sun.initialPosition;
        sun.initialRotation = glm::angleAxis(glm::radians(-48.0f), glm::normalize(glm::vec3(1.0f, 0.6f, 0.0f)));
        sun.localRotation = sun.initialRotation;
        sun.rotation = sun.initialRotation;
        scene.objects.push_back(sun);
    }

    // 3. Rampa y Escaleras (Prueba de ExtendedUpdate WalkStairs + Foot IK en desniveles)
    {
        const glm::quat rampRot = glm::angleAxis(glm::radians(-16.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        addBox("Rampa Foot IK (16 deg)", {4.6f, -3.5f, 0.48f}, {2.4f, 1.4f, 0.14f}, {0.34f, 0.42f, 0.48f}, MotionType::Static, rampRot);
        addBox("Plataforma Superior", {7.6f, -3.5f, 0.56f}, {1.2f, 1.4f, 0.56f}, {0.36f, 0.40f, 0.45f}, MotionType::Static);

        // Escaleras continuas de 4 peldanos (0.18m alto x 0.45m fondo, sin grietas entre peldanos)
        for (int s = 0; s < 4; ++s) {
            const float h = (static_cast<float>(s) + 1.0f) * 0.18f;
            addBox("Peldano " + std::to_string(s + 1), {-3.2f - static_cast<float>(s) * 0.45f, -3.5f, h * 0.5f},
                   {0.23f, 1.1f, h * 0.5f}, {0.42f, 0.44f, 0.50f}, MotionType::Static);
        }
    }

    // 4. Muro cercano + Trigger Pared (Manos / Hand IK)
    addBox("Muro Tacto IK", {-2.8f, 1.5f, 1.3f}, {0.25f, 2.5f, 1.3f}, {0.48f, 0.36f, 0.30f}, MotionType::Static);
    {
        SceneObject wallTrig;
        wallTrig.id = nextId++;
        wallTrig.name = "Trigger Pared (Manos)";
        wallTrig.shape = ShapeType::Trigger;
        wallTrig.pegoType = PegoPhysicsType::Static;
        wallTrig.motion = MotionType::Static;
        wallTrig.physicsEnabled = true;
        wallTrig.halfExtents = glm::vec3(1.1f, 2.2f, 1.2f);
        wallTrig.trigger.action = TriggerActionType::WallTouchIK;
        wallTrig.initialPosition = glm::vec3(-1.9f, 1.5f, 1.1f);
        wallTrig.localPosition = wallTrig.initialPosition;
        wallTrig.position = wallTrig.initialPosition;
        scene.objects.push_back(wallTrig);
    }

    // Muro de pasillo trasero para probar Spring-Arm de Camara en 3ra Persona
    addBox("Muro Camara SpringArm", {0.0f, 3.6f, 1.4f}, {2.8f, 0.25f, 1.4f}, {0.32f, 0.35f, 0.42f}, MotionType::Static);

    // 5. Estanque con Volumen de Agua PEGO (sin z-fighting con el suelo) + Box de Nado + Caja Flotante
    {
        // Bordes perimetrales del estanque y acceso escalonado (evitan z-fighting y enmarcan el agua)
        addBox("Fondo Estanque", {0.0f, -8.5f, 0.02f}, {3.85f, 3.25f, 0.04f}, {0.16f, 0.24f, 0.30f}, MotionType::Static);
        SceneObject& water = addBox("Estanque Agua PEGO", {0.0f, -8.5f, 0.86f}, {3.8f, 3.2f, 0.74f}, {0.10f, 0.45f, 0.72f}, MotionType::Static);
        ApplyPegoPreset(water, PegoPreset::CalmWater);

        SceneObject swimTrig;
        swimTrig.id = nextId++;
        swimTrig.name = "Box de Nado";
        swimTrig.shape = ShapeType::Trigger;
        swimTrig.pegoType = PegoPhysicsType::Static;
        swimTrig.motion = MotionType::Static;
        swimTrig.physicsEnabled = true;
        swimTrig.halfExtents = glm::vec3(3.8f, 3.2f, 0.78f);
        swimTrig.trigger.action = TriggerActionType::WaterSwimVolume;
        swimTrig.initialPosition = glm::vec3(0.0f, -8.5f, 0.88f);
        swimTrig.localPosition = swimTrig.initialPosition;
        swimTrig.position = swimTrig.initialPosition;
        scene.objects.push_back(swimTrig);

        SceneObject& crate = addBox("Caja Madera Flotante", {1.2f, -8.5f, 1.48f}, {0.42f, 0.42f, 0.42f}, {0.68f, 0.46f, 0.24f}, MotionType::Dynamic);
        ApplyPegoPreset(crate, PegoPreset::FloatingWood);
    }

    // 6. Cajas dinamicas empujables + Puerta Interactiva (Tecla F)
    {
        SceneObject& pushBox = addBox("Caja Empujable", {2.2f, -1.2f, 0.45f}, {0.45f, 0.45f, 0.45f}, {0.75f, 0.52f, 0.26f}, MotionType::Dynamic);
        ApplyPegoPreset(pushBox, PegoPreset::Wood);

        SceneObject& door = addBox("Compuerta Interactiva", {3.5f, 2.2f, 1.1f}, {0.20f, 1.2f, 1.1f}, {0.28f, 0.76f, 0.62f}, MotionType::Kinematic);
        const uint32_t doorId = door.id;

        SceneObject fTrig;
        fTrig.id = nextId++;
        fTrig.name = "Trigger Interaccion (F)";
        fTrig.shape = ShapeType::Trigger;
        fTrig.pegoType = PegoPhysicsType::Static;
        fTrig.motion = MotionType::Static;
        fTrig.physicsEnabled = true;
        fTrig.halfExtents = glm::vec3(1.3f, 1.4f, 1.1f);
        fTrig.trigger.action = TriggerActionType::InteractCharacter;
        fTrig.trigger.targetObjectId = doorId;
        fTrig.trigger.togglePlayOnInteract = true;
        fTrig.initialPosition = glm::vec3(2.4f, 2.2f, 1.0f);
        fTrig.localPosition = fTrig.initialPosition;
        fTrig.position = fTrig.initialPosition;
        scene.objects.push_back(fTrig);
    }

    // 7. Personaje Riggeado (ChICO.fbx) + todas las animaciones Mixamo + Fisicas + Camara 3ra Persona
    const std::filesystem::path fbxRoot = fbxFolder.empty() ? ProjectPath("character_and_animations") : std::filesystem::path(std::u8string(fbxFolder.begin(), fbxFolder.end()));
    const std::filesystem::path chicoPath = fbxRoot / "ChICO.fbx";
    if (std::filesystem::exists(chicoPath)) {
        CharacterAsset chico;
        std::string err;
        if (ImportRiggedCharacterFbx(chicoPath.string(), chico, &err)) {
            int animCount = 0;
            ImportMixamoAnimationsFolder(fbxRoot.string(), chico, animCount, &err);
            chico.id = 1;
            chico.characterPhysicsApplied = true;
            scene.characterAssets.push_back(std::move(chico));
            const CharacterAsset& stored = scene.characterAssets.back();

            SceneObject charObj;
            charObj.id = nextId++;
            charObj.name = stored.name;
            charObj.shape = ShapeType::Character;
            charObj.characterAssetId = stored.id;
            charObj.pegoType = PegoPhysicsType::Kinematic;
            charObj.motion = MotionType::Kinematic;
            charObj.physicsEnabled = true;
            charObj.halfExtents = glm::vec3(stored.radiusMeters, stored.radiusMeters, stored.heightMeters * 0.5f);
            charObj.initialPosition = glm::vec3(0.0f, 0.0f, 0.0f);
            charObj.localPosition = charObj.initialPosition;
            charObj.position = charObj.initialPosition;
            charObj.skinnedCharacterVertices.resize(stored.bindVertices.size());
            for (size_t i = 0; i < stored.bindVertices.size(); ++i) {
                charObj.skinnedCharacterVertices[i].position = stored.bindVertices[i].position;
                charObj.skinnedCharacterVertices[i].normal = stored.bindVertices[i].normal;
                charObj.skinnedCharacterVertices[i].color = stored.bindVertices[i].color;
            }
            scene.objects.push_back(std::move(charObj));

            scene.thirdPersonCamera.enabled = true;
            scene.thirdPersonCamera.distanceMeters = 4.2f;
            scene.thirdPersonCamera.heightOffsetMeters = 1.50f;
            scene.thirdPersonCamera.shoulderOffsetMeters = 0.38f;
            scene.thirdPersonCamera.yaw = 1.5708f;
            scene.thirdPersonCamera.pitch = 0.25f;
        }
    }

    return scene;
}

Scene CreateBogeDestructionDemoScene(const std::string& fbxFolder) {
    Scene scene;
    scene.name = "Demo Destruccion BOGE + PEGO";
    scene.cameraTarget = glm::vec3(0.0f, -1.0f, 1.5f);
    scene.cameraDistance = 9.5f;
    scene.cameraYaw = 1.5708f;
    scene.cameraPitch = 0.34f;

    uint32_t nextId = 1;
    auto addBox = [&](const std::string& name, const glm::vec3& pos, const glm::vec3& hx,
                      const glm::vec3& color, MotionType motion, const glm::quat& rot = glm::quat(1.0f, 0.0f, 0.0f, 0.0f)) -> SceneObject& {
        SceneObject o;
        o.id = nextId++;
        o.materialId = o.id;
        o.name = name;
        o.shape = ShapeType::Box;
        o.motion = motion;
        o.physicsEnabled = true;
        o.halfExtents = hx;
        o.initialPosition = pos;
        o.localPosition = pos;
        o.position = pos;
        o.initialRotation = glm::normalize(rot);
        o.localRotation = o.initialRotation;
        o.rotation = o.initialRotation;
        o.color = color;
        o.initialColor = color;
        o.InferPegoTypeFromLegacy();
        scene.objects.push_back(o);
        return scene.objects.back();
    };

    // 1. Suelo metrico de arena (36x36m) + Sol Principal
    addBox("Suelo Arena Destruccion", {0.0f, 0.0f, -0.25f}, {18.0f, 18.0f, 0.25f}, {0.22f, 0.25f, 0.28f}, MotionType::Static);
    {
        SceneObject sun;
        sun.id = nextId++;
        sun.materialId = sun.id;
        sun.name = "Sol Principal";
        sun.shape = ShapeType::Light;
        sun.motion = MotionType::Static;
        sun.physicsEnabled = false;
        sun.light.type = LightType::Sun;
        sun.light.intensity = 2.8f;
        sun.light.color = glm::vec3(1.0f, 0.96f, 0.90f);
        sun.initialPosition = glm::vec3(8.0f, 8.0f, 14.0f);
        sun.localPosition = sun.initialPosition;
        sun.position = sun.initialPosition;
        sun.initialRotation = glm::angleAxis(glm::radians(-45.0f), glm::normalize(glm::vec3(1.0f, 0.5f, 0.0f)));
        sun.localRotation = sun.initialRotation;
        sun.rotation = sun.initialRotation;
        scene.objects.push_back(sun);
    }

    // 2. ZONA PERSONAJE: Objetos destructibles por acciones del personaje (Click Izq/Der, F, R, Espacio)
    {
        SceneObject& wallLeft = addBox("Muro Rompible (Click Izq / F)", {-2.6f, -3.0f, 1.0f}, {0.85f, 0.28f, 1.0f}, {0.72f, 0.36f, 0.26f}, MotionType::Static);
        const uint32_t wallLeftId = wallLeft.id;
        ConvertObjectHierarchyToBogeDestructible(scene, wallLeftId, BogeComplexityLevel::Balanced);
        if (SceneObject* w = scene.FindById(wallLeftId)) {
            w->boge.supportAnchoredBase = false;
            w->boge.destroyActions.push_back({CharacterAnimRole::AttackPrimary, 0, FormatCharacterActionLabel(CharacterAnimRole::AttackPrimary)});
            w->boge.destroyActions.push_back({CharacterAnimRole::Interact, 0, FormatCharacterActionLabel(CharacterAnimRole::Interact)});
            w->boge.destroyActions.push_back({CharacterAnimRole::AimShoot, 0, FormatCharacterActionLabel(CharacterAnimRole::AimShoot)});
        }

        SceneObject& pillarCenter = addBox("Pilar Anclado (Click Der / R)", {0.0f, -3.8f, 1.25f}, {0.55f, 0.55f, 1.25f}, {0.62f, 0.64f, 0.68f}, MotionType::Static);
        const uint32_t pillarId = pillarCenter.id;
        ConvertObjectHierarchyToBogeDestructible(scene, pillarId, BogeComplexityLevel::UltraVoronoi);
        if (SceneObject* p = scene.FindById(pillarId)) {
            p->boge.supportAnchoredBase = true;
            p->boge.impactThreshold = 28.0f;
            p->boge.destroyActions.push_back({CharacterAnimRole::AttackSecondary, 0, FormatCharacterActionLabel(CharacterAnimRole::AttackSecondary)});
            p->boge.destroyActions.push_back({CharacterAnimRole::Run, 0, FormatCharacterActionLabel(CharacterAnimRole::Run)});
        }

        SceneObject& crateRight = addBox("Caja Dinamica (Click / Salto)", {2.6f, -3.0f, 0.50f}, {0.50f, 0.50f, 0.50f}, {0.78f, 0.56f, 0.28f}, MotionType::Dynamic);
        ApplyPegoPreset(crateRight, PegoPreset::Wood);
        crateRight.material.massKg = 14.0f;
        const uint32_t crateId = crateRight.id;
        ConvertObjectHierarchyToBogeDestructible(scene, crateId, BogeComplexityLevel::Balanced);
        if (SceneObject* c = scene.FindById(crateId)) {
            c->boge.destroyActions.push_back({CharacterAnimRole::AttackPrimary, 0, FormatCharacterActionLabel(CharacterAnimRole::AttackPrimary)});
            c->boge.destroyActions.push_back({CharacterAnimRole::AttackSecondary, 0, FormatCharacterActionLabel(CharacterAnimRole::AttackSecondary)});
            c->boge.destroyActions.push_back({CharacterAnimRole::Jump, 0, FormatCharacterActionLabel(CharacterAnimRole::Jump)});
        }
    }

    // 3. ZONA PEGO DINAMICO -> ESTATICO BOGE: Esfera pesada rueda por rampa y rompe muro estatico
    {
        const glm::quat rampRot = glm::angleAxis(glm::radians(20.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        addBox("Rampa Demolicion", {-9.5f, 3.8f, 1.15f}, {2.8f, 1.0f, 0.12f}, {0.35f, 0.42f, 0.52f}, MotionType::Static, rampRot);

        SceneObject ball;
        ball.id = nextId++;
        ball.materialId = ball.id;
        ball.name = "Esfera Demolicion (PEGO Dinamico)";
        ball.shape = ShapeType::Sphere;
        ball.motion = MotionType::Dynamic;
        ball.physicsEnabled = true;
        ball.halfExtents = glm::vec3(0.60f);
        ball.initialPosition = glm::vec3(-11.4f, 3.8f, 2.75f);
        ball.localPosition = ball.initialPosition;
        ball.position = ball.initialPosition;
        ball.initialLinearVelocity = glm::vec3(2.2f, 0.0f, 0.0f);
        ball.color = glm::vec3(0.88f, 0.34f, 0.24f);
        ball.initialColor = ball.color;
        ApplyPegoPreset(ball, PegoPreset::HeavyMetal);
        ball.material.massKg = 65.0f;
        scene.objects.push_back(ball);

        SceneObject& staticTarget = addBox("Muro Estatico (Impacto PEGO)", {-5.8f, 3.8f, 1.1f}, {0.42f, 1.3f, 1.1f}, {0.76f, 0.48f, 0.32f}, MotionType::Static);
        const uint32_t targetId = staticTarget.id;
        ConvertObjectHierarchyToBogeDestructible(scene, targetId, BogeComplexityLevel::Balanced);
        if (SceneObject* t = scene.FindById(targetId)) {
            t->boge.impactThreshold = 7.5f;
        }
    }

    // 4. ZONA KINEMATICO ANIMADO -> ESTATICO BOGE
    {
        SceneObject& ram = addBox("Ariete Kinematico (Animado)", {-1.6f, 5.8f, 0.95f}, {0.55f, 0.65f, 0.55f}, {0.26f, 0.72f, 0.84f}, MotionType::Kinematic);
        ram.kinematicBehavior = KinematicBehavior::OscillateX;
        ram.kinematicSpeed = 2.4f;
        ram.kinematicAmplitude = 2.4f;

        SceneObject& bar = addBox("Barrera Estatica (Impacto Kinematico)", {0.2f, 5.8f, 0.95f}, {0.38f, 1.15f, 0.95f}, {0.58f, 0.72f, 0.42f}, MotionType::Static);
        const uint32_t barId = bar.id;
        ConvertObjectHierarchyToBogeDestructible(scene, barId, BogeComplexityLevel::Balanced);
        if (SceneObject* b = scene.FindById(barId)) {
            b->boge.impactThreshold = 7.5f;
        }
    }

    // 5. ZONA CHOQUE MUTUO DINAMICO BOGE + DINAMICO BOGE
    {
        SceneObject& dynA = addBox("Bloque Dinamico BOGE A", {5.8f, 4.0f, 1.1f}, {0.58f, 0.58f, 0.58f}, {0.86f, 0.58f, 0.24f}, MotionType::Dynamic);
        ApplyPegoPreset(dynA, PegoPreset::Wood);
        dynA.material.massKg = 28.0f;
        dynA.initialLinearVelocity = glm::vec3(4.8f, 0.0f, 1.2f);
        ConvertObjectHierarchyToBogeDestructible(scene, dynA.id, BogeComplexityLevel::Fast);

        SceneObject& dynB = addBox("Bloque Dinamico BOGE B", {9.4f, 4.0f, 1.1f}, {0.58f, 0.58f, 0.58f}, {0.34f, 0.74f, 0.86f}, MotionType::Dynamic);
        ApplyPegoPreset(dynB, PegoPreset::Wood);
        dynB.material.massKg = 28.0f;
        dynB.initialLinearVelocity = glm::vec3(-4.8f, 0.0f, 1.2f);
        ConvertObjectHierarchyToBogeDestructible(scene, dynB.id, BogeComplexityLevel::Fast);
    }

    // 6. Personaje Riggeado (ChICO.fbx) + animaciones Mixamo frente a la Zona 1
    const std::filesystem::path fbxRoot = fbxFolder.empty() ? ProjectPath("character_and_animations") : std::filesystem::path(std::u8string(fbxFolder.begin(), fbxFolder.end()));
    const std::filesystem::path chicoPath = fbxRoot / "ChICO.fbx";
    if (std::filesystem::exists(chicoPath)) {
        CharacterAsset chico;
        std::string err;
        if (ImportRiggedCharacterFbx(chicoPath.string(), chico, &err)) {
            int animCount = 0;
            ImportMixamoAnimationsFolder(fbxRoot.string(), chico, animCount, &err);
            chico.id = 1;
            chico.characterPhysicsApplied = true;
            scene.characterAssets.push_back(std::move(chico));
            const CharacterAsset& stored = scene.characterAssets.back();

            SceneObject charObj;
            charObj.id = nextId++;
            charObj.materialId = charObj.id;
            charObj.name = stored.name;
            charObj.shape = ShapeType::Character;
            charObj.characterAssetId = stored.id;
            charObj.pegoType = PegoPhysicsType::Kinematic;
            charObj.motion = MotionType::Kinematic;
            charObj.physicsEnabled = true;
            charObj.halfExtents = glm::vec3(stored.radiusMeters, stored.radiusMeters, stored.heightMeters * 0.5f);
            charObj.initialPosition = glm::vec3(0.0f, 0.0f, 0.0f);
            charObj.localPosition = charObj.initialPosition;
            charObj.position = charObj.initialPosition;
            charObj.initialRotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
            charObj.localRotation = charObj.initialRotation;
            charObj.rotation = charObj.initialRotation;
            charObj.skinnedCharacterVertices.resize(stored.bindVertices.size());
            for (size_t i = 0; i < stored.bindVertices.size(); ++i) {
                charObj.skinnedCharacterVertices[i].position = stored.bindVertices[i].position;
                charObj.skinnedCharacterVertices[i].normal = stored.bindVertices[i].normal;
                charObj.skinnedCharacterVertices[i].color = stored.bindVertices[i].color;
            }
            scene.objects.push_back(std::move(charObj));

            scene.thirdPersonCamera.enabled = true;
            scene.thirdPersonCamera.distanceMeters = 4.6f;
            scene.thirdPersonCamera.heightOffsetMeters = 1.50f;
            scene.thirdPersonCamera.shoulderOffsetMeters = 0.35f;
            scene.thirdPersonCamera.yaw = 1.5708f;
            scene.thirdPersonCamera.pitch = 0.25f;
        }
    }

    return scene;
}

} // namespace oge
