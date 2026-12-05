// Built-in PEGO / BOGE / FEGO showcase scenes (point 3 of the improvement plan).
#include "scene/pego_demo_scenes.hpp"

#include "character/fbx_importer.hpp"
#include "core/paths.hpp"
#include "environment/env_systems.hpp"
#include "physics/boge_world.hpp"
#include "physics/fego_fluid.hpp"
#include "physics/physics_world.hpp"
#include "cinematics/cinematic_planner.hpp"
#include "physics/zego_cloth.hpp"
#include <array>
#include <cmath>
#include <filesystem>
#include <glm/gtc/quaternion.hpp>
#include <utility>

namespace oge {

namespace {

constexpr const char* kTitles[kPegoDemoCount] = {
    "PEGO 1 - Parque de Triggers",
    "PEGO 2 - Destruccion BOGE y Precalculo",
    "PEGO 3 - Mecanismos y Cuerpos Blandos",
    "PEGO 4 - Fluidos FEGO",
};
constexpr const char* kDescriptions[kPegoDemoCount] = {
    "Todos los tipos de Trigger Box: salto, rampa de lanzamiento inclinada, gravedad cero, reinicio, "
    "nado, mano en la pared, puerta con tecla F y ascensor automatico.",
    "Muros BOGE rotos por PEGO: misma escena con trozos en tiempo real (izquierda) y con trayectorias "
    "precalculadas que se desvanecen (derecha); ariete animado por keyframes, domino y personaje.",
    "Uniones PEGO (bisagra, motor, piston, pendulos), plataforma movil, empujador animado por keyframes "
    "y cuerpos blandos (gelatina, inflable, cojin).",
    "Estanque FEGO con fuente (emisor), desague, olas que siguen al personaje, cajas que flotan y derivan "
    "con la corriente, un bloque que se hunde y escalones sumergidos; al lado, una poza de lava con brillo propio.",
};
constexpr const char* kFiles[kPegoDemoCount] = {
    "pego_1_parque_triggers.oge",
    "pego_2_destruccion_precalculo.oge",
    "pego_3_mecanismos.oge",
    "pego_4_fluidos.oge",
};

/// Small helper that assigns ids and fills the transform fields consistently.
class SceneBuilder {
public:
    explicit SceneBuilder(Scene& s) : scene_(s) {}

    SceneObject& Box(const std::string& name, const glm::vec3& pos, const glm::vec3& half, const glm::vec3& color,
                     MotionType motion, const glm::quat& rot = glm::quat(1, 0, 0, 0)) {
        SceneObject o;
        o.shape = ShapeType::Box;
        o.motion = motion;
        o.physicsEnabled = true;
        o.halfExtents = half;
        o.color = color;
        o.initialColor = color;
        o.InferPegoTypeFromLegacy();
        return Push(std::move(o), name, pos, rot);
    }

    SceneObject& Trigger(const std::string& name, TriggerActionType action, const glm::vec3& pos, const glm::vec3& half,
                         const glm::quat& rot = glm::quat(1, 0, 0, 0)) {
        SceneObject o;
        o.shape = ShapeType::Trigger;
        o.pegoType = PegoPhysicsType::Static;
        o.motion = MotionType::Static;
        o.physicsEnabled = true;
        o.halfExtents = half;
        o.trigger.action = action;
        return Push(std::move(o), name, pos, rot);
    }

    SceneObject& Push(SceneObject o, const std::string& name, const glm::vec3& pos, const glm::quat& rot) {
        o.id = nextId_++;
        o.materialId = o.id;
        o.name = name;
        o.initialPosition = pos;
        o.localPosition = pos;
        o.position = pos;
        o.initialRotation = glm::normalize(rot);
        o.localRotation = o.initialRotation;
        o.rotation = o.initialRotation;
        scene_.objects.push_back(std::move(o));
        return scene_.objects.back();
    }

    uint32_t NextId() const { return nextId_; }

private:
    Scene& scene_;
    uint32_t nextId_ = 1;
};

void AddKey(SceneObject& o, AnimTargetProperty prop, int axis, float frame, float value) {
    AnimationChannel* ch = nullptr;
    for (auto& c : o.animationChannels) {
        if (c.property == prop && c.arrayIndex == axis) ch = &c;
    }
    if (!ch) {
        o.animationChannels.push_back({prop, axis, {}});
        ch = &o.animationChannels.back();
    }
    Keyframe k;
    k.frame = frame;
    k.value = value;
    k.interpolation = KeyframeInterpolation::Bezier;
    k.handleLeft = glm::vec2(frame - 4.0f, value);
    k.handleRight = glm::vec2(frame + 4.0f, value);
    ch->keyframes.push_back(k);
}

void AddSun(SceneBuilder& b) {
    SceneObject sun;
    sun.shape = ShapeType::Light;
    sun.motion = MotionType::Static;
    sun.physicsEnabled = false;
    sun.light.type = LightType::Sun;
    sun.light.intensity = 2.8f;
    sun.light.color = glm::vec3(1.0f, 0.95f, 0.88f);
    sun.light.castShadows = true;
    b.Push(std::move(sun), "Sol", {8.0f, -6.0f, 14.0f},
           glm::angleAxis(glm::radians(-45.0f), glm::normalize(glm::vec3(1.0f, 0.5f, 0.0f))));
}

/// Adds the playable rigged character (ChICO.fbx + Mixamo clips) when the project ships them.
bool AddPlayableCharacter(Scene& scene, SceneBuilder& b, const glm::vec3& pos, float cameraYaw) {
    const std::filesystem::path root = ProjectPath("character_and_animations");
    const std::filesystem::path chicoPath = root / "ChICO.fbx";
    std::error_code ec;
    if (!std::filesystem::exists(chicoPath, ec)) return false;
    CharacterAsset chico;
    std::string err;
    if (!ImportRiggedCharacterFbx(chicoPath.string(), chico, &err)) return false;
    int animCount = 0;
    ImportMixamoAnimationsFolder(root.string(), chico, animCount, &err);
    chico.id = 1;
    chico.characterPhysicsApplied = true;
    scene.characterAssets.push_back(std::move(chico));
    const CharacterAsset& stored = scene.characterAssets.back();

    SceneObject c;
    c.shape = ShapeType::Character;
    c.characterAssetId = stored.id;
    c.pegoType = PegoPhysicsType::Kinematic;
    c.motion = MotionType::Kinematic;
    c.physicsEnabled = true;
    c.halfExtents = glm::vec3(stored.radiusMeters, stored.radiusMeters, stored.heightMeters * 0.5f);
    c.skinnedCharacterVertices.resize(stored.bindVertices.size());
    for (size_t i = 0; i < stored.bindVertices.size(); ++i) {
        c.skinnedCharacterVertices[i].position = stored.bindVertices[i].position;
        c.skinnedCharacterVertices[i].normal = stored.bindVertices[i].normal;
        c.skinnedCharacterVertices[i].color = stored.bindVertices[i].color;
    }
    b.Push(std::move(c), stored.name, pos, glm::quat(1, 0, 0, 0));

    scene.thirdPersonCamera.enabled = true;
    scene.thirdPersonCamera.distanceMeters = 5.2f;
    scene.thirdPersonCamera.heightOffsetMeters = 1.5f;
    scene.thirdPersonCamera.shoulderOffsetMeters = 0.35f;
    scene.thirdPersonCamera.yaw = cameraYaw;
    scene.thirdPersonCamera.pitch = 0.28f;
    return true;
}

// ---------------------------------------------------------------------------------------------
// Demo 1: every trigger box type in one walkable park
// ---------------------------------------------------------------------------------------------
void BuildTriggerPark(Scene& s) {
    s.name = kTitles[0];
    s.cameraTarget = glm::vec3(0.0f, 2.0f, 1.0f);
    s.cameraDistance = 26.0f;
    s.cameraYaw = -1.25f;
    s.cameraPitch = 0.62f;
    s.timeline.frameStart = 1;
    s.timeline.frameEnd = 120;
    SceneBuilder b(s);

    b.Box("Suelo", {0, 0, -0.25f}, {22.0f, 18.0f, 0.25f}, {0.36f, 0.38f, 0.40f}, MotionType::Static);
    AddSun(b);

    // 1. Plataforma de salto (Impulso vertical): rebota como un trampolin
    b.Box("Base Trampolin", {-6.0f, -6.0f, 0.05f}, {1.2f, 1.2f, 0.05f}, {0.95f, 0.55f, 0.15f}, MotionType::Static);
    b.Trigger("Trampolin (Impulso)", TriggerActionType::ImpulseUp, {-6.0f, -6.0f, 0.7f}, {1.2f, 1.2f, 0.6f})
        .trigger.strength = 10.0f;

    // 2. Rampa de lanzamiento inclinada: el Impulso sigue el eje Z local de la caja (35 grados hacia +X)
    const glm::quat launchTilt = glm::angleAxis(glm::radians(35.0f), glm::vec3(0, 1, 0));
    b.Box("Base Lanzador", {-1.0f, -6.0f, 0.05f}, {1.0f, 1.0f, 0.05f}, {0.95f, 0.25f, 0.25f}, MotionType::Static);
    b.Trigger("Lanzador Inclinado (Impulso 35 grados)", TriggerActionType::ImpulseUp, {-1.0f, -6.0f, 0.7f}, {1.0f, 1.0f, 0.6f}, launchTilt)
        .trigger.strength = 11.0f;
    b.Box("Plataforma de Aterrizaje", {7.0f, -6.0f, 1.0f}, {2.5f, 2.0f, 1.0f}, {0.30f, 0.55f, 0.80f}, MotionType::Static);
    // Cajas que caen sobre el lanzador para verlo funcionar sin personaje
    for (int i = 0; i < 3; ++i) {
        SceneObject& crate = b.Box("Caja Lanzada " + std::to_string(i + 1), {-1.0f + 0.3f * static_cast<float>(i), -6.0f, 3.0f + 2.5f * static_cast<float>(i)},
                                   glm::vec3(0.3f), {0.80f, 0.60f, 0.30f}, MotionType::Dynamic);
        ApplyPegoPreset(crate, PegoPreset::Wood);
    }

    // 3. Columna de Gravedad Cero con cajas y pelotas flotando
    b.Trigger("Columna Gravedad Cero", TriggerActionType::ZeroGravityZone, {-12.0f, 3.0f, 5.0f}, {2.5f, 2.5f, 5.0f});
    for (int i = 0; i < 6; ++i) {
        const float a = static_cast<float>(i) * 1.047f;
        SceneObject& f = b.Box("Caja Flotante " + std::to_string(i + 1),
                               {-12.0f + 1.4f * std::cos(a), 3.0f + 1.4f * std::sin(a), 1.0f + 0.9f * static_cast<float>(i)},
                               glm::vec3(0.25f), {0.55f, 0.85f, 0.95f}, MotionType::Dynamic,
                               glm::angleAxis(a, glm::normalize(glm::vec3(1, 1, 0))));
        ApplyPegoPreset(f, PegoPreset::Wood);
        f.initialLinearVelocity = glm::vec3(0.4f * std::sin(a), -0.4f * std::cos(a), 0.35f);
    }

    // 4. Zona de reinicio (Teletransporte al inicio): borde rojo al fondo del parque
    b.Box("Borde de Reinicio", {0.0f, 12.5f, 0.02f}, {6.0f, 1.2f, 0.02f}, {0.85f, 0.15f, 0.15f}, MotionType::Static);
    b.Trigger("Zona de Reinicio (Teletransporte)", TriggerActionType::TeleportToStart, {0.0f, 12.5f, 1.0f}, {6.0f, 1.2f, 1.0f});
    SceneObject& rollBall = b.Box("Caja que Vuelve al Inicio", {0.0f, 6.0f, 0.5f}, glm::vec3(0.4f), {0.95f, 0.85f, 0.25f}, MotionType::Dynamic);
    ApplyPegoPreset(rollBall, PegoPreset::Ice);
    rollBall.initialLinearVelocity = glm::vec3(0.0f, 4.5f, 0.0f);

    // 5. Piscina: volumen de agua PEGO (flotacion) + Box de Nado para el personaje
    b.Box("Fondo Piscina", {12.0f, 6.0f, 0.02f}, {3.6f, 3.0f, 0.04f}, {0.16f, 0.24f, 0.30f}, MotionType::Static);
    b.Box("Borde Piscina N", {12.0f, 9.2f, 0.6f}, {3.8f, 0.2f, 0.6f}, {0.7f, 0.7f, 0.66f}, MotionType::Static);
    b.Box("Borde Piscina S", {12.0f, 2.8f, 0.6f}, {3.8f, 0.2f, 0.6f}, {0.7f, 0.7f, 0.66f}, MotionType::Static);
    b.Box("Borde Piscina E", {15.8f, 6.0f, 0.6f}, {0.2f, 3.0f, 0.6f}, {0.7f, 0.7f, 0.66f}, MotionType::Static);
    SceneObject& water = b.Box("Agua PEGO", {12.0f, 6.0f, 0.62f}, {3.6f, 3.0f, 0.56f}, {0.10f, 0.45f, 0.72f}, MotionType::Static);
    ApplyPegoPreset(water, PegoPreset::CalmWater);
    b.Trigger("Box de Nado", TriggerActionType::WaterSwimVolume, {12.0f, 6.0f, 0.64f}, {3.6f, 3.0f, 0.6f});
    for (int i = 0; i < 3; ++i) {
        SceneObject& fl = b.Box("Tabla Flotante " + std::to_string(i + 1), {10.8f + 1.2f * static_cast<float>(i), 6.0f, 2.0f + 0.6f * static_cast<float>(i)},
                                {0.5f, 0.3f, 0.12f}, {0.70f, 0.48f, 0.26f}, MotionType::Dynamic);
        ApplyPegoPreset(fl, PegoPreset::FloatingWood);
    }

    // 6. Muro con mano procedural (WallTouchIK): el personaje apoya la mano al caminar junto a el
    b.Box("Muro para Tocar", {4.0f, 5.0f, 1.3f}, {3.0f, 0.25f, 1.3f}, {0.62f, 0.52f, 0.44f}, MotionType::Static);
    b.Trigger("Toque de Pared (Mano IK)", TriggerActionType::WallTouchIK, {4.0f, 4.3f, 1.1f}, {3.0f, 0.6f, 1.1f});

    // 7. Puerta con tecla F (Interactuar): se abre y se cierra sola 1 s despues de alejarse
    SceneObject& door = b.Box("Puerta (Tecla F)", {-5.0f, 6.0f, 1.2f}, {0.15f, 1.1f, 1.2f}, {0.28f, 0.76f, 0.62f}, MotionType::Kinematic);
    door.pegoType = PegoPhysicsType::Kinematic;
    AddKey(door, AnimTargetProperty::Location, 2, 1.0f, 1.2f);
    AddKey(door, AnimTargetProperty::Location, 2, 30.0f, 3.6f);
    const uint32_t doorId = door.id;
    b.Box("Marco Izquierdo", {-5.0f, 4.6f, 1.2f}, {0.25f, 0.3f, 1.2f}, {0.4f, 0.4f, 0.42f}, MotionType::Static);
    b.Box("Marco Derecho", {-5.0f, 7.4f, 1.2f}, {0.25f, 0.3f, 1.2f}, {0.4f, 0.4f, 0.42f}, MotionType::Static);
    SceneObject& fTrig = b.Trigger("Interactuar Puerta (F)", TriggerActionType::InteractCharacter, {-3.8f, 6.0f, 1.0f}, {1.0f, 1.4f, 1.0f});
    fTrig.trigger.targetObjectId = doorId;
    fTrig.trigger.interactPlayMode = TriggerInteractPlayMode::PlayAndReverse;

    // 8. Ascensor automatico (Disparador de Animacion): sube al pisarlo, sin teclas
    SceneObject& lift = b.Box("Ascensor", {4.0f, -0.5f, 0.15f}, {1.2f, 1.2f, 0.15f}, {0.85f, 0.85f, 0.30f}, MotionType::Kinematic);
    lift.pegoType = PegoPhysicsType::Kinematic;
    AddKey(lift, AnimTargetProperty::Location, 2, 1.0f, 0.15f);
    AddKey(lift, AnimTargetProperty::Location, 2, 72.0f, 3.15f);
    const uint32_t liftId = lift.id;
    b.Box("Terraza del Ascensor", {7.6f, -0.5f, 1.5f}, {2.2f, 1.6f, 1.5f}, {0.45f, 0.55f, 0.50f}, MotionType::Static);
    SceneObject& aTrig = b.Trigger("Subir Ascensor (Automatico)", TriggerActionType::AnimationTrigger, {4.0f, -0.5f, 2.6f}, {1.1f, 1.1f, 2.5f}); // whole shaft: riding counts as inside
    aTrig.trigger.targetObjectId = liftId;
    aTrig.trigger.animTriggerLoop = false;
    aTrig.trigger.interactPlayMode = TriggerInteractPlayMode::PlayAndReverse; // comes back down after you leave

    // 9. Disparador simple (Solo Detectar): cuenta lo que lo atraviesa (ver panel PEGO)
    b.Trigger("Sensor (Solo Detectar)", TriggerActionType::DetectOnly, {0.0f, 6.0f, 1.0f}, {1.5f, 1.5f, 1.0f});

    AddPlayableCharacter(s, b, {0.0f, -1.0f, 0.0f}, 1.5708f);
}

// ---------------------------------------------------------------------------------------------
// Demo 2: BOGE destruction driven by PEGO bodies, real-time vs pre-baked debris side by side
// ---------------------------------------------------------------------------------------------
void BuildDestructionPrebake(Scene& s) {
    s.name = kTitles[1];
    s.cameraTarget = glm::vec3(0.0f, 2.0f, 1.2f);
    s.cameraDistance = 24.0f;
    s.cameraYaw = -1.5708f;
    s.cameraPitch = 0.45f;
    s.timeline.frameStart = 1;
    s.timeline.frameEnd = 96;
    SceneBuilder b(s);

    b.Box("Suelo", {0, 0, -0.25f}, {22.0f, 18.0f, 0.25f}, {0.30f, 0.32f, 0.34f}, MotionType::Static);
    AddSun(b);

    // Two identical lanes: a heavy ball rolls down a ramp into a breakable wall.
    // Left lane = real-time debris, right lane = pre-baked trajectories + fade out (cheaper at runtime).
    for (int lane = 0; lane < 2; ++lane) {
        const bool prebaked = (lane == 1);
        const float x = prebaked ? 5.0f : -5.0f;
        const std::string tag = prebaked ? " (Precalculado)" : " (Tiempo Real)";
        const glm::quat rampRot = glm::angleAxis(glm::radians(-18.0f), glm::vec3(1, 0, 0));
        b.Box("Rampa" + tag, {x, -9.0f, 1.3f}, {1.4f, 3.0f, 0.12f}, {0.35f, 0.42f, 0.52f}, MotionType::Static, rampRot);
        SceneObject ball;
        ball.shape = ShapeType::Sphere;
        ball.motion = MotionType::Dynamic;
        ball.physicsEnabled = true;
        ball.halfExtents = glm::vec3(0.6f);
        ball.color = prebaked ? glm::vec3(0.25f, 0.55f, 0.90f) : glm::vec3(0.90f, 0.35f, 0.25f);
        ball.initialColor = ball.color;
        ApplyPegoPreset(ball, PegoPreset::HeavyMetal);
        ball.material.massKg = 70.0f;
        ball.initialLinearVelocity = glm::vec3(0.0f, 2.5f, 0.0f);
        b.Push(std::move(ball), "Bola de Demolicion" + tag, {x, -11.5f, 2.9f}, glm::quat(1, 0, 0, 0));

        SceneObject& wall = b.Box("Muro Rompible" + tag, {x, -2.0f, 1.2f}, {1.8f, 0.3f, 1.2f},
                                  prebaked ? glm::vec3(0.55f, 0.65f, 0.80f) : glm::vec3(0.78f, 0.48f, 0.32f), MotionType::Static);
        const uint32_t wallId = wall.id;
        ConvertObjectHierarchyToBogeDestructible(s, wallId, BogeComplexityLevel::Balanced);
        if (SceneObject* w = s.FindById(wallId)) {
            w->boge.impactThreshold = 2.5f;
            w->boge.prebakedDebrisFadeOut = prebaked;
        }
    }

    // Keyframed ram (timeline animation, not a physics body push) smashing an anchored pillar every 4 s
    SceneObject& ram = b.Box("Ariete Animado (Keyframes)", {-2.5f, 6.0f, 1.0f}, {0.6f, 0.6f, 0.6f}, {0.26f, 0.72f, 0.84f}, MotionType::Kinematic);
    ram.pegoType = PegoPhysicsType::Kinematic;
    AddKey(ram, AnimTargetProperty::Location, 0, 1.0f, -2.5f);
    AddKey(ram, AnimTargetProperty::Location, 0, 60.0f, -2.5f);
    AddKey(ram, AnimTargetProperty::Location, 0, 72.0f, 0.6f);
    AddKey(ram, AnimTargetProperty::Location, 0, 96.0f, -2.5f);
    SceneObject& pillar = b.Box("Pilar Anclado", {1.4f, 6.0f, 1.4f}, {0.5f, 0.5f, 1.4f}, {0.62f, 0.64f, 0.68f}, MotionType::Static);
    const uint32_t pillarId = pillar.id;
    ConvertObjectHierarchyToBogeDestructible(s, pillarId, BogeComplexityLevel::UltraVoronoi);
    if (SceneObject* p = s.FindById(pillarId)) {
        p->boge.supportAnchoredBase = true;
        p->boge.impactThreshold = 2.0f;
    }

    // Domino row (PEGO dynamic) ending in a destructible crate
    for (int i = 0; i < 8; ++i) {
        const glm::quat firstTilt = (i == 0) ? glm::angleAxis(glm::radians(18.0f), glm::vec3(0, 1, 0)) : glm::quat(1, 0, 0, 0);
        SceneObject& d = b.Box("Domino " + std::to_string(i + 1), {-10.0f + 1.0f * static_cast<float>(i), 12.0f, 0.9f}, {0.1f, 0.5f, 0.9f},
                               {0.92f, 0.92f, 0.88f}, MotionType::Dynamic, firstTilt);
        ApplyPegoPreset(d, PegoPreset::Wood);
        d.material.massKg = 12.0f;
    }
    SceneObject& crate = b.Box("Caja Rompible (Domino)", {-1.4f, 12.0f, 0.5f}, glm::vec3(0.5f), {0.78f, 0.56f, 0.28f}, MotionType::Dynamic);
    ApplyPegoPreset(crate, PegoPreset::Wood);
    const uint32_t crateId = crate.id;
    ConvertObjectHierarchyToBogeDestructible(s, crateId, BogeComplexityLevel::Fast);
    if (SceneObject* c = s.FindById(crateId)) c->boge.impactThreshold = 0.8f;

    // Breakable wall for the player (left click / F) next to the start point
    SceneObject& pw = b.Box("Muro del Jugador (Click Izq / F)", {9.0f, 6.0f, 1.0f}, {0.9f, 0.28f, 1.0f}, {0.72f, 0.36f, 0.26f}, MotionType::Static);
    const uint32_t pwId = pw.id;
    ConvertObjectHierarchyToBogeDestructible(s, pwId, BogeComplexityLevel::Balanced);
    if (SceneObject* w = s.FindById(pwId)) {
        w->boge.supportAnchoredBase = false;
        w->boge.destroyActions.push_back({CharacterAnimRole::AttackPrimary, 0, FormatCharacterActionLabel(CharacterAnimRole::AttackPrimary)});
        w->boge.destroyActions.push_back({CharacterAnimRole::Interact, 0, FormatCharacterActionLabel(CharacterAnimRole::Interact)});
    }

    AddPlayableCharacter(s, b, {9.0f, 3.0f, 0.0f}, -1.5708f);
}

// ---------------------------------------------------------------------------------------------
// Demo 3: joints, moving platforms, animation pushing physics, and soft bodies
// ---------------------------------------------------------------------------------------------
void BuildMechanisms(Scene& s) {
    s.name = kTitles[2];
    s.cameraTarget = glm::vec3(0.0f, 0.0f, 1.0f);
    s.cameraDistance = 22.0f;
    s.cameraYaw = -1.1f;
    s.cameraPitch = 0.55f;
    s.timeline.frameStart = 1;
    s.timeline.frameEnd = 96;
    SceneBuilder b(s);

    b.Box("Suelo", {0, 0, -0.25f}, {20.0f, 16.0f, 0.25f}, {0.34f, 0.36f, 0.38f}, MotionType::Static);
    AddSun(b);

    // 1. Puerta con bisagra (limites 0..95 grados) empujada por una bola
    SceneObject& door = b.Box("Puerta con Bisagra", {-8.0f, -4.0f, 1.1f}, {0.08f, 1.0f, 1.05f}, {0.55f, 0.38f, 0.22f}, MotionType::Dynamic);
    ApplyPegoPreset(door, PegoPreset::HingeDoor);
    door.physicsJoint.anchorOffset = glm::vec3(0.0f, -1.0f, 0.0f); // hinge on the door edge
    SceneObject ball;
    ball.shape = ShapeType::Sphere;
    ball.motion = MotionType::Dynamic;
    ball.physicsEnabled = true;
    ball.halfExtents = glm::vec3(0.4f);
    ball.color = glm::vec3(0.9f, 0.3f, 0.25f);
    ball.initialColor = ball.color;
    ApplyPegoPreset(ball, PegoPreset::RubberBall);
    ball.initialLinearVelocity = glm::vec3(-6.0f, 0.0f, 0.0f);
    b.Push(std::move(ball), "Bola contra la Puerta", {-3.0f, -3.6f, 0.4f}, glm::quat(1, 0, 0, 0));

    // 2. Molino con motor (bisagra con motor de velocidad) que barre cajas
    SceneObject& fan = b.Box("Molino con Motor", {0.0f, -5.0f, 0.45f}, {2.0f, 0.15f, 0.15f}, {0.25f, 0.70f, 0.85f}, MotionType::Dynamic);
    ApplyPegoPreset(fan, PegoPreset::MotorFan);
    fan.physicsJoint.motorTarget = 2.5f;
    for (int i = 0; i < 4; ++i) {
        const float a = static_cast<float>(i) * 1.5708f + 0.6f;
        SceneObject& c = b.Box("Caja Barrida " + std::to_string(i + 1), {1.4f * std::cos(a), -5.0f + 1.4f * std::sin(a), 0.3f},
                               glm::vec3(0.3f), {0.80f, 0.60f, 0.30f}, MotionType::Dynamic);
        ApplyPegoPreset(c, PegoPreset::Wood);
        c.material.massKg = 4.0f;
    }

    // 3. Piston vertical (union deslizante con motor) que levanta una caja
    SceneObject& piston = b.Box("Piston", {6.0f, -4.0f, 0.3f}, {0.8f, 0.8f, 0.3f}, {0.70f, 0.70f, 0.75f}, MotionType::Dynamic);
    ApplyPegoPreset(piston, PegoPreset::SliderPiston);
    piston.physicsJoint.limitMin = 0.0f;
    piston.physicsJoint.limitMax = 2.5f;
    piston.physicsJoint.motorTarget = 0.8f;
    SceneObject& lifted = b.Box("Caja sobre el Piston", {6.0f, -4.0f, 0.95f}, glm::vec3(0.35f), {0.85f, 0.75f, 0.30f}, MotionType::Dynamic);
    ApplyPegoPreset(lifted, PegoPreset::Wood);

    // 4. Pendulos en fila: el primero sale empujado y transmite el golpe
    b.Box("Viga de Pendulos", {-6.0f, 5.0f, 3.6f}, {2.2f, 0.15f, 0.15f}, {0.4f, 0.4f, 0.42f}, MotionType::Static);
    for (int i = 0; i < 4; ++i) {
        SceneObject pend;
        pend.shape = ShapeType::Sphere;
        pend.motion = MotionType::Dynamic;
        pend.physicsEnabled = true;
        pend.halfExtents = glm::vec3(0.35f);
        pend.color = glm::vec3(0.75f, 0.78f, 0.82f);
        pend.initialColor = pend.color;
        ApplyPegoPreset(pend, PegoPreset::Pendulum);
        pend.physicsJoint.anchorOffset = glm::vec3(0.0f, 0.0f, 1.9f);
        pend.material.restitution = 0.9f;
        pend.material.massKg = 6.0f;
        if (i == 0) pend.initialLinearVelocity = glm::vec3(-5.0f, 0.0f, 0.0f);
        b.Push(std::move(pend), "Pendulo " + std::to_string(i + 1), {-7.05f + 0.7f * static_cast<float>(i), 5.0f, 1.7f}, glm::quat(1, 0, 0, 0));
    }

    // 5. Plataforma movil (cinematica, sube y baja) con una caja encima
    SceneObject& plat = b.Box("Plataforma Movil", {0.0f, 5.0f, 0.6f}, {1.3f, 1.3f, 0.15f}, {0.85f, 0.85f, 0.30f}, MotionType::Kinematic);
    ApplyPegoPreset(plat, PegoPreset::MovingPlatform);
    plat.kinematicAmplitude = 1.2f;
    SceneObject& rider = b.Box("Caja Pasajera", {0.0f, 5.0f, 1.2f}, glm::vec3(0.35f), {0.80f, 0.60f, 0.30f}, MotionType::Dynamic);
    ApplyPegoPreset(rider, PegoPreset::Wood);

    // 6. Empujador animado por keyframes (timeline) que barre una mesa llena de cajas
    b.Box("Mesa", {6.0f, 5.0f, 0.5f}, {1.8f, 1.0f, 0.5f}, {0.45f, 0.32f, 0.20f}, MotionType::Static);
    SceneObject& pusher = b.Box("Empujador Animado (Keyframes)", {3.6f, 5.0f, 1.35f}, {0.2f, 0.9f, 0.35f}, {0.26f, 0.72f, 0.84f}, MotionType::Kinematic);
    pusher.pegoType = PegoPhysicsType::Kinematic;
    AddKey(pusher, AnimTargetProperty::Location, 0, 1.0f, 3.6f);
    AddKey(pusher, AnimTargetProperty::Location, 0, 24.0f, 3.6f);
    AddKey(pusher, AnimTargetProperty::Location, 0, 72.0f, 8.4f);
    AddKey(pusher, AnimTargetProperty::Location, 0, 96.0f, 3.6f);
    for (int i = 0; i < 6; ++i) {
        SceneObject& c = b.Box("Caja de la Mesa " + std::to_string(i + 1),
                               {4.8f + 0.55f * static_cast<float>(i % 3), 4.6f + 0.8f * static_cast<float>(i / 3), 1.25f},
                               glm::vec3(0.22f), {0.80f, 0.60f, 0.30f}, MotionType::Dynamic);
        ApplyPegoPreset(c, PegoPreset::Wood);
        c.material.massKg = 2.0f;
    }

    // 7. Cuerpos blandos que caen y se deforman
    const struct { const char* name; PegoPreset preset; ShapeType shape; glm::vec3 color; } softs[3] = {
        {"Gelatina", PegoPreset::Gelatin, ShapeType::Box, {0.40f, 0.90f, 0.45f}},
        {"Pelota Inflable", PegoPreset::Inflatable, ShapeType::Sphere, {0.95f, 0.55f, 0.20f}},
        {"Cojin", PegoPreset::Cushion, ShapeType::Box, {0.70f, 0.45f, 0.85f}},
    };
    for (int i = 0; i < 3; ++i) {
        SceneObject so;
        so.shape = softs[i].shape;
        so.motion = MotionType::Dynamic;
        so.physicsEnabled = true;
        so.halfExtents = glm::vec3(0.6f, 0.6f, softs[i].preset == PegoPreset::Cushion ? 0.3f : 0.6f);
        so.color = softs[i].color;
        so.initialColor = so.color;
        ApplyPegoPreset(so, softs[i].preset);
        b.Push(std::move(so), softs[i].name, {-1.5f + 2.2f * static_cast<float>(i), 11.0f, 2.5f + 0.8f * static_cast<float>(i)}, glm::quat(1, 0, 0, 0));
    }

    AddPlayableCharacter(s, b, {0.0f, 0.0f, 0.0f}, 1.5708f);
}

// ---------------------------------------------------------------------------------------------
// Demo 4: FEGO fluid grid (container + initial fill + inflow + outflow + character effector)
// ---------------------------------------------------------------------------------------------
SceneObject& AddFluid(SceneBuilder& b, const std::string& name, FegoFluidRole role, const glm::vec3& pos, const glm::vec3& half,
                      FegoPs2Preset preset = FegoPs2Preset::WaterPS2) {
    SceneObject f;
    f.shape = ShapeType::Fluid;
    f.motion = MotionType::Static;
    f.physicsEnabled = false;
    f.pegoType = PegoPhysicsType::None;
    f.halfExtents = half;
    f.fluid.role = role;
    if (role == FegoFluidRole::Container) {
        f.fluid.sizeX = half.x * 2.0f;
        f.fluid.sizeY = half.y * 2.0f;
        f.fluid.maxDepth = half.z * 2.0f;
        ApplyFegoPreset(f.fluid, preset);
        f.fluid.resetRequested = true;
    }
    return b.Push(std::move(f), name, pos, glm::quat(1, 0, 0, 0));
}

void BuildFluids(Scene& s) {
    s.name = kTitles[3];
    s.cameraTarget = glm::vec3(0.0f, 0.0f, 0.5f);
    s.cameraDistance = 20.0f;
    s.cameraYaw = -1.2f;
    s.cameraPitch = 0.6f;
    SceneBuilder b(s);

    b.Box("Suelo", {0, 0, -0.25f}, {20.0f, 16.0f, 0.25f}, {0.40f, 0.38f, 0.33f}, MotionType::Static);
    AddSun(b);

    // Water pond: walls around a 12 x 10 m container, submerged steps and rocks that shape the waves
    b.Box("Muro Estanque N", {0.0f, 5.3f, 0.6f}, {6.5f, 0.3f, 0.6f}, {0.55f, 0.53f, 0.50f}, MotionType::Static);
    b.Box("Muro Estanque S", {0.0f, -5.3f, 0.6f}, {6.5f, 0.3f, 0.6f}, {0.55f, 0.53f, 0.50f}, MotionType::Static);
    b.Box("Muro Estanque O", {-6.3f, 0.0f, 0.6f}, {0.3f, 5.0f, 0.6f}, {0.55f, 0.53f, 0.50f}, MotionType::Static);
    b.Box("Muro Estanque E", {6.3f, 0.0f, 0.6f}, {0.3f, 5.0f, 0.6f}, {0.55f, 0.53f, 0.50f}, MotionType::Static);
    for (int i = 0; i < 3; ++i) {
        b.Box("Escalon Sumergido " + std::to_string(i + 1), {4.6f - 0.8f * static_cast<float>(i), -2.5f, 0.15f + 0.15f * static_cast<float>(2 - i)},
              {0.4f, 1.5f, 0.15f + 0.15f * static_cast<float>(2 - i)}, {0.50f, 0.48f, 0.42f}, MotionType::Static);
    }
    b.Box("Roca 1", {-2.0f, 1.5f, 0.35f}, {0.7f, 0.6f, 0.35f}, {0.42f, 0.40f, 0.38f}, MotionType::Static,
          glm::angleAxis(0.5f, glm::vec3(0, 0, 1)));
    b.Box("Roca 2", {1.5f, 2.6f, 0.25f}, {0.5f, 0.5f, 0.25f}, {0.42f, 0.40f, 0.38f}, MotionType::Static);

    AddFluid(b, "Estanque FEGO (Contenedor)", FegoFluidRole::Container, {0.0f, 0.0f, 1.0f}, {6.0f, 5.0f, 1.0f});
    AddFluid(b, "Agua Inicial", FegoFluidRole::Initial, {0.0f, 0.0f, 0.35f}, {6.0f, 5.0f, 0.35f});
    SceneObject& fountain = AddFluid(b, "Fuente (Emisor)", FegoFluidRole::Inflow, {-4.5f, 3.5f, 1.2f}, {0.6f, 0.6f, 0.6f});
    fountain.fluid.emitRateMetersPerSec = 0.9f;
    fountain.fluid.inflowVelocity = glm::vec3(2.5f, -2.0f, 0.0f);
    SceneObject& drain = AddFluid(b, "Desague", FegoFluidRole::Outflow, {4.5f, 3.5f, 0.5f}, {0.7f, 0.7f, 0.5f});
    drain.fluid.emitRateMetersPerSec = 0.5f;
    SceneObject& wake = AddFluid(b, "Olas del Personaje (Efector)", FegoFluidRole::Effector, {0.0f, -8.0f, 1.0f}, {0.6f, 0.6f, 1.0f});
    wake.fluid.followCharacter = true;
    wake.fluid.effectorStrength = 1.6f;
    SceneObject& paddle = AddFluid(b, "Pala de Olas (Efector Animado)", FegoFluidRole::Effector, {-3.0f, -3.5f, 0.6f}, {0.3f, 1.2f, 0.6f});
    AddKey(paddle, AnimTargetProperty::Location, 0, 1.0f, -3.0f);
    AddKey(paddle, AnimTargetProperty::Location, 0, 36.0f, 0.5f);
    AddKey(paddle, AnimTargetProperty::Location, 0, 72.0f, -3.0f);
    s.timeline.frameStart = 1;
    s.timeline.frameEnd = 72;

    // Floating cargo: PEGO bodies marked "Interactua con Fluidos" float on the FEGO water and drift with the
    // fountain current; the stone block is NOT marked and sinks to the bottom for comparison.
    for (int i = 0; i < 5; ++i) {
        SceneObject& c = b.Box("Caja Flotante FEGO " + std::to_string(i + 1),
                               {-3.5f + 1.6f * static_cast<float>(i), 1.0f - 0.9f * static_cast<float>(i % 2), 2.2f + 0.5f * static_cast<float>(i)},
                               i % 2 == 0 ? glm::vec3(0.35f) : glm::vec3(0.55f, 0.25f, 0.12f), {0.72f, 0.50f, 0.28f}, MotionType::Dynamic,
                               glm::angleAxis(0.4f * static_cast<float>(i), glm::vec3(0, 0, 1)));
        ApplyPegoPreset(c, PegoPreset::Wood);
        c.interactsWithFluid = true;
    }
    SceneObject& stone = b.Box("Bloque de Piedra (se hunde)", {2.5f, -1.0f, 2.2f}, glm::vec3(0.35f), {0.45f, 0.45f, 0.48f}, MotionType::Dynamic);
    ApplyPegoPreset(stone, PegoPreset::Concrete);
    stone.pegoType = PegoPhysicsType::Dynamic;
    stone.material.massKg = 60.0f;

    // Lava pool next to the pond
    b.Box("Borde Lava N", {0.0f, 11.4f, 0.4f}, {3.4f, 0.25f, 0.4f}, {0.20f, 0.18f, 0.17f}, MotionType::Static);
    b.Box("Borde Lava S", {0.0f, 7.6f, 0.4f}, {3.4f, 0.25f, 0.4f}, {0.20f, 0.18f, 0.17f}, MotionType::Static);
    b.Box("Borde Lava O", {-3.2f, 9.5f, 0.4f}, {0.25f, 1.7f, 0.4f}, {0.20f, 0.18f, 0.17f}, MotionType::Static);
    b.Box("Borde Lava E", {3.2f, 9.5f, 0.4f}, {0.25f, 1.7f, 0.4f}, {0.20f, 0.18f, 0.17f}, MotionType::Static);
    AddFluid(b, "Poza de Lava (Contenedor)", FegoFluidRole::Container, {0.0f, 9.5f, 0.6f}, {3.0f, 1.7f, 0.6f}, FegoPs2Preset::LavaPS2);
    AddFluid(b, "Lava Inicial", FegoFluidRole::Initial, {0.0f, 9.5f, 0.25f}, {3.0f, 1.7f, 0.25f});
    SceneObject lavaLight;
    lavaLight.shape = ShapeType::Light;
    lavaLight.physicsEnabled = false;
    lavaLight.light.type = LightType::Point;
    lavaLight.light.color = glm::vec3(1.0f, 0.45f, 0.12f);
    lavaLight.light.intensity = 3.0f;
    lavaLight.light.rangeMeters = 8.0f;
    b.Push(std::move(lavaLight), "Brillo de la Lava", {0.0f, 9.5f, 1.4f}, glm::quat(1, 0, 0, 0));

    AddPlayableCharacter(s, b, {0.0f, -8.0f, 0.0f}, -1.5708f);
}

/// Companion NPC (point 4 demo): a copy of ChICO with an orange shirt that only keeps locomotion clips,
/// so it follows, waits, swims and jumps ledges (no attacks while idle).
bool AddCompanionNpc(Scene& scene, SceneBuilder& b, const glm::vec3& pos) {
    const CharacterAsset* player = nullptr;
    for (const auto& ca : scene.characterAssets) {
        if (ca.id == 1) player = &ca;
    }
    if (!player) return false;
    CharacterAsset npc = *player;
    npc.id = 2;
    npc.name = "Companero";
    npc.characterPhysicsApplied = true;
    npc.enableFootIK = true;
    npc.enableWallHandIK = true;
    std::vector<CharacterAnimClip> kept;
    for (const auto& clip : npc.animations) {
        switch (clip.role) {
        case CharacterAnimRole::Idle:
        case CharacterAnimRole::Walk:
        case CharacterAnimRole::WalkBack:
        case CharacterAnimRole::Run:
        case CharacterAnimRole::Jump:
        case CharacterAnimRole::CrouchIdle:
        case CharacterAnimRole::CrouchWalk:
        case CharacterAnimRole::Swim:
            kept.push_back(clip);
            break;
        default:
            break;
        }
    }
    npc.animations = std::move(kept);
    for (auto& v : npc.bindVertices) {
        // Blue shirt -> orange shirt, so the companion is easy to tell apart from the player
        if (v.color.b > v.color.r + 0.2f && v.color.b > v.color.g + 0.2f) {
            v.color = glm::vec3(0.92f, 0.48f, 0.12f) * std::max(v.color.b, 0.4f);
        }
    }
    scene.characterAssets.push_back(std::move(npc));
    const CharacterAsset& stored = scene.characterAssets.back();

    SceneObject n;
    n.shape = ShapeType::Npc;
    n.characterAssetId = stored.id;
    n.npc.characterAssetId = stored.id;
    n.npc.enabled = true;
    n.npc.followDistanceMeters = 2.4f;
    n.pegoType = PegoPhysicsType::Kinematic;
    n.motion = MotionType::Kinematic;
    n.physicsEnabled = true;
    n.halfExtents = glm::vec3(stored.radiusMeters, stored.radiusMeters, stored.heightMeters * 0.5f);
    n.skinnedCharacterVertices.resize(stored.bindVertices.size());
    for (size_t i = 0; i < stored.bindVertices.size(); ++i) {
        n.skinnedCharacterVertices[i].position = stored.bindVertices[i].position;
        n.skinnedCharacterVertices[i].normal = stored.bindVertices[i].normal;
        n.skinnedCharacterVertices[i].color = stored.bindVertices[i].color;
    }
    b.Push(std::move(n), "Companero (NPC)", pos, glm::quat(1, 0, 0, 0));
    return true;
}

// ---------------------------------------------------------------------------------------------
// Character demo 1: parkour course (steps, ledges, gaps, stairs, ramp, pool, wall) + companion NPC
// ---------------------------------------------------------------------------------------------
void BuildCharacterParkour(Scene& s) {
    s.name = "PERSONAJE 1 - Parkour y Companero";
    s.cameraTarget = glm::vec3(0.0f, 0.0f, 1.0f);
    s.cameraDistance = 28.0f;
    s.cameraYaw = -1.1f;
    s.cameraPitch = 0.65f;
    s.timeline.frameStart = 1;
    s.timeline.frameEnd = 120;
    SceneBuilder b(s);

    b.Box("Suelo", {0, 0, -0.25f}, {24.0f, 18.0f, 0.25f}, {0.36f, 0.38f, 0.40f}, MotionType::Static);
    AddSun(b);

    // 1. Cornisas de altura creciente (fila en +X): 0.3 m se sube caminando, 0.6 y 0.9 m con salto
    //    (el companero tambien salta), 1.6 m es demasiado alta para ambos.
    const float ledgeH[4] = {0.3f, 0.6f, 0.9f, 1.6f};
    const char* ledgeName[4] = {"Escalon 0.3 m (caminando)", "Cornisa 0.6 m (salto)", "Cornisa 0.9 m (salto)", "Muro 1.6 m (muy alto)"};
    const glm::vec3 ledgeCol[4] = {{0.45f, 0.70f, 0.45f}, {0.85f, 0.80f, 0.35f}, {0.90f, 0.55f, 0.25f}, {0.70f, 0.30f, 0.30f}};
    for (int i = 0; i < 4; ++i) {
        const float h = ledgeH[i];
        b.Box(ledgeName[i], {4.0f + 4.5f * static_cast<float>(i), -4.0f, h * 0.5f}, {1.6f, 1.6f, h * 0.5f}, ledgeCol[i], MotionType::Static);
    }

    // 2. Saltos entre plataformas (huecos de 1.2 m y 1.8 m): practica el salto justo al borde
    b.Box("Plataforma Salto A", {-6.0f, -6.0f, 0.5f}, {1.5f, 1.5f, 0.5f}, {0.35f, 0.55f, 0.85f}, MotionType::Static);
    b.Box("Plataforma Salto B (hueco 1.2 m)", {-2.3f, -6.0f, 0.5f}, {1.0f, 1.5f, 0.5f}, {0.35f, 0.55f, 0.85f}, MotionType::Static);
    b.Box("Plataforma Salto C (hueco 1.8 m)", {1.5f, -6.0f, 0.5f}, {1.0f, 1.5f, 0.5f}, {0.35f, 0.55f, 0.85f}, MotionType::Static);
    b.Box("Rampa a Plataforma A", {-9.4f, -6.0f, 0.5f}, {2.0f, 1.2f, 0.08f}, {0.55f, 0.60f, 0.65f}, MotionType::Static,
          glm::angleAxis(glm::radians(-14.0f), glm::vec3(0, 1, 0)));

    // 3. Escalera de 8 peldanos (0.2 m) hasta un mirador
    for (int i = 0; i < 8; ++i) {
        const float top = 0.2f * static_cast<float>(i + 1);
        b.Box("Peldano " + std::to_string(i + 1), {-10.0f, 2.0f + 0.4f * static_cast<float>(i), top * 0.5f}, {1.2f, 0.2f, top * 0.5f},
              {0.62f, 0.60f, 0.56f}, MotionType::Static);
    }
    b.Box("Mirador", {-10.0f, 6.2f, 0.8f}, {2.0f, 1.2f, 0.8f}, {0.62f, 0.60f, 0.56f}, MotionType::Static);

    // 4. Rampa suave (15 grados) y rampa demasiado empinada (50 grados: se resbala)
    b.Box("Rampa Suave (15 grados)", {-3.0f, 6.0f, 0.55f}, {2.2f, 1.2f, 0.1f}, {0.50f, 0.65f, 0.55f}, MotionType::Static,
          glm::angleAxis(glm::radians(-15.0f), glm::vec3(0, 1, 0)));
    b.Box("Rampa Empinada (50 grados)", {2.5f, 6.0f, 1.0f}, {1.4f, 1.2f, 0.1f}, {0.75f, 0.45f, 0.45f}, MotionType::Static,
          glm::angleAxis(glm::radians(-50.0f), glm::vec3(0, 1, 0)));

    // 5. Piscina para nadar, se entra por el lado oeste (el companero nada a tu lado)
    b.Box("Fondo Piscina", {12.0f, 6.0f, 0.02f}, {3.6f, 3.0f, 0.04f}, {0.16f, 0.24f, 0.30f}, MotionType::Static);
    b.Box("Borde Piscina N", {12.0f, 9.2f, 0.6f}, {3.8f, 0.2f, 0.6f}, {0.7f, 0.7f, 0.66f}, MotionType::Static);
    b.Box("Borde Piscina S", {12.0f, 2.8f, 0.6f}, {3.8f, 0.2f, 0.6f}, {0.7f, 0.7f, 0.66f}, MotionType::Static);
    b.Box("Borde Piscina E", {15.8f, 6.0f, 0.6f}, {0.2f, 3.0f, 0.6f}, {0.7f, 0.7f, 0.66f}, MotionType::Static);
    SceneObject& water = b.Box("Agua", {12.0f, 6.0f, 0.62f}, {3.6f, 3.0f, 0.56f}, {0.10f, 0.45f, 0.72f}, MotionType::Static);
    ApplyPegoPreset(water, PegoPreset::CalmWater);
    b.Trigger("Box de Nado", TriggerActionType::WaterSwimVolume, {12.0f, 6.0f, 0.64f}, {3.6f, 3.0f, 0.6f});

    // 6. Muro para apoyar la mano (IK de mano) al caminar pegado a el
    b.Box("Muro (Mano IK)", {4.0f, 11.0f, 1.3f}, {3.0f, 0.25f, 1.3f}, {0.62f, 0.52f, 0.44f}, MotionType::Static);
    b.Trigger("Toque de Pared (Mano IK)", TriggerActionType::WallTouchIK, {4.0f, 10.3f, 1.1f}, {3.0f, 0.6f, 1.1f});

    // 7. Tunel bajo (1.35 m): entra agachado con Ctrl; si sueltas Ctrl dentro, sigues agachado hasta salir
    b.Box("Tunel Bajo - Techo (agachate con Ctrl)", {6.0f, -11.0f, 1.45f}, {3.0f, 1.2f, 0.1f}, {0.55f, 0.45f, 0.70f}, MotionType::Static);
    b.Box("Tunel Bajo - Pared N", {6.0f, -9.9f, 0.675f}, {3.0f, 0.1f, 0.675f}, {0.45f, 0.38f, 0.58f}, MotionType::Static);
    b.Box("Tunel Bajo - Pared S", {6.0f, -12.1f, 0.675f}, {3.0f, 0.1f, 0.675f}, {0.45f, 0.38f, 0.58f}, MotionType::Static);

    if (AddPlayableCharacter(s, b, {0.0f, -1.0f, 0.0f}, 1.5708f)) {
        AddCompanionNpc(s, b, {-2.0f, -1.0f, 0.0f});
    }
}

// ---------------------------------------------------------------------------------------------
// Environment demo 1: rain + painted interactive grass on rolling terrain
// ---------------------------------------------------------------------------------------------
float EnvTerrainHeight(float x, float y) {
    // Gentle hills, flat around the start (|x|,|y| < 4) so the characters spawn on level ground
    const float flat = std::clamp((std::sqrt(x * x + y * y) - 4.0f) / 6.0f, 0.0f, 1.0f);
    return flat * (0.55f * std::sin(x * 0.23f) * std::cos(y * 0.19f) + 0.25f * std::sin(x * 0.11f + y * 0.07f));
}

void BuildRainAndGrass(Scene& s) {
    s.name = "ENTORNO 1 - Lluvia y Pasto";
    s.cameraTarget = glm::vec3(0.0f, 0.0f, 1.0f);
    s.cameraDistance = 26.0f;
    s.cameraYaw = -1.0f;
    s.cameraPitch = 0.55f;
    s.timeline.frameStart = 1;
    s.timeline.frameEnd = 240;
    s.rain.enabled = true;
    s.rain.intensity = 0.7f;
    s.rain.windXY = glm::vec2(2.0f, -0.8f);
    s.rain.fogInfluence = 0.45f;
    s.rain.splashIntensity = 0.8f;
    SceneBuilder b(s);

    // Terrain mesh (40 x 40 m, 1 m cells)
    MeshAsset terrain;
    terrain.id = 1;
    constexpr int kN = 40;
    constexpr float kHalf = 20.0f;
    auto pt = [](float x, float y) { return glm::vec3(x, y, EnvTerrainHeight(x, y)); };
    for (int j = 0; j < kN; ++j) {
        for (int i = 0; i < kN; ++i) {
            const float x0 = -kHalf + static_cast<float>(i), x1 = x0 + 1.0f;
            const float y0 = -kHalf + static_cast<float>(j), y1 = y0 + 1.0f;
            const glm::vec3 a = pt(x0, y0), bb = pt(x1, y0), c = pt(x1, y1), d = pt(x0, y1);
            for (const auto& tri : {std::array<glm::vec3, 3>{a, bb, c}, std::array<glm::vec3, 3>{a, c, d}}) {
                const glm::vec3 n = glm::normalize(glm::cross(tri[1] - tri[0], tri[2] - tri[0]));
                for (const glm::vec3& p : tri) terrain.vertices.push_back({p, n});
            }
        }
    }
    terrain.boundsMin = glm::vec3(-kHalf, -kHalf, -1.0f);
    terrain.boundsMax = glm::vec3(kHalf, kHalf, 1.0f);
    for (const auto& v : terrain.vertices) {
        terrain.boundsMin.z = std::min(terrain.boundsMin.z, v.position.z);
        terrain.boundsMax.z = std::max(terrain.boundsMax.z, v.position.z);
    }
    s.meshAssets.push_back(std::move(terrain));

    SceneObject ground;
    ground.shape = ShapeType::Mesh;
    ground.meshAssetId = 1;
    ground.motion = MotionType::Static;
    ground.pegoType = PegoPhysicsType::Static;
    ground.physicsEnabled = true;
    ground.color = ground.initialColor = glm::vec3(0.30f, 0.27f, 0.18f);
    SceneObject& g = b.Push(std::move(ground), "Terreno con Pasto", glm::vec3(0.0f), glm::quat(1, 0, 0, 0));
    MeasureMeshForGrass(s, g);
    g.grass.windStrength = 0.45f;
    // Paint grass everywhere except a dirt path along X (y in [-1.2, 1.2]) and the shelter floor
    for (float y = -18.0f; y <= 18.0f; y += 1.5f) {
        if (std::abs(y) < 2.2f) continue;
        for (float x = -18.0f; x <= 18.0f; x += 1.5f) {
            if (x > 4.0f && x < 9.0f && y > 4.5f && y < 9.5f) continue;
            PaintGrassZone(s, g, glm::vec3(x, y, 0.0f), 1.3f, 1.0f);
        }
    }
    g.grass.rebuildDirty = true;

    AddSun(b);

    // Shelter: no rain under the roof (rain occlusion), dry floor without grass
    const glm::vec3 shelter(6.5f, 7.0f, EnvTerrainHeight(6.5f, 7.0f));
    for (int k = 0; k < 4; ++k) {
        const float sx = (k & 1) ? 2.0f : -2.0f;
        const float sy = (k & 2) ? 2.0f : -2.0f;
        b.Box("Poste Refugio " + std::to_string(k + 1), shelter + glm::vec3(sx, sy, 1.3f), {0.12f, 0.12f, 1.5f},
              {0.40f, 0.30f, 0.20f}, MotionType::Static);
    }
    b.Box("Techo Refugio (aqui no llueve)", shelter + glm::vec3(0.0f, 0.0f, 2.9f), {2.5f, 2.5f, 0.12f}, {0.55f, 0.25f, 0.20f}, MotionType::Static);

    // Rocks sitting in the grass: grass does not poke through them
    const glm::vec3 rockPos[3] = {{-6.0f, 5.0f, 0.0f}, {-9.0f, -6.0f, 0.0f}, {9.0f, -7.0f, 0.0f}};
    for (int k = 0; k < 3; ++k) {
        const glm::vec3 p(rockPos[k].x, rockPos[k].y, EnvTerrainHeight(rockPos[k].x, rockPos[k].y) + 0.35f);
        b.Box("Roca " + std::to_string(k + 1), p, glm::vec3(0.9f, 0.7f, 0.55f), {0.45f, 0.45f, 0.47f}, MotionType::Static,
              glm::angleAxis(0.6f * static_cast<float>(k + 1), glm::vec3(0, 0, 1)));
    }

    // Crate pushed across the grass by keyframes (grass hidden under it follows it) - plays with Space or P
    SceneObject& slider = b.Box("Caja Deslizante (animada)", {-8.0f, -12.0f, EnvTerrainHeight(-8.0f, -12.0f) + 0.5f}, glm::vec3(0.5f),
                                {0.75f, 0.55f, 0.30f}, MotionType::Kinematic);
    slider.pegoType = PegoPhysicsType::Kinematic;
    AddKey(slider, AnimTargetProperty::Location, 0, 1.0f, -8.0f);
    AddKey(slider, AnimTargetProperty::Location, 0, 120.0f, 8.0f);
    AddKey(slider, AnimTargetProperty::Location, 0, 240.0f, -8.0f);

    // Balls rolling through the grass (dynamic bodies bend the blades as they pass)
    for (int k = 0; k < 3; ++k) {
        SceneObject ball;
        ball.shape = ShapeType::Sphere;
        ball.motion = MotionType::Dynamic;
        ball.physicsEnabled = true;
        ball.halfExtents = glm::vec3(0.35f);
        ball.color = ball.initialColor = glm::vec3(0.85f, 0.25f + 0.25f * static_cast<float>(k), 0.20f);
        ball.InferPegoTypeFromLegacy();
        const glm::vec3 p(-12.0f + 4.0f * static_cast<float>(k), 10.0f, EnvTerrainHeight(-12.0f + 4.0f * static_cast<float>(k), 10.0f) + 0.6f);
        SceneObject& bl = b.Push(std::move(ball), "Pelota en el Pasto " + std::to_string(k + 1), p, glm::quat(1, 0, 0, 0));
        ApplyPegoPreset(bl, PegoPreset::RubberBall);
        bl.initialLinearVelocity = glm::vec3(2.5f, -1.5f, 0.0f);
    }

    if (AddPlayableCharacter(s, b, {0.0f, 0.0f, 0.0f}, 1.5708f)) {
        AddCompanionNpc(s, b, {-2.0f, 0.0f, 0.0f});
    }
}

// ---------------------------------------------------------------------------------------------
// Sound demo 1: ambient music, a speaker inside a room (muffled through the walls) and a bell trigger
// fired by a rolling ball or by the player. Uses the engine's built-in tones (no audio files needed).
// ---------------------------------------------------------------------------------------------
SceneObject MakeDemoAudio(AudioSpatialMode mode, float volume) {
    SceneObject a;
    a.shape = ShapeType::Audio;
    a.motion = MotionType::Static;
    a.physicsEnabled = false;
    a.halfExtents = glm::vec3(0.3f);
    a.audio.spatialMode = mode;
    a.audio.volume = volume;
    a.audio.loop = true;
    a.audio.playing = true;
    return a;
}

void BuildSoundDemo(Scene& s) {
    s.name = "SONIDO 1 - Muros, Ambiente y Triggers";
    s.cameraTarget = glm::vec3(1.0f, 1.0f, 1.0f);
    s.cameraDistance = 22.0f;
    s.cameraYaw = -1.2f;
    s.cameraPitch = 0.6f;
    SceneBuilder b(s);
    b.Box("Suelo", {0.0f, 0.0f, -0.25f}, {18.0f, 18.0f, 0.25f}, {0.42f, 0.44f, 0.40f}, MotionType::Static);
    AddSun(b);

    // Soft background music for the whole level (General: same volume everywhere)
    b.Push(MakeDemoAudio(AudioSpatialMode::General, 0.22f), "Musica Ambiente (General)", {0.0f, -3.0f, 2.5f}, glm::quat(1, 0, 0, 0));

    // Closed room with a door on its west side; a speaker plays inside it
    const glm::vec3 room(8.0f, 0.0f, 0.0f);
    const glm::vec3 wallColor(0.70f, 0.62f, 0.52f);
    b.Box("Sala - Muro Este", room + glm::vec3(3.0f, 0.0f, 1.5f), {0.15f, 3.0f, 1.5f}, wallColor, MotionType::Static);
    b.Box("Sala - Muro Norte", room + glm::vec3(0.0f, 3.0f, 1.5f), {3.15f, 0.15f, 1.5f}, wallColor, MotionType::Static);
    b.Box("Sala - Muro Sur", room + glm::vec3(0.0f, -3.0f, 1.5f), {3.15f, 0.15f, 1.5f}, wallColor, MotionType::Static);
    b.Box("Sala - Muro Oeste A", room + glm::vec3(-3.0f, 1.9f, 1.5f), {0.15f, 1.1f, 1.5f}, wallColor, MotionType::Static);
    b.Box("Sala - Muro Oeste B", room + glm::vec3(-3.0f, -1.9f, 1.5f), {0.15f, 1.1f, 1.5f}, wallColor, MotionType::Static);
    b.Box("Sala - Dintel Puerta", room + glm::vec3(-3.0f, 0.0f, 2.6f), {0.15f, 0.8f, 0.4f}, wallColor, MotionType::Static);
    SceneObject spk = MakeDemoAudio(AudioSpatialMode::Localized, 0.95f);
    spk.audio.minDistanceMeters = 1.5f;
    spk.audio.maxDistanceMeters = 30.0f;
    spk.audio.occlusionDamping = 0.72f;
    b.Push(std::move(spk), "Altavoz (dentro de la sala)", room + glm::vec3(1.5f, 1.5f, 1.2f), glm::quat(1, 0, 0, 0));

    // Ramp + ball: the ball rolls down into the bell trigger (moving objects fire sound triggers)
    b.Box("Rampa de la Pelota", {-8.0f, 7.0f, 1.0f}, {2.6f, 1.0f, 0.1f}, {0.45f, 0.50f, 0.62f}, MotionType::Static,
          glm::angleAxis(glm::radians(20.0f), glm::vec3(0, 1, 0)));
    SceneObject ball;
    ball.shape = ShapeType::Sphere;
    ball.motion = MotionType::Dynamic;
    ball.physicsEnabled = true;
    ball.halfExtents = glm::vec3(0.35f);
    ball.color = ball.initialColor = glm::vec3(0.90f, 0.30f, 0.20f);
    ball.InferPegoTypeFromLegacy();
    SceneObject& bl = b.Push(std::move(ball), "Pelota (activa la campana)", {-10.0f, 7.0f, 2.4f}, glm::quat(1, 0, 0, 0));
    ApplyPegoPreset(bl, PegoPreset::RubberBall);

    b.Box("Tope de la Pelota", {-0.6f, 7.0f, 0.3f}, {0.2f, 1.6f, 0.3f}, {0.60f, 0.45f, 0.30f}, MotionType::Static);
    SceneObject& bellTrig = b.Trigger("Trigger Campana (pelota o personaje)", TriggerActionType::TriggerAudio,
                                      {-3.0f, 7.0f, 0.8f}, {1.2f, 1.4f, 0.8f});
    const uint32_t bellTrigId = bellTrig.id;
    SceneObject bell = MakeDemoAudio(AudioSpatialMode::Localized, 1.0f);
    bell.audio.loop = false;
    bell.audio.playOnTriggerOnly = true;
    bell.audio.playOncePerTrigger = false; // rings every time something enters
    bell.audio.linkedTriggerId = bellTrigId;
    bell.audio.minDistanceMeters = 2.0f;
    bell.audio.maxDistanceMeters = 35.0f;
    SceneObject& bellObj = b.Push(std::move(bell), "Campana (sonido del trigger)", {-3.0f, 7.0f, 1.2f}, glm::quat(1, 0, 0, 0));
    const uint32_t bellId = bellObj.id;
    for (auto& o : s.objects) {
        if (o.id == bellTrigId) o.trigger.targetAudioObjectId = bellId;
    }

    if (AddPlayableCharacter(s, b, {-2.0f, -2.0f, 0.0f}, 0.0f)) {
        AddCompanionNpc(s, b, {-4.0f, -2.0f, 0.0f});
    }
}

// ZEGO cloth created with CreateZegoClothSheet, then re-added through the builder so ids stay consistent.
SceneObject& AddZegoCloth(Scene& s, SceneBuilder& b, const std::string& name, const glm::vec3& center, float size,
                          int res, bool vertical, ZegoClothPreset preset, ZegoPinMode pin, const glm::vec3& color) {
    CreateZegoClothSheet(s, center, size, res, vertical);
    SceneObject o = std::move(s.objects.back());
    s.objects.pop_back();
    ApplyZegoPreset(o.zego, preset);
    o.zego.pinMode = pin;
    o.color = o.initialColor = color;
    return b.Push(std::move(o), name, center, glm::quat(1, 0, 0, 0));
}

void BuildZegoClothDemo(Scene& s) {
    s.name = "ZEGO 1 - Telas: Mantel, Cortina, Bandera y Lona";
    s.cameraTarget = glm::vec3(0.0f, 0.0f, 1.0f);
    s.cameraDistance = 9.5f;
    s.cameraYaw = -1.25f;
    s.cameraPitch = 0.38f;
    s.timeline.frameStart = 1.0f;
    s.timeline.frameEnd = 97.0f; // 4 s at 24 fps
    s.timeline.fps = 24.0f;
    s.timeline.currentFrame = 1.0f;
    s.zegoGlobal.windSpeed = 5.0f;
    s.zegoGlobal.windAngleDeg = 45.0f; // Towards +X/+Y: the flag streams away from its pole, the curtain swells
    SceneBuilder b(s);
    b.Box("Suelo", {0.0f, 0.0f, -0.1f}, {8.0f, 8.0f, 0.1f}, {0.46f, 0.47f, 0.44f}, MotionType::Static);
    AddSun(b);

    // 1. Tablecloth (cotton) falling on a table
    b.Box("Mesa", {0.0f, 0.0f, 0.38f}, {0.55f, 0.40f, 0.38f}, {0.45f, 0.30f, 0.18f}, MotionType::Static);
    AddZegoCloth(s, b, "Mantel (Algodon, libre)", {0.0f, 0.0f, 1.05f}, 1.7f, 40, false,
                 ZegoClothPreset::Cotton, ZegoPinMode::None, {0.88f, 0.88f, 0.82f});

    // 2. Curtain hanging from a rod, pushed by the wind
    const glm::quat alongX = glm::angleAxis(glm::radians(90.0f), glm::vec3(0, 1, 0));
    SceneObject rod;
    rod.shape = ShapeType::Cylinder;
    rod.motion = MotionType::Static;
    rod.physicsEnabled = true;
    rod.halfExtents = glm::vec3(0.035f, 0.035f, 1.0f);
    rod.color = rod.initialColor = glm::vec3(0.30f, 0.30f, 0.32f);
    rod.InferPegoTypeFromLegacy();
    b.Push(std::move(rod), "Barra de Cortina", {3.0f, 0.0f, 2.47f}, alongX);
    AddZegoCloth(s, b, "Cortina (fija arriba)", {3.0f, 0.0f, 1.6f}, 1.6f, 32, true,
                 ZegoClothPreset::Curtain, ZegoPinMode::TopEdge, {0.70f, 0.16f, 0.20f});

    // 3. Flag on a pole, pinned by its side edge
    SceneObject pole;
    pole.shape = ShapeType::Cylinder;
    pole.motion = MotionType::Static;
    pole.physicsEnabled = true;
    pole.halfExtents = glm::vec3(0.05f, 0.05f, 1.6f);
    pole.color = pole.initialColor = glm::vec3(0.75f, 0.75f, 0.78f);
    pole.InferPegoTypeFromLegacy();
    b.Push(std::move(pole), "Mastil", {-3.0f, 0.0f, 1.6f}, glm::quat(1, 0, 0, 0));
    AddZegoCloth(s, b, "Bandera (fija al mastil)", {-2.32f, 0.0f, 2.55f}, 1.2f, 28, true,
                 ZegoClothPreset::Flag, ZegoPinMode::SideEdge, {0.15f, 0.35f, 0.80f});

    // 4. Canvas sheet dropped on a ball that moves away (moving obstacle animated with keyframes)
    SceneObject ball;
    ball.shape = ShapeType::Sphere;
    ball.motion = MotionType::Static;
    ball.physicsEnabled = false;
    ball.pegoType = PegoPhysicsType::None;
    ball.halfExtents = glm::vec3(0.35f);
    ball.color = ball.initialColor = glm::vec3(0.90f, 0.62f, 0.15f);
    SceneObject& bl = b.Push(std::move(ball), "Pelota Animada", {-1.4f, -3.0f, 0.35f}, glm::quat(1, 0, 0, 0));
    AddKey(bl, AnimTargetProperty::Location, 0, 1.0f, -1.4f);
    AddKey(bl, AnimTargetProperty::Location, 0, 97.0f, 1.8f);
    AddKey(bl, AnimTargetProperty::Location, 1, 1.0f, -3.0f);
    AddKey(bl, AnimTargetProperty::Location, 1, 97.0f, -3.0f);
    AddKey(bl, AnimTargetProperty::Location, 2, 1.0f, 0.35f);
    AddKey(bl, AnimTargetProperty::Location, 2, 97.0f, 0.35f);
    AddZegoCloth(s, b, "Lona sobre la Pelota (Mezclilla)", {-1.4f, -3.0f, 1.2f}, 1.2f, 32, false,
                 ZegoClothPreset::Denim, ZegoPinMode::None, {0.25f, 0.38f, 0.62f});

    if (AddPlayableCharacter(s, b, {0.0f, 3.0f, 0.0f}, 0.0f)) {
        AddCompanionNpc(s, b, {-1.5f, 3.0f, 0.0f});
    }
}

// ZEGO Vivo: laundry on a clothesline and a strip curtain the character walks through (real time, no bake).
void BuildZegoLiveDemo(Scene& s) {
    s.name = "ZEGO 2 - Tendedero y Cortina de Tiras (en el juego)";
    s.cameraTarget = glm::vec3(0.0f, 0.3f, 1.1f);
    s.cameraDistance = 10.5f;
    s.cameraYaw = -1.15f;
    s.cameraPitch = 0.32f;
    s.zegoGlobal.windSpeed = 2.0f;
    s.zegoGlobal.windAngleDeg = 90.0f; // Gentle breeze towards +Y
    s.zegoGlobal.liveMaxActive = 12;
    SceneBuilder b(s);
    b.Box("Suelo", {0.0f, 0.0f, -0.1f}, {7.0f, 7.0f, 0.1f}, {0.47f, 0.50f, 0.42f}, MotionType::Static);
    AddSun(b);

    auto cylinder = [&](const std::string& name, const glm::vec3& pos, float radius, float halfLen, const glm::quat& rot,
                        const glm::vec3& color) {
        SceneObject o;
        o.shape = ShapeType::Cylinder;
        o.motion = MotionType::Static;
        o.physicsEnabled = true;
        o.halfExtents = glm::vec3(radius, radius, halfLen);
        o.color = o.initialColor = color;
        o.InferPegoTypeFromLegacy();
        b.Push(std::move(o), name, pos, rot);
    };

    // 1. Doorway with a strip curtain (y = -1.5): the character walks through the strips
    const glm::vec3 frameColor(0.55f, 0.40f, 0.26f);
    b.Box("Marco - Poste Izq.", {-0.85f, -1.5f, 1.2f}, {0.1f, 0.12f, 1.2f}, frameColor, MotionType::Static);
    b.Box("Marco - Poste Der.", {0.85f, -1.5f, 1.2f}, {0.1f, 0.12f, 1.2f}, frameColor, MotionType::Static);
    b.Box("Marco - Dintel", {0.0f, -1.5f, 2.48f}, {0.95f, 0.12f, 0.08f}, frameColor, MotionType::Static);
    const float stripLen = 2.2f, stripWidth = 0.3f;
    for (int i = 0; i < 5; ++i) {
        const float x = -0.6f + 0.3f * static_cast<float>(i);
        SceneObject& strip = AddZegoCloth(s, b, "Tira " + std::to_string(i + 1) + " (cortina de tiras)",
                                          {x, -1.5f, 2.38f - stripLen * 0.5f}, stripLen, 20, true,
                                          ZegoClothPreset::Leather, ZegoPinMode::TopEdge,
                                          (i % 2 == 0) ? glm::vec3(0.30f, 0.55f, 0.85f) : glm::vec3(0.85f, 0.88f, 0.92f));
        strip.scale = strip.localScale = glm::vec3(stripWidth / stripLen * 0.97f, 1.0f, 1.0f);
    }

    // 2. Clothesline (y = 2): two poles, a rope and four pieces of laundry hanging from it
    const glm::quat alongX = glm::angleAxis(glm::radians(90.0f), glm::vec3(0, 1, 0));
    cylinder("Poste Tendedero Izq.", {-3.2f, 2.0f, 1.1f}, 0.05f, 1.1f, glm::quat(1, 0, 0, 0), {0.62f, 0.62f, 0.66f});
    cylinder("Poste Tendedero Der.", {3.2f, 2.0f, 1.1f}, 0.05f, 1.1f, glm::quat(1, 0, 0, 0), {0.62f, 0.62f, 0.66f});
    cylinder("Cuerda del Tendedero", {0.0f, 2.0f, 2.1f}, 0.012f, 3.2f, alongX, {0.92f, 0.90f, 0.85f});
    struct Laundry {
        const char* name;
        float x, size;
        ZegoClothPreset preset;
        ZegoPinMode pin;
        glm::vec3 color;
    };
    const Laundry items[] = {
        {"Sabana (Algodon)", -2.0f, 1.4f, ZegoClothPreset::Cotton, ZegoPinMode::TopEdge, {0.92f, 0.92f, 0.88f}},
        {"Toalla (2 pinzas)", -0.55f, 0.8f, ZegoClothPreset::Curtain, ZegoPinMode::TopCorners, {0.85f, 0.35f, 0.30f}},
        {"Panuelo de Seda (2 pinzas)", 0.5f, 0.7f, ZegoClothPreset::Silk, ZegoPinMode::TopCorners, {0.60f, 0.30f, 0.75f}},
        {"Sabana Azul (Algodon)", 1.95f, 1.2f, ZegoClothPreset::Cotton, ZegoPinMode::TopEdge, {0.35f, 0.55f, 0.85f}},
    };
    for (const auto& it : items) {
        AddZegoCloth(s, b, it.name, {it.x, 2.0f, 2.08f - it.size * 0.5f}, it.size, 26, true, it.preset, it.pin, it.color);
    }

    if (AddPlayableCharacter(s, b, {0.0f, -4.2f, 0.0f}, -1.5707963f)) { // Camera behind, looking at the doorway (+Y)
        AddCompanionNpc(s, b, {-1.3f, -4.4f, 0.0f});
    }
}

constexpr const char* kZegoTitles[kZegoDemoCount] = {
    "ZEGO 1 - Telas: Mantel, Cortina, Bandera y Lona",
    "ZEGO 2 - Tendedero y Cortina de Tiras (en el juego)",
};
constexpr const char* kZegoDescriptions[kZegoDemoCount] = {
    "Un mantel de algodon cae sobre una mesa; una cortina fija a su barra y una bandera fija a su mastil "
    "ondean con el viento; una lona de mezclilla cae sobre una pelota animada que la arrastra. Horneado con ZOZO: "
    "pulsa Play en la linea de tiempo o P.",
    "Telas en tiempo real (ZEGO Vivo): pulsa P y camina a traves de la cortina de tiras y de la ropa tendida; "
    "el personaje y el companero apartan las telas, que despues vuelven a su sitio y se mueven con la brisa.",
};
constexpr const char* kZegoFiles[kZegoDemoCount] = {
    "zego_1_telas.oge",
    "zego_2_tendedero_vivo.oge",
};

constexpr const char* kSoundTitles[kSoundDemoCount] = {
    "SONIDO 1 - Muros, Ambiente y Triggers",
};
constexpr const char* kSoundDescriptions[kSoundDemoCount] = {
    "Musica ambiente suave; un altavoz dentro de una sala que se oye apagado tras los muros y claro al entrar "
    "por la puerta; una pelota rueda por una rampa y hace sonar la campana del trigger (tambien al pisarlo).",
};
constexpr const char* kSoundFiles[kSoundDemoCount] = {
    "sonido_1_muros_triggers.oge",
};

constexpr const char* kEnvTitles[kEnvironmentDemoCount] = {
    "ENTORNO 1 - Lluvia y Pasto",
};
constexpr const char* kEnvDescriptions[kEnvironmentDemoCount] = {
    "Terreno con colinas y pasto pintado bajo la lluvia: el pasto se aparta al pasar el personaje, el companero "
    "y las pelotas; una caja animada lo cruza; rocas sin pasto atravesandolas y un refugio donde no llueve.",
};
constexpr const char* kEnvFiles[kEnvironmentDemoCount] = {
    "entorno_1_lluvia_pasto.oge",
};

constexpr const char* kCharTitles[kCharacterDemoCount] = {
    "PERSONAJE 1 - Parkour y Companero",
};
constexpr const char* kCharDescriptions[kCharacterDemoCount] = {
    "Cornisas de 0.3/0.6/0.9/1.6 m, saltos entre plataformas, escalera, rampas suave y empinada, piscina y muro "
    "con mano IK, tunel bajo para ir agachado (Ctrl). El companero (camisa naranja) te sigue, nada contigo y salta a las cornisas a las que subes.",
};
constexpr const char* kCharFiles[kCharacterDemoCount] = {
    "personaje_1_parkour.oge",
};

} // namespace

const char* CharacterDemoTitle(int i) { return (i >= 0 && i < kCharacterDemoCount) ? kCharTitles[i] : ""; }
const char* CharacterDemoDescription(int i) { return (i >= 0 && i < kCharacterDemoCount) ? kCharDescriptions[i] : ""; }
const char* CharacterDemoFileName(int i) { return (i >= 0 && i < kCharacterDemoCount) ? kCharFiles[i] : ""; }

bool CreateCharacterDemoScene(int demoIndex, Scene& outScene, std::string* outError) {
    outScene = Scene{};
    switch (demoIndex) {
    case 0:
        BuildCharacterParkour(outScene);
        return true;
    default:
        if (outError) *outError = "Indice de demo de Personaje invalido";
        return false;
    }
}

const char* EnvironmentDemoTitle(int i) { return (i >= 0 && i < kEnvironmentDemoCount) ? kEnvTitles[i] : ""; }
const char* EnvironmentDemoDescription(int i) { return (i >= 0 && i < kEnvironmentDemoCount) ? kEnvDescriptions[i] : ""; }
const char* EnvironmentDemoFileName(int i) { return (i >= 0 && i < kEnvironmentDemoCount) ? kEnvFiles[i] : ""; }

const char* SoundDemoTitle(int i) { return (i >= 0 && i < kSoundDemoCount) ? kSoundTitles[i] : ""; }
const char* SoundDemoDescription(int i) { return (i >= 0 && i < kSoundDemoCount) ? kSoundDescriptions[i] : ""; }
const char* SoundDemoFileName(int i) { return (i >= 0 && i < kSoundDemoCount) ? kSoundFiles[i] : ""; }

bool CreateSoundDemoScene(int demoIndex, Scene& outScene, std::string* outError) {
    outScene = Scene{};
    switch (demoIndex) {
    case 0:
        BuildSoundDemo(outScene);
        return true;
    default:
        if (outError) *outError = "Indice de demo de Sonido invalido";
        return false;
    }
}

const char* ZegoDemoTitle(int i) { return (i >= 0 && i < kZegoDemoCount) ? kZegoTitles[i] : ""; }
const char* ZegoDemoDescription(int i) { return (i >= 0 && i < kZegoDemoCount) ? kZegoDescriptions[i] : ""; }
const char* ZegoDemoFileName(int i) { return (i >= 0 && i < kZegoDemoCount) ? kZegoFiles[i] : ""; }

bool ZegoDemoNeedsBake(int demoIndex) { return demoIndex == 0; }

bool CreateZegoDemoScene(int demoIndex, Scene& outScene, std::string* outError) {
    outScene = Scene{};
    switch (demoIndex) {
    case 0:
        BuildZegoClothDemo(outScene);
        return true;
    case 1:
        BuildZegoLiveDemo(outScene);
        return true;
    default:
        if (outError) *outError = "Indice de demo ZEGO invalido";
        return false;
    }
}

bool CreateEnvironmentDemoScene(int demoIndex, Scene& outScene, std::string* outError) {
    outScene = Scene{};
    switch (demoIndex) {
    case 0:
        BuildRainAndGrass(outScene);
        return true;
    default:
        if (outError) *outError = "Indice de demo de Entorno invalido";
        return false;
    }
}

const char* PegoDemoTitle(int i) { return (i >= 0 && i < kPegoDemoCount) ? kTitles[i] : ""; }
const char* PegoDemoDescription(int i) { return (i >= 0 && i < kPegoDemoCount) ? kDescriptions[i] : ""; }
const char* PegoDemoFileName(int i) { return (i >= 0 && i < kPegoDemoCount) ? kFiles[i] : ""; }

bool CreateCityDemoScene(Scene& s, std::string* outError) {
    s = Scene{};
    s.name = "Ciudad Procedural";
    s.cameraTarget = glm::vec3(0.0f, 0.0f, 1.4f);
    s.cameraDistance = 14.0f;
    s.cameraYaw = -1.9f;
    s.cameraPitch = 0.2f;
    s.city.enabled = true;
    s.city.hourAuto = true;
    s.terrain.weatherAuto = true;
    s.terrain.viewDistance = 1000.0f;
    s.ogreSettings.interlaceScanlines = 0.12f;
    s.ogreSettings.motionBlurAmount = 0.1f;
    s.ogreSettings.shadowDistanceMeters = 70.0f;
    s.ogreSettings.ambientSkyColor = glm::vec3(0.42f, 0.45f, 0.52f);
    s.ogreSettings.ambientGroundColor = glm::vec3(0.27f, 0.25f, 0.23f);
    SceneBuilder b(s);
    AddSun(b);
    SceneObject& sun = s.objects.back();
    sun.light.intensity = 5.0f;
    sun.light.color = glm::vec3(1.0f, 0.93f, 0.80f);
    sun.localEulerXYZ = glm::radians(glm::vec3(40.0f, 26.0f, 0.0f));
    sun.rotation = glm::quat(sun.localEulerXYZ);
    for (int i = 0; i < 3; ++i) {
        b.Box("Caja " + std::to_string(i + 1), {6.0f, 2.0f, 0.5f + 1.01f * static_cast<float>(i)}, glm::vec3(0.48f), {0.56f, 0.40f, 0.25f}, MotionType::Dynamic);
    }
    if (!AddPlayableCharacter(s, b, {0.0f, 0.0f, 0.0f}, 3.1416f)) {
        if (outError) *outError = "Falta character_and_animations/ChICO.fbx";
        return false;
    }
    return true;
}

bool CreateExtrasDemoScene(Scene& s, std::string* outError) {
    s = Scene{};
    s.name = "Extras Animados";
    s.cameraTarget = glm::vec3(0.0f, 0.0f, 1.1f);
    s.cameraDistance = 6.0f;
    s.cameraYaw = -1.9f;
    s.cameraPitch = 0.2f;
    s.ogreSettings.interlaceScanlines = 0.12f;
    s.ogreSettings.motionBlurAmount = 0.1f;
    s.ogreSettings.ambientSkyColor = glm::vec3(0.34f, 0.37f, 0.46f);
    s.ogreSettings.ambientGroundColor = glm::vec3(0.20f, 0.19f, 0.21f);
    SceneBuilder b(s);
    b.Box("Suelo", {0, 0, -0.25f}, {24.0f, 24.0f, 0.25f}, {0.40f, 0.41f, 0.44f}, MotionType::Static);
    AddSun(b);
    for (int i = 0; i < 3; ++i) b.Box("Escalón " + std::to_string(i + 1), {-6.0f, -6.0f - 0.5f * static_cast<float>(i), 0.10f + 0.10f * static_cast<float>(i)}, {1.6f, 0.25f, 0.10f + 0.10f * static_cast<float>(i)}, {0.48f, 0.49f, 0.53f}, MotionType::Static);
    for (int i = 0; i < 6; ++i) {
        const float x = -1.1f + 1.1f * static_cast<float>(i % 3), z = 0.31f + 0.61f * static_cast<float>(i / 3);
        b.Box("Caja " + std::to_string(i + 1), {x, -6.0f, z}, glm::vec3(0.3f), {0.56f, 0.42f, 0.28f}, MotionType::Dynamic);
    }
    if (!AddPlayableCharacter(s, b, {0.0f, 0.0f, 0.0f}, 1.5708f)) {
        if (outError) *outError = "Falta character_and_animations/ChICO.fbx";
        return false;
    }
    const CharacterAsset& ch = s.characterAssets.back();
    for (const auto& c : ch.animations) s.animExtras.push_back({ch.id, c.id, c.name, MakeExtraSettings(0, 2, AnalyzeExtraClip(ch, c), c.name, 1)});
    return true;
}

bool CreateTerrainDemoScene(Scene& s, std::string* outError) {
    s = Scene{};
    s.name = "Terreno Procedural";
    s.cameraTarget = glm::vec3(0.0f, 0.0f, 1.2f);
    s.cameraDistance = 14.0f;
    s.cameraYaw = -1.9f;
    s.cameraPitch = 0.22f;
    s.terrain.enabled = true;
    s.terrain.weatherAuto = true;
    s.terrain.seasonAuto = true;
    s.ogreSettings.interlaceScanlines = 0.12f;
    s.ogreSettings.motionBlurAmount = 0.1f;
    s.ogreSettings.shadowDistanceMeters = 55.0f;
    s.ogreSettings.ambientSkyColor = glm::vec3(0.40f, 0.43f, 0.50f);
    s.ogreSettings.ambientGroundColor = glm::vec3(0.24f, 0.23f, 0.20f);
    SceneBuilder b(s);
    AddSun(b);
    SceneObject& sun = s.objects.back();
    sun.light.intensity = 5.2f;
    sun.light.color = glm::vec3(1.0f, 0.93f, 0.78f);
    sun.localEulerXYZ = glm::radians(glm::vec3(42.0f, 24.0f, 0.0f));
    sun.rotation = glm::quat(sun.localEulerXYZ);
    for (int i = 0; i < 3; ++i) {
        b.Box("Caja " + std::to_string(i + 1), {6.0f, 2.0f, 0.5f + 1.01f * static_cast<float>(i)}, glm::vec3(0.48f), {0.56f, 0.40f, 0.25f}, MotionType::Dynamic);
    }
    // One of each physics system standing on the generated ground
    const uint32_t wallId = b.Box("Muro Rompible", {7.0f, -5.0f, 0.95f}, {1.6f, 0.25f, 1.0f}, {0.62f, 0.56f, 0.48f}, MotionType::Static).id;
    ConvertObjectHierarchyToBogeDestructible(s, wallId, BogeComplexityLevel::Balanced);
    if (SceneObject* w = s.FindById(wallId)) {
        w->boge.impactThreshold = 2.5f;
        w->boge.destroyActions.push_back({CharacterAnimRole::AttackPrimary, 0, FormatCharacterActionLabel(CharacterAnimRole::AttackPrimary)});
    }
    const glm::vec3 stone(0.50f, 0.48f, 0.43f);
    b.Box("Pileta N", {-7.0f, -3.4f, 0.25f}, {2.4f, 0.2f, 0.35f}, stone, MotionType::Static);
    b.Box("Pileta S", {-7.0f, -7.6f, 0.25f}, {2.4f, 0.2f, 0.35f}, stone, MotionType::Static);
    b.Box("Pileta O", {-9.2f, -5.5f, 0.25f}, {0.2f, 1.9f, 0.35f}, stone, MotionType::Static);
    b.Box("Pileta E", {-4.8f, -5.5f, 0.25f}, {0.2f, 1.9f, 0.35f}, stone, MotionType::Static);
    b.Box("Pileta Fondo", {-7.0f, -5.5f, 0.0f}, {2.2f, 2.1f, 0.05f}, stone, MotionType::Static);
    AddFluid(b, "Agua FEGO (Contenedor)", FegoFluidRole::Container, {-7.0f, -5.5f, 0.4f}, {2.0f, 1.9f, 0.5f});
    AddFluid(b, "Agua Inicial", FegoFluidRole::Initial, {-7.0f, -5.5f, 0.12f}, {2.0f, 1.9f, 0.22f});
    s.zegoGlobal.windSpeed = 2.0f;
    b.Box("Barra de la Tela", {-6.0f, 5.0f, 2.15f}, {0.9f, 0.04f, 0.04f}, {0.36f, 0.26f, 0.17f}, MotionType::Static);
    b.Box("Poste Izq.", {-6.9f, 5.0f, 1.05f}, {0.06f, 0.06f, 1.15f}, {0.36f, 0.26f, 0.17f}, MotionType::Static);
    b.Box("Poste Der.", {-5.1f, 5.0f, 1.05f}, {0.06f, 0.06f, 1.15f}, {0.36f, 0.26f, 0.17f}, MotionType::Static);
    AddZegoCloth(s, b, "Estandarte", {-6.0f, 5.0f, 1.35f}, 1.5f, 24, true, ZegoClothPreset::Cotton, ZegoPinMode::TopEdge, {0.55f, 0.18f, 0.16f});
    AddZegoCloth(s, b, "Manta (cae al suelo)", {-3.0f, 7.0f, 1.0f}, 1.6f, 24, false, ZegoClothPreset::Cotton, ZegoPinMode::None, {0.70f, 0.62f, 0.42f});
    if (!AddPlayableCharacter(s, b, {0.0f, 0.0f, 0.0f}, 3.1416f)) {
        if (outError) *outError = "Falta character_and_animations/ChICO.fbx";
        return false;
    }
    return true;
}

bool CreateCinematicDemoScene(Scene& s, std::string* outError) {
    s = Scene{};
    s.name = "Cinematica 1 - La Llegada";
    s.cameraTarget = glm::vec3(0.0f, 1.0f, 1.0f);
    s.cameraDistance = 19.0f;
    s.cameraYaw = -1.5708f;
    s.cameraPitch = 0.42f;
    s.timeline.frameStart = 1;
    s.timeline.frameEnd = 72;
    SceneBuilder b(s);
    const glm::vec3 stone(0.46f, 0.43f, 0.40f), brick(0.58f, 0.34f, 0.26f), wood(0.50f, 0.33f, 0.18f);
    b.Box("Suelo", {0, 0, -0.25f}, {16.0f, 14.0f, 0.25f}, {0.34f, 0.40f, 0.33f}, MotionType::Static);
    AddSun(b);
    SceneObject& sun = s.objects.back(); // From behind the opening view
    sun.light.intensity = 5.0f;
    sun.localEulerXYZ = glm::radians(glm::vec3(45.0f, 25.0f, 0.0f));
    b.Box("Pared de Inicio", {-8.0f, -1.0f, 1.5f}, {0.2f, 2.5f, 1.5f}, brick, MotionType::Static);
    b.Box("Muro a Rodear", {-4.2f, -2.0f, 0.9f}, {0.2f, 2.0f, 0.9f}, stone, MotionType::Static);
    for (int i = 0; i < 4; ++i) {
        const float h = 0.16f * static_cast<float>(i + 1) * 0.5f;
        b.Box("Escalon " + std::to_string(i + 1), {-0.8f + 0.4f * static_cast<float>(i), -1.0f, h}, {0.2f, 1.8f, h}, stone, MotionType::Static);
    }
    b.Box("Plataforma", {4.6f, -1.0f, 0.32f}, {4.0f, 5.5f, 0.32f}, stone, MotionType::Static);
    b.Box("Muro Porton Izquierdo", {2.2f, 3.6f, 2.0f}, {1.6f, 0.2f, 1.4f}, brick, MotionType::Static);
    b.Box("Muro Porton Derecho", {7.0f, 3.6f, 2.0f}, {1.6f, 0.2f, 1.4f}, brick, MotionType::Static);
    SceneObject& gate = b.Box("Porton", {4.6f, 3.6f, 1.9f}, {0.8f, 0.12f, 1.26f}, wood, MotionType::Kinematic);
    const uint32_t gateId = gate.id;
    AddKey(gate, AnimTargetProperty::Location, 2, 1.0f, 1.9f);
    AddKey(gate, AnimTargetProperty::Location, 2, 48.0f, 4.3f);
    // The cinematic leaves the gate open; with F the player closes it and opens it again
    SceneObject& gateTrigger = b.Trigger("Interactuar Porton (F)", TriggerActionType::InteractCharacter, {4.6f, 3.6f, 1.7f}, {1.2f, 1.6f, 1.1f});
    gateTrigger.trigger.targetObjectId = gateId;
    gateTrigger.trigger.interactPlayMode = TriggerInteractPlayMode::PlayAndReverse;

    // Built-in tones: one carries on with the game after the opening, the other is heard once when the gate opens
    const uint32_t musicId = b.Push(MakeDemoAudio(AudioSpatialMode::General, 0.4f), "Musica del Juego", {-8.0f, 3.0f, 2.5f}, glm::quat(1, 0, 0, 0)).id;
    const uint32_t alarmId = b.Push(MakeDemoAudio(AudioSpatialMode::Localized, 0.95f), "Aviso del Porton", {4.6f, 3.2f, 3.6f}, glm::quat(1, 0, 0, 0)).id;

    SceneObject& box = b.Trigger("Box de Cinematica 2", TriggerActionType::PlayCinematic, {4.6f, 1.6f, 1.7f}, {1.6f, 0.8f, 1.1f});
    box.trigger.cinematicNumber = 2;

    if (!AddPlayableCharacter(s, b, {-7.4f, -1.0f, 0.0f}, 3.1416f)) {
        if (outError) *outError = "Falta character_and_animations/ChICO.fbx";
        return false;
    }
    const CharacterAsset& ch = s.characterAssets.back();
    auto lookAt = [](float frame, const glm::vec3& from, const glm::vec3& to) {
        const glm::vec3 d = from - to;
        const float dist = glm::length(d);
        return CinematicCameraKey{frame, from, std::atan2(d.y, d.x), std::asin(d.z / dist), dist};
    };

    auto set = std::make_shared<CinematicClipSet>();
    for (const auto& bone : ch.bones) {
        set->boneNames.push_back(bone.name);
        set->boneParents.push_back(bone.parentIndex);
    }
    for (const auto& clip : ch.animations) {
        std::string name;
        if (clip.role == CharacterAnimRole::Idle && set->clips.empty()) name = "1_Esperar";
        else if (clip.role == CharacterAnimRole::Walk) name = "Walking";
        if (name.empty()) continue;
        set->clips.push_back(clip);
        set->clips.back().name = name;
        if (name == "1_Esperar") {
            set->clips.push_back(clip);
            set->clips.back().name = "2_Observar";
        }
    }

    // 1: opening. Waits by the wall, goes around the low wall, up the steps and stops on the platform
    Cinematic intro;
    intro.number = 1;
    intro.mode = CinematicMode::SemiAuto;
    intro.clipSet = set;
    const auto idle = std::find_if(set->clips.begin(), set->clips.end(), [](const CharacterAnimClip& c) { return c.name == "1_Esperar"; });
    if (idle == set->clips.end()) {
        if (outError) *outError = "El personaje no tiene animacion de reposo";
        return false;
    }
    const int32_t idleClip = static_cast<int32_t>(idle - set->clips.begin());
    const glm::vec3 stops[] = {{-7.2f, -1.0f, 0.0f}, {3.2f, -1.0f, 0.64f}};
    const float yaws[] = {1.5708f, 3.1416f};
    for (int i = 0; i < 2; ++i) {
        CinematicAction a;
        a.clip = idleClip + i; // 1_Esperar, 2_Observar
        a.position = stops[i];
        a.yaw = yaws[i];
        a.durationFrames = 48.0f;
        intro.actions.push_back(a);
    }
    CinematicNavMap nav;
    PlanCinematic(intro, s, ch, nav);
    const float end = intro.lengthFrames;
    intro.cameraKeys.push_back(lookAt(1.0f, {-4.8f, -5.0f, 1.6f}, {-7.2f, -1.0f, 1.2f}));
    intro.cameraKeys.push_back(lookAt(intro.actions[0].durationFrames, {-4.0f, -6.0f, 2.2f}, {-6.6f, -0.8f, 1.1f}));
    intro.cameraKeys.push_back(lookAt(glm::mix(48.0f, end, 0.55f), {-1.5f, -8.0f, 3.2f}, {-1.5f, -0.5f, 1.0f}));
    intro.cameraKeys.push_back(lookAt(end, {3.5f, -6.2f, 2.4f}, {3.4f, -1.0f, 1.6f}));

    intro.sounds.push_back({musicId, "Musica del Juego", 24.0f, CinematicSoundMode::InGame});

    // 2: played by the box. The camera shows the gate while it opens
    Cinematic open;
    open.number = 2;
    open.mode = CinematicMode::Manual;
    open.lengthFrames = 96.0f;
    open.cameraKeys.push_back(lookAt(1.0f, {7.6f, -2.4f, 2.4f}, {4.6f, 3.4f, 1.8f}));
    open.cameraKeys.push_back(lookAt(50.0f, {2.2f, -2.0f, 3.0f}, {4.6f, 3.4f, 2.2f}));
    open.cameraKeys.push_back(lookAt(56.0f, {6.6f, 0.6f, 1.3f}, {4.6f, 3.6f, 2.4f})); // Static camera from below
    open.cameraKeys.back().still = open.cameraKeys.back().cut = true;
    open.sounds.push_back({alarmId, "Aviso del Porton", 19.0f, CinematicSoundMode::Once});
    open.meshAnims.push_back({gateId, "Porton", 18.0f, true}); // Starts a moment after the camera arrives and stays open

    s.cinematics = {intro, open};
    s.startCinematicNumber = 1;
    return true;
}

bool CreatePegoDemoScene(int demoIndex, Scene& outScene, std::string* outError) {
    outScene = Scene{};
    switch (demoIndex) {
    case 0:
        BuildTriggerPark(outScene);
        return true;
    case 1:
        BuildDestructionPrebake(outScene);
        return true;
    case 2:
        BuildMechanisms(outScene);
        return true;
    case 3:
        BuildFluids(outScene);
        return true;
    default:
        if (outError) *outError = "Indice de demo PEGO invalido";
        return false;
    }
}

} // namespace oge
