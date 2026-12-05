#pragma once

#include "character/als_animator.hpp"
#include "character/character_data.hpp"
#include "cinematics/cinematic_data.hpp"
#include "extras/extra_settings.hpp"
#include "procgen/city_settings.hpp"
#include "procgen/terrain_settings.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <string>
#include <vector>

namespace oge {

enum class ShapeType : uint8_t {
    Box = 0,      // halfExtents = (hx, hy, hz) in meters
    Sphere = 1,   // halfExtents.x = radius in meters
    Capsule = 2,  // halfExtents.x = radius, halfExtents.z = halfHeight (aligned along Z)
    Cylinder = 3, // halfExtents.x = radius, halfExtents.z = halfHeight (aligned along Z)
    Mesh = 4,     // Arbitrary triangulated 3D mesh (from .blend / .oge v2)
    Curve = 5,    // Evaluated 3D curve polyline / segments (from .blend / .oge v2)
    Empty = 6,    // Non-renderable transform/constraint target (Blender Empty)
    Light = 7,    // 3D Light object (Point, Sun, Spot, Area)
    Trigger = 8,  // JoltPhysics Sensor / Trigger Volume box
    Audio = 9,    // 3D Audio Source (General or Localized with occlusion/distance)
    Character = 10, // Rigged Skinned Playable Character (FBX / Mixamo + ALS + CharacterVirtual)
    Fluid = 11,     // FEGO Real-Time PS2 Fluid Domain / Inflow / Outflow / Initial / Effector
    GodRay = 12,    // OGRE Volumetric PS2 GodRay Box volume
    Npc = 13        // Companion / Autonomous NPC with Mixamo Rig, Physics, Follow AI & IK
};

enum class LightType : uint8_t {
    Point = 0,
    Sun = 1,
    Spot = 2,
    Area = 3
};

struct LightData {
    LightType type = LightType::Point;
    glm::vec3 color{1.0f, 0.96f, 0.90f};
    float intensity = 12.0f;      // Power / Brightness
    float rangeMeters = 18.0f;    // Effective falloff radius in meters
    float spotAngleDeg = 45.0f;   // Outer cone angle for Spot
    float spotBlend = 0.25f;      // Softness of spotlight edge
    float areaSize = 1.5f;        // Size in meters for Area light
    bool castShadows = true;
};

enum class MotionType : uint8_t {
    Static = 0,
    Dynamic = 1,
    Kinematic = 2
};

enum class KinematicBehavior : uint8_t {
    None = 0,
    SpinZ = 1,
    OscillateX = 2,
    OscillateY = 3,
    OscillateZ = 4
};

enum class KeyframeInterpolation : uint8_t {
    Constant = 0,
    Linear = 1,
    Bezier = 2
};

enum class AnimTargetProperty : uint8_t {
    Location = 0,
    RotationEuler = 1,
    RotationQuaternion = 2,
    Scale = 3,
    Color = 4,
    PathEvalTime = 5,
    LightIntensity = 6
};

struct Keyframe {
    float frame = 0.0f;
    float value = 0.0f;
    KeyframeInterpolation interpolation = KeyframeInterpolation::Linear;
    glm::vec2 handleLeft{0.0f, 0.0f};
    glm::vec2 handleRight{0.0f, 0.0f};
};

struct AnimationChannel {
    AnimTargetProperty property = AnimTargetProperty::Location;
    int arrayIndex = 0; // 0=X/W, 1=Y/X, 2=Z/Y, etc.
    std::vector<Keyframe> keyframes;
};

struct DriverChannel {
    AnimTargetProperty property = AnimTargetProperty::Location;
    int arrayIndex = 0;
    std::string expression; // e.g. "#frame/10"
};

enum class ConstraintType : uint8_t {
    CopyLocation = 0,
    CopyRotation = 1,
    CopyScale = 2,
    CopyTransforms = 3,
    TrackTo = 4,
    DampedTrack = 5,
    LimitLocation = 6,
    LimitRotation = 7,
    FollowPath = 8,
    ChildOf = 9
};

enum class AxisDirection : uint8_t {
    PosX = 0,
    PosY = 1,
    PosZ = 2,
    NegX = 3,
    NegY = 4,
    NegZ = 5
};

struct ObjectConstraint {
    ConstraintType type = ConstraintType::CopyLocation;
    uint32_t targetId = 0;
    float influence = 1.0f;

    bool useAxis[3] = {true, true, true};
    bool invertAxis[3] = {false, false, false};
    bool useOffset = false;

    AxisDirection trackAxis = AxisDirection::PosY;
    AxisDirection upAxis = AxisDirection::PosZ;

    // Limit Location / Rotation bounds
    bool useMin[3] = {false, false, false};
    bool useMax[3] = {false, false, false};
    glm::vec3 minVal{0.0f};
    glm::vec3 maxVal{0.0f};

    // Follow Path
    float pathOffsetFactor = 0.0f; // [0..1] when useFixedLocation is true
    float pathOffsetFrames = 0.0f; // Frame offset when useFixedLocation is false
    bool useFixedLocation = false;
    bool followCurveOrientation = false;

    // ChildOf inverse matrix
    glm::mat4 childOfInverse{1.0f};
};

struct MeshVertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
};

struct MeshAsset {
    uint32_t id = 0;
    std::vector<MeshVertex> vertices;      // Triangles for ShapeType::Mesh
    std::vector<glm::vec2> uvs;            // Optional per-vertex UVs (same count as vertices; empty = triplanar mapping)
    std::vector<glm::vec3> curveSegments;  // Line segment pairs (v0, v1, ...) for ShapeType::Curve
    std::vector<glm::vec3> curvePath;      // Ordered path points for FollowPath constraint
    bool curveClosed = false;
    bool cubeProjectedUvs = false;         // UVs made in OGE (U key): redone after a .blend sync instead of lost
    glm::vec3 boundsMin{-0.5f};
    glm::vec3 boundsMax{0.5f};
};

struct InstanceFrame {
    float frame = 1.0f;
    uint32_t prototypeAssetId = 0;
    std::vector<glm::mat4> transforms;
};

struct MeshFrame {
    float frame = 1.0f;
    uint32_t meshAssetId = 0;
};

struct PhysicsMaterial {
    float massKg = 10.0f;
    float friction = 0.5f;
    float restitution = 0.2f;
    float linearDamping = 0.04f;
    float angularDamping = 0.04f;
    float gravityFactor = 1.0f;
    float waterBuoyancyScale = 1.0f;
};

enum class PegoPhysicsType : uint8_t {
    None = 0,            // Sin Fisicas (default)
    Static = 1,          // Cuerpo Rigido Estatico
    Dynamic = 2,         // Cuerpo Rigido Dinamico
    Kinematic = 3,       // Cuerpo Rigido Cinematico
    SoftBody = 4,        // Cuerpo Blando (Jolt XPBD Soft Body)
    ConstraintMotor = 5, // Cuerpo Articulado + Motor (Jolt Constraint + MotorSettings)
    WaterVolume = 6      // Volumen de Agua (Jolt ApplyBuoyancyImpulse)
};

enum class PegoPreset : uint8_t {
    Custom = 0,
    Wood = 1,
    HeavyMetal = 2,
    RubberBall = 3,
    Ice = 4,
    Concrete = 5,
    MovingPlatform = 6,
    Cloth = 7,
    Gelatin = 8,
    Inflatable = 9,
    Cushion = 10,
    HingeDoor = 11,
    MotorFan = 12,
    SliderPiston = 13,
    Pendulum = 14,
    FixedWeld = 15,
    FloatingWood = 16,
    CalmWater = 17
};

struct WaterBuoyancyData {
    float buoyancy = 1.35f;      // >1.0 objects float, <1.0 sink slowly
    float linearDrag = 0.85f;    // Water translational resistance
    float angularDrag = 0.55f;   // Water rotational damping
    glm::vec3 fluidVelocity{0.0f, 0.0f, 0.0f}; // Water current m/s
};

enum class PegoCollisionShape : uint8_t {
    Auto = 0,           // Automatico (Mas Preciso segun objeto/movimiento)
    Box = 1,            // JPH::BoxShape
    Sphere = 2,         // JPH::SphereShape
    Capsule = 3,        // JPH::CapsuleShape
    Cylinder = 4,       // JPH::CylinderShape
    TaperedCapsule = 5, // JPH::TaperedCapsuleShape
    ConvexHull = 6,     // JPH::ConvexHullShape
    Mesh = 7            // JPH::MeshShape (triangulos exactos)
};

struct SoftBodyData {
    float pressure = 0.0f;        // Internal pressure (0 = cloth/sponge, >0 = inflatable)
    float stiffness = 0.0005f;    // Edge compliance (lower = stiffer)
    float damping = 0.10f;        // Internal damping
    float friction = 0.55f;       // Surface friction
    float vertexRadius = 0.025f;  // Collision sphere radius per vertex
    int numIterations = 6;        // XPBD solver iterations
    bool fixTopEdge = false;      // Pin highest vertices (banners/curtains)
};

enum class PhysicsJointType : uint8_t {
    Fixed = 0,
    Point = 1,
    Hinge = 2,
    Slider = 3,
    Distance = 4,
    Cone = 5
};

enum class JointMotorMode : uint8_t {
    Off = 0,
    Velocity = 1,
    Position = 2
};

struct PhysicsJointData {
    PhysicsJointType type = PhysicsJointType::Hinge;
    uint32_t connectedObjectId = 0; // 0 = Fixed world anchor
    int axisIndex = 2;              // 0=X, 1=Y, 2=Z
    glm::vec3 anchorOffset{0.0f, 0.0f, 0.0f};
    bool useLimits = false;
    float limitMin = -1.5708f;      // rad or meters (for Slider)
    float limitMax = 1.5708f;
    JointMotorMode motorMode = JointMotorMode::Off;
    float motorTarget = 2.5f;       // rad/s or m/s or target angle/pos
    float motorMaxForce = 120.0f;   // Max torque / force in Jolt MotorSettings
};

enum class TriggerActionType : uint8_t {
    DetectOnly = 0,
    ImpulseUp = 1,
    ZeroGravityZone = 2,
    TeleportToStart = 3,
    TriggerAudio = 4,
    WaterSwimVolume = 5,   // Box de Nado (surface swimming for CharacterVirtual)
    WallTouchIK = 6,       // Procedural wall-hand reach trigger
    InteractCharacter = 7, // Interactable event/animation trigger (F key)
    AnimationTrigger = 8,  // Automatic animation initiator on player entry (no F key needed)
    PlayCinematic = 9      // Plays a cinematic when the player enters
};

/// How a TriggerAudio volume is fired
enum class TriggerAudioActivation : uint8_t {
    OnEnter = 0,       // Character / moving object enters the volume
    OnInteract = 1,    // Player presses F inside the volume
    EnterOrInteract = 2
};

enum class TriggerInteractPlayMode : uint8_t {
    PlayOnce = 0,       // "Reproducir": plays assigned animation once forward
    PlayAndReverse = 1  // "Reproducir y Reversa": plays forward, waits 1s after exit, reverses back to start
};

enum class TriggerAnimState : uint8_t {
    IdleUncontrolled = 0,
    PausedAtStart = 1,
    PlayingForward = 2,
    HeldAtEnd = 3,
    WaitingReverse = 4,
    PlayingReverse = 5
};

struct ObjectTriggerAnimRuntime {
    TriggerAnimState state = TriggerAnimState::IdleUncontrolled;
    uint32_t controllerTriggerId = 0;
    float currentAnimFrame = 1.0f;
    float animStartFrame = 1.0f;
    float animEndFrame = 1.0f;
    float kinematicElapsed = 0.0f;
    float reverseWaitTimer = 0.0f;
    bool reverseWhenExited = false;
    bool videoTriggeredControlled = false;
    bool videoPlayheadActive = false;
    bool autoTriggerZone = false;
    bool autoLoop = false;
    bool heldByCinematic = false; // A cinematic left it at its end: it stays there until a trigger uses it
    bool heldZoneLeft = false;    // An automatic zone must be entered again, not just be occupied
};

struct TriggerData {
    TriggerActionType action = TriggerActionType::DetectOnly;
    float strength = 8.5f;
    uint32_t targetAudioObjectId = 0;
    TriggerAudioActivation audioActivation = TriggerAudioActivation::OnEnter;
    uint32_t targetObjectId = 0;     // Animated / target object activated on Interact (F)
    TriggerInteractPlayMode interactPlayMode = TriggerInteractPlayMode::PlayOnce;
    bool togglePlayOnInteract = true;
    bool playVideoOnInteract = true; // Play assigned material video(s) in loop when interacting (F)
    bool animTriggerLoop = false;    // For AnimationTrigger: true = loop continuous, false = play once start to end
    int32_t cinematicNumber = 0;     // For PlayCinematic
    bool cinematicOnce = true;       // Play only the first time the player enters
    bool triggeredByInteract = false;
    bool lockedToObject = false;     // "Fijar a Objeto": permanently linked to target & ignored by later Shift+S
    bool matchTargetShape = false;   // Copies & syncs target mesh proxy shape/rotation/scale (WallTouchIK)
    glm::vec3 lockedLocalOffset{0.0f, 0.0f, 0.0f}; // Relative offset in target object frame
    int activeOverlapCount = 0;      // Runtime telemetry (not persisted)
    std::string lastEnteredName;     // Runtime telemetry (not persisted)
};

enum class AudioSpatialMode : uint8_t {
    General = 0,   // Global non-attenuated, ignores obstacles & distance
    Localized = 1  // 3D distance attenuation + mesh raycast occlusion
};

/// Who is in charge of a sound while the game runs (never saved).
enum class AudioCinematicState : uint8_t {
    None = 0,     // Nobody: it follows its own settings
    Waiting = 1,  // Silent until its cinematic starts it
    Once = 2,     // Started by a cinematic, plays a single time
    InGame = 3    // Started by a cinematic, keeps going with the game
};

struct AudioSourceData {
    AudioSpatialMode spatialMode = AudioSpatialMode::General;
    std::string fileName;
    std::string sourcePath;
    uint32_t audioAssetId = 0;
    float volume = 0.85f;
    float minDistanceMeters = 1.5f;
    float maxDistanceMeters = 22.0f;
    float occlusionDamping = 0.72f;
    bool loop = true;
    bool playing = true;
    bool playOnTriggerOnly = false;     // "Dependiente de Box Trigger"
    bool playOncePerTrigger = true;     // "Sonar solo una vez" al activar el trigger
    uint32_t linkedTriggerId = 0;       // Box Trigger vinculado mediante selector / cuentagotas (0 = legacy targetAudioObjectId)
    bool hasTriggeredOnce = false;      // Runtime telemetry (not persisted)
    AudioCinematicState cinematic = AudioCinematicState::None; // Runtime (not persisted)
    float effectiveGain = 0.0f;         // Runtime telemetry
    int occludingHits = 0;              // Runtime telemetry
    float muffleCutoffHz = 20000.0f;    // Runtime telemetry: low-pass cutoff (walls muffle the sound)
};

struct PegoGlobalSettings {
    float gravityZ = -9.81f;
    bool simulationActive = true;
    int solverSubsteps = 1; // 1 = 60 Hz, 2 = 120 Hz, 4 = 240 Hz
};

struct Ps2RainSettings {
    bool enabled = false;
    float intensity = 0.65f;          // [0.05..1.0] drop count & density
    float fallSpeed = 20.0f;          // m/s downward fall speed
    glm::vec2 windXY{2.4f, -1.0f};    // m/s lateral wind tilt
    float streakLengthMeters = 0.72f; // PS2 motion-stretched rain line length
    float splashIntensity = 0.75f;    // Ground impact ring/ripple amount [0..1]
    float fogInfluence = 0.45f;       // PS2 overcast distance fog & surface darkening [0..1]
    float wetnessGloss = 0.55f;       // OGRE wet surface specular multiplier [0..1]
    float alpha = 0.46f;              // Translucent raindrop streak alpha [0.1..0.95]
    glm::vec3 color{0.72f, 0.80f, 0.92f};
};

struct GrassTuftInstance {
    glm::vec3 localPos{0.0f};
    glm::vec3 localNormal{0.0f, 0.0f, 1.0f};
    float heightScale = 1.0f;
    float yawRad = 0.0f;
    float colorTint = 0.5f;
    bool insideSolidVolume = false; // Cached interior occlusion flag for Object Culling
};

struct GrassCluster {
    glm::vec3 localCenter{0.0f};
    float boundsRadius = 1.0f;
    std::vector<GrassTuftInstance> tufts;
};

struct GrassSystemData {
    static constexpr int kPaintGridRes = 64;

    bool enabled = false;
    bool objectCullingEnabled = true;
    float cullingMarginMeters = 1.25f;

    // Pre-measured object geometry stats (for automatic height & performance-safe density)
    glm::vec3 measuredDimensionsMeters{1.0f};
    float measuredSurfaceAreaSqM = 1.0f;
    float suggestedHeightMeters = 0.42f;
    float suggestedDensityPerSqM = 14.0f;

    // User-tunable grass parameters
    float heightMeters = 0.42f;
    float bladeWidthMeters = 0.09f;
    float densityPerSqM = 14.0f;
    float windStrength = 0.35f;
    float windSpeed = 1.8f;
    float brushRadiusMeters = 1.5f;
    glm::vec3 baseColor{0.14f, 0.32f, 0.11f};
    glm::vec3 tipColor{0.42f, 0.64f, 0.22f};

    // 2D local-space paint mask [0..1] indexed as y * kPaintGridRes + x over mesh XY bounds
    std::vector<float> paintMask;
    glm::vec2 boundsMinXY{-1.0f};
    glm::vec2 boundsMaxXY{1.0f};

    // Runtime cached clusters (rebuilt when paint/params/scene change, not serialized)
    mutable bool rebuildDirty = true;
    mutable int totalTuftCount = 0;
    mutable std::vector<GrassCluster> clusters;
    // Signature of the solid objects that hide grass; when one moves, the hidden-grass flags are refreshed
    mutable uint64_t occluderSignature = 0;
    mutable bool hasOccluderSignature = false;
};

enum class FegoFluidRole : uint8_t {
    Container = 0, // Fluid simulation grid domain
    Inflow = 1,    // Continuous emitter volume
    Outflow = 2,   // Continuous drain/sink volume
    Initial = 3,   // Pre-filled starting fluid volume
    Effector = 4   // Explicit obstacle / wave pusher volume
};

enum class FegoPs2Preset : uint8_t {
    WaterPS2 = 0,
    LavaPS2 = 1,
    ViscousOil = 2,
    ToxicAcid = 3,
    Custom = 4
};

struct FegoFluidRenderVertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    glm::vec3 color{0.2f, 0.5f, 0.8f};
};

struct FegoFluidData {
    FegoFluidRole role = FegoFluidRole::Container;
    FegoPs2Preset preset = FegoPs2Preset::WaterPS2;
    uint32_t targetContainerId = 0; // 0 = auto-affect enclosing/first container

    // Domain / Container parameters (inspired by Cell Fluids, adapted to PS2 grid budgets)
    float sizeX = 12.0f;
    float sizeY = 12.0f;
    float maxDepth = 4.0f;
    float ps2Resolution = 3.0f;       // Cells per meter (clamped to <= 56x56 PS2 grid)
    float timeScale = 1.0f;
    float flowSpeed = 7.5f;           // Wave gravity acceleration
    float damping = 0.08f;            // Energy loss [0..1]
    float velocitySmooth = 0.28f;     // Diffusion / viscosity smoothing [0..0.95]
    float foamRate = 0.65f;
    float foamDissolveSpeed = 0.85f;
    float waveNoiseAmp = 0.03f;       // Subtle PS2 surface ripple
    bool fillSides = true;
    bool fillBottom = true;

    // PS2 retro surface colors & shading
    glm::vec3 deepColor{0.06f, 0.26f, 0.56f};
    glm::vec3 shallowColor{0.18f, 0.64f, 0.82f};
    glm::vec3 foamColor{0.84f, 0.93f, 0.98f};
    float alpha = 0.78f;
    float emissiveBoost = 0.0f;       // >0 for Lava / Toxic glow

    // Splashes (PS2 point/quad droplets)
    bool enableSplashes = true;
    float splashRate = 0.60f;
    float splashScale = 0.14f;
    float splashVelocityScale = 1.0f;

    // Inflow / Outflow / Effector parameters
    float emitRateMetersPerSec = 0.85f; // Fluid added (Inflow) or drained (Outflow) per second
    glm::vec3 inflowVelocity{0.0f, 0.0f, 0.0f};
    float effectorStrength = 1.25f;
    bool followCharacter = false;       // "Seguir Personaje" effector links to active Character

    // Baked Flowmap state (for waterfalls, fountains, endless rivers, steady pools)
    bool bakedFlowmap = false;
    int flowmapNx = 0;
    int flowmapNy = 0;
    float flowmapCellW = 0.25f;
    float flowmapCellH = 0.25f;
    float flowmapBaseZ = 0.0f;
    std::vector<float> bakedGroundH;
    std::vector<float> bakedDepth;
    std::vector<glm::vec2> bakedVelocity;
    std::vector<float> bakedFoam;

    // Live runtime telemetry (not serialized)
    int gridCellsX = 0;
    int gridCellsY = 0;
    bool resetRequested = false;
};

enum class BogeComplexityLevel : uint8_t {
    UltraVoronoi = 0, // Metodo Voronoi preciso por defecto (24 celdas + soportes y estres)
    Balanced = 1,     // Equilibrada (14 celdas)
    Fast = 2,         // Ligera (7 celdas)
    Custom = 3        // Personalizada por el usuario
};

struct BogeDestroyAction {
    CharacterAnimRole role = CharacterAnimRole::AttackPrimary;
    uint32_t clipId = 0; // 0 = coincide por CharacterAnimRole; >0 = animacion/accion especifica
    std::string displayName;
};

struct BogeRenderChunk {
    uint32_t chunkIndex = 0;
    glm::mat4 worldTransform{1.0f};
    std::vector<MeshVertex> vertices;      // Triangulos en espacio local del chunk
    std::vector<uint8_t> isInteriorTri;    // 1 si es cara de fractura interior Blast, 0 si exterior
    glm::vec3 centroid{0.0f};
    float boundRadius = 2.0f;
    float opacity = 1.0f;                  // Opacidad para desvanecimiento organico al reposar
};

struct BogeDestructibleData {
    bool enabled = false;
    BogeComplexityLevel complexity = BogeComplexityLevel::UltraVoronoi;
    int fragmentCount = 24;
    float bondStrength = 100.0f;      // Salud de uniones Blast
    float impactThreshold = 12.0f;    // Umbral de impulso PEGO (kg*m/s) para fracturar
    float damageRadiusMeters = 1.55f; // Radio de dano radial Blast
    float scatterImpulse = 3.6f;      // Impulso de eyeccion de fragmentos
    float fragmentMassScale = 1.0f;   // Multiplicador de masa para escombros Jolt
    bool supportAnchoredBase = false; // Ancla los trozos inferiores hasta ser desprendidos
    bool prebakedDebrisFadeOut = false; // Precalcula trayectorias Jolt sin colisiones activas y desvanece trozos al reposar
    glm::vec3 interiorColor{0.54f, 0.49f, 0.44f};
    int randomSeed = 1337;
    std::vector<BogeDestroyAction> destroyActions;

    // Live runtime cache (not serialized)
    mutable bool runtimeFractured = false;
    mutable int aliveChunkCount = 0;
    mutable int fracturedChunkCount = 0;
    mutable int detectedPartIslands = 1;
    mutable uint64_t geometryRevision = 0;
    mutable std::vector<BogeRenderChunk> renderChunks;
};

// ZEGO: cloth simulated offline with the ZOZO ppf-contact-solver and played back from a baked cache.
enum class ZegoClothPreset : uint8_t {
    Cotton = 0,
    Silk = 1,
    Denim = 2,
    Leather = 3,
    Rubber = 4,
    Flag = 5,
    Curtain = 6,
    Custom = 7
};

enum class ZegoPinMode : uint8_t {
    None = 0,        // Free cloth (falls / drapes over obstacles)
    TopEdge = 1,     // Highest edge (vertical cloth) or back edge +Y (horizontal cloth)
    TopCorners = 2,  // The two highest corners
    FourCorners = 3, // The four corners of the sheet
    SideEdge = 4     // Edge at the -X/-Y side (flag on its pole)
};

// Baked ZOZO result for one cloth object: world-space positions (OGE Z-up meters) of the welded
// cloth vertices for every simulated frame. Shared and immutable so undo/play snapshots are cheap.
struct ZegoBakeCache {
    uint32_t vertexCount = 0;            // Welded vertices per frame
    uint32_t frameCount = 0;             // Number of stored frames
    float frameStart = 1.0f;             // Timeline frame of stored frame 0
    float fps = 24.0f;                   // Timeline frames per second used for the bake
    uint64_t signature = 0;              // Hash of the cloth setup when baked (detects stale bakes)
    glm::vec3 origin{0.0f};              // Object position when baked (cache moves with the object)
    std::vector<uint32_t> weldIndex;     // Mesh asset vertex (triangle corner) -> welded vertex
    std::vector<glm::vec3> positions;    // frameCount * vertexCount
};

struct ZegoClothData {
    bool enabled = false;
    ZegoClothPreset preset = ZegoClothPreset::Cotton;
    float densityKgM2 = 0.15f;   // Areal density (kg/m^2)
    float stiffness = 1000.0f;   // ZOZO young-mod (density-normalized)
    float poissonRatio = 0.35f;
    float bendStiffness = 5.0f;  // ZOZO bend
    float strainLimit = 0.05f;   // Max stretch (0 = unlimited)
    float friction = 0.5f;
    float thicknessMm = 2.0f;    // Contact gap in millimeters
    ZegoPinMode pinMode = ZegoPinMode::None;
    // In game (play mode / exported games): characters and moving bodies push the cloth in real time.
    bool liveInteraction = true;
    float liveFollow = 0.6f;     // 0..1: how strongly a baked cloth returns to its ZOZO motion after a push
    std::shared_ptr<const ZegoBakeCache> bake;
};

struct ZegoGlobalSettings {
    int quality = 1;               // 0 = Rapida, 1 = Equilibrada, 2 = Alta
    float windSpeed = 0.0f;        // m/s
    float windAngleDeg = 0.0f;     // Horizontal direction the wind blows towards (0 = +X, 90 = +Y)
    float airDensity = 0.005f;     // ZOZO air-density: air drag and how strongly the wind pushes
    bool sceneColliders = true;    // Use scene objects as obstacles
    bool invisibleFloor = true;
    bool floorAuto = true;         // Floor height from the lowest obstacle (or below the cloth)
    float floorZ = 0.0f;
    std::string solverPath;        // Optional override of the ZOZO bundle folder
    // ZEGO Vivo (real-time cloth in game)
    int liveQuality = 1;           // 0 = Ligera, 1 = Equilibrada, 2 = Alta
    int liveMaxActive = 8;         // Cloths simulated at the same time (the rest wait asleep)
    float liveMaxDistance = 35.0f; // Cloths farther than this from the camera never wake
    bool livePresettle = true;     // Unbaked cloths start already settled (hanging / draped)
};

struct GodRayData {
    glm::vec3 color{1.0f, 0.88f, 0.64f};
    float intensity = 0.88f;
    float beamDensity = 0.65f;
    float beamPitchDeg = 32.0f;
    float beamYawDeg = 28.0f;
    float edgeSoftness = 0.42f;
    float dustSpeed = 0.45f;
    bool alignToSunLight = true;
};

struct NpcCompanionData {
    uint32_t characterAssetId = 0;
    bool enabled = true;
    float followDistanceMeters = 2.45f;
    float leadAheadRatio = 0.50f;
    float walkSpeed = 2.25f;
    float runSpeed = 4.75f;

    // Runtime AI telemetry (not serialized)
    mutable std::string runtimeStateLabel;
    mutable float runtimeFollowRatio = 0.60f;
    mutable float runtimeExtraRatio = 0.40f;
    mutable std::string runtimeScheduleSummary;
};

struct SceneObject {
    uint32_t id = 0;
    uint32_t parentId = 0; // 0 = root
    std::string name;
    ShapeType shape = ShapeType::Box;
    MotionType motion = MotionType::Dynamic;
    bool physicsEnabled = false;
    PegoPhysicsType pegoType = PegoPhysicsType::None;
    PegoPreset pegoPreset = PegoPreset::Custom;
    PegoCollisionShape collisionShape = PegoCollisionShape::Auto;

    // Metric dimensions in meters (for primitives) or mesh asset ID (for Mesh/Curve)
    glm::vec3 halfExtents{0.5f, 0.5f, 0.5f};
    uint32_t meshAssetId = 0;

    // Local rest transform (used by animations, drivers, constraints, and parenting)
    glm::mat4 parentInverse{1.0f};
    glm::vec3 localPosition{0.0f, 0.0f, 0.0f};
    glm::vec3 localEulerXYZ{0.0f, 0.0f, 0.0f};
    glm::quat localRotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 localScale{1.0f, 1.0f, 1.0f};
    bool hasQuaternionChannels = false;

    // Initial world state (meters, radians) for physics & simulation reset
    glm::vec3 initialPosition{0.0f, 0.0f, 0.0f};
    glm::quat initialRotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 initialLinearVelocity{0.0f, 0.0f, 0.0f};
    glm::vec3 initialAngularVelocity{0.0f, 0.0f, 0.0f};

    // Live evaluated world transform (meters)
    glm::vec3 position{0.0f, 0.0f, 0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale{1.0f, 1.0f, 1.0f};

    glm::vec3 initialColor{0.72f, 0.75f, 0.80f};
    glm::vec3 color{0.72f, 0.75f, 0.80f};
    glm::vec2 uvOffset{0.0f, 0.0f};
    glm::vec2 uvScale{1.0f, 1.0f};
    float uvRotationRad = 0.0f;
    PhysicsMaterial material;
    WaterBuoyancyData water;
    SoftBodyData softBody;
    PhysicsJointData physicsJoint;
    TriggerData trigger;
    AudioSourceData audio;
    LightData light;
    GrassSystemData grass;
    FegoFluidData fluid;
    BogeDestructibleData boge;
    ZegoClothData zego;
    GodRayData godRay;
    NpcCompanionData npc;
    bool interactsWithFluid = false; // Opt-in 3D menu toggle: portion inside FEGO fluid box interacts with fluid
    uint32_t materialId = 1; // OGRE material graph ID (Slot 1 = primary material)
    std::vector<uint32_t> materialSlots; // Multi-material slots 1..9 (index 0..8); index 0 mirrors materialId
    std::vector<uint8_t> faceMaterialSlots; // Per-triangle slot index [0..8] assigned in Q Assigner Mode
    mutable uint64_t faceSlotsRevision = 0; // Bumped when faceMaterialSlots/materialSlots updates
    bool fromBlendSource = false; // True when synced/imported from an external .blend scene
    // Moved in OGE (G, R, S) on top of the place it gets from Blender or its animation; kept through every .blend sync.
    // Final = translate(ogeMovePos) * rotation ogeMoveRot about its own origin * itself * scale ogeMoveScale.
    bool ogeMoved = false;
    bool ogeMoveBaked = false;    // Already inside its own position (simple objects); otherwise added when the scene is evaluated
    glm::vec3 ogeMovePos{0.0f};
    glm::quat ogeMoveRot{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 ogeMoveScale{1.0f};
    uint32_t characterAssetId = 0;

    uint32_t GetSlotMaterialId(size_t slotIdx) const {
        if (slotIdx == 0) return materialId;
        if (slotIdx < materialSlots.size() && materialSlots[slotIdx] != 0) {
            return materialSlots[slotIdx];
        }
        return materialId;
    }

    void SyncSlotZeroToMaterialId() {
        if (materialSlots.empty()) {
            materialSlots.push_back(materialId);
        } else {
            materialSlots[0] = materialId;
        }
    }

    bool HasMultipleMaterialSlots() const {
        return materialSlots.size() > 1 && !faceMaterialSlots.empty();
    }

    KinematicBehavior kinematicBehavior = KinematicBehavior::None;
    float kinematicSpeed = 0.0f;
    float kinematicAmplitude = 0.0f;

    std::vector<AnimationChannel> animationChannels;
    std::vector<DriverChannel> drivers;
    std::vector<ObjectConstraint> constraints;

    // Curve path evaluation state (used by FOLLOW_PATH targets)
    float pathDuration = 100.0f;
    float initialPathEvalTime = 0.0f;
    float pathEvalTime = 0.0f;

    // Animated Geometry Nodes / deforming modifier sequences
    std::vector<InstanceFrame> instanceFrames;
    std::vector<MeshFrame> meshFrames;
    float evaluatedFrame = 1.0f;

    // Runtime trigger-controlled animation playback (not serialized; reset on Play start)
    ObjectTriggerAnimRuntime triggerAnim;

    // Runtime physics handle (JPH::BodyID::cInvalidBodyID = 0xFFFFFFFF)
    uint32_t physicsBodyId = 0xFFFFFFFFu;
    std::vector<MeshVertex> softBodyDeformedVertices; // Live deformed mesh for SoftBody rendering
    std::vector<SkinnedRenderVertex> skinnedCharacterVertices; // Live deformed mesh for Character rendering
    std::vector<FegoFluidRenderVertex> fluidRenderVertices;    // Live simulated PS2 FEGO fluid surface triangles
    std::vector<glm::vec3> fluidSplashPoints;                  // Live FEGO splash droplets

    /// Its place comes from animation, drivers, constraints or a parent: an OGE move is added on top when evaluated.
    bool HasLivePlacement() const {
        return !animationChannels.empty() || !drivers.empty() || !constraints.empty() || parentId != 0;
    }

    void SyncMotionFromPegoType() {
        switch (pegoType) {
        case PegoPhysicsType::None:
            physicsEnabled = false;
            motion = MotionType::Static;
            break;
        case PegoPhysicsType::Static:
        case PegoPhysicsType::WaterVolume:
            physicsEnabled = true;
            motion = MotionType::Static;
            break;
        case PegoPhysicsType::Dynamic:
        case PegoPhysicsType::SoftBody:
        case PegoPhysicsType::ConstraintMotor:
            physicsEnabled = true;
            motion = MotionType::Dynamic;
            break;
        case PegoPhysicsType::Kinematic:
            physicsEnabled = true;
            motion = MotionType::Kinematic;
            break;
        }
    }

    void InferPegoTypeFromLegacy() {
        if (shape == ShapeType::Trigger) {
            pegoType = PegoPhysicsType::Static;
            physicsEnabled = true;
            motion = MotionType::Static;
            return;
        }
        if (shape == ShapeType::Light || shape == ShapeType::Audio || shape == ShapeType::Curve ||
            shape == ShapeType::Empty || shape == ShapeType::Character || shape == ShapeType::Fluid ||
            shape == ShapeType::GodRay || shape == ShapeType::Npc) {
            pegoType = PegoPhysicsType::None;
            physicsEnabled = false;
            return;
        }
        if (!physicsEnabled) {
            pegoType = PegoPhysicsType::None;
        } else if (motion == MotionType::Static) {
            pegoType = PegoPhysicsType::Static;
        } else if (motion == MotionType::Kinematic) {
            pegoType = PegoPhysicsType::Kinematic;
        } else {
            pegoType = PegoPhysicsType::Dynamic;
        }
    }

    const InstanceFrame* FindInstanceFrame(float frame) const {
        if (instanceFrames.empty()) return nullptr;
        const InstanceFrame* best = &instanceFrames.front();
        float bestDiff = std::abs(best->frame - frame);
        for (const auto& f : instanceFrames) {
            const float diff = std::abs(f.frame - frame);
            if (diff < bestDiff) {
                bestDiff = diff;
                best = &f;
            }
        }
        return best;
    }

    const MeshFrame* FindMeshFrame(float frame) const {
        if (meshFrames.empty()) return nullptr;
        const MeshFrame* best = &meshFrames.front();
        float bestDiff = std::abs(best->frame - frame);
        for (const auto& f : meshFrames) {
            const float diff = std::abs(f.frame - frame);
            if (diff < bestDiff) {
                bestDiff = diff;
                best = &f;
            }
        }
        return best;
    }
};

struct TimelineState {
    float frameStart = 1.0f;
    float frameEnd = 250.0f;
    float currentFrame = 1.0f;
    float fps = 24.0f;
    bool isPlaying = false;
};

enum class OgreShowcasePreset : uint8_t {
    Custom = 0,
    Ps2Classic = 1,
    ShadowOfTheColossus = 2,
    GodOfWar2 = 3,
    GranTurismo4 = 4,
    MetalGearSolid3 = 5,
    Burnout3Black = 6,
    Tekken5 = 7,
    PrinceOfPersiaT2T = 8
};

enum class OgreTextureFilterMode : uint8_t {
    BilinearMip = 0,
    CrispAniso = 1,
    NearestRetro = 2
};

enum class OgreGsResolutionMode : uint8_t {
    Ntsc512x448i = 0,
    Ntsc640x448i = 1,
    Progressive640x448p = 2,
    Wide800x448 = 3
};

struct OgreRenderSettings {
    OgreShowcasePreset preset = OgreShowcasePreset::Ps2Classic;

    // 1. GS Raster & CRT Output
    OgreGsResolutionMode gsResolution = OgreGsResolutionMode::Ntsc640x448i;
    float interlaceScanlines = 0.42f;
    float crtCurvature = 0.0f;
    float gsDitherStrength = 0.45f;
    bool gs16BitQuantize = true;
    float rcaCompositeChroma = 0.16f;
    float vertexSnapJitter = 0.15f;

    // 2. Pseudo-HDR Bloom & Accumulative History Motion Blur
    float bloomIntensity = 0.45f;
    float bloomThreshold = 0.72f;
    float bloomTintWarmth = 0.28f;
    float defocusBlur = 0.12f;
    float motionBlurAmount = 0.25f;

    // 3. Textures & GS 4MB eDRAM Management
    OgreTextureFilterMode textureFilter = OgreTextureFilterMode::CrispAniso;
    float textureMipLodBias = -0.35f;
    float surfaceMicroGrit = 0.24f;
    bool clutPaletteQuantize = false;
    int clutColorLevels = 32;

    // 4. Emotion Engine Lighting, Color Grade & LightBaker
    float exposure = 1.08f;
    float shadowContrast = 1.15f;
    float rimLightIntensity = 0.35f;
    float globalClearCoat = 0.15f;
    float globalWrapDiffuse = 0.20f;
    float fogStartMeters = 22.0f;
    float fogDensity = 0.55f;
    glm::vec3 fogColor{0.44f, 0.48f, 0.54f};
    glm::vec3 colorGradeTint{1.0f, 0.99f, 0.97f};

    float bakeAoStrength = 0.45f;
    float bakeBounceIntensity = 0.30f;
    float bakeSoftness = 0.35f;

    // 5. VU1 hemisphere ambient, fog range & real-time shadow map (v22)
    glm::vec3 ambientSkyColor{0.30f, 0.30f, 0.36f};
    glm::vec3 ambientGroundColor{0.15f, 0.15f, 0.20f};
    float fogRangeMeters = 68.0f;          // Distance from fog start to full fog
    bool realtimeShadows = true;           // Shadow map for the first Sun/Spot light with castShadows
    int shadowMapResolution = 512;         // PS2-like low-res depth map (256..2048)
    float shadowStrength = 0.80f;          // 0 = no darkening, 1 = only ambient remains in shadow
    float shadowSoftness = 0.50f;          // Dithered PCF radius
    float shadowDistanceMeters = 40.0f;    // Sun shadow coverage radius around the camera
};

inline void ApplyOgreShowcasePreset(OgreRenderSettings& s, OgreShowcasePreset preset) {
    s.preset = preset;
    switch (preset) {
    case OgreShowcasePreset::Custom:
        break;
    case OgreShowcasePreset::Ps2Classic:
        s.gsResolution = OgreGsResolutionMode::Ntsc640x448i;
        s.interlaceScanlines = 0.42f;
        s.crtCurvature = 0.0f;
        s.gsDitherStrength = 0.45f;
        s.gs16BitQuantize = true;
        s.rcaCompositeChroma = 0.16f;
        s.vertexSnapJitter = 0.15f;
        s.bloomIntensity = 0.45f;
        s.bloomThreshold = 0.72f;
        s.bloomTintWarmth = 0.28f;
        s.defocusBlur = 0.12f;
        s.motionBlurAmount = 0.25f;
        s.textureFilter = OgreTextureFilterMode::CrispAniso;
        s.textureMipLodBias = -0.35f;
        s.surfaceMicroGrit = 0.24f;
        s.exposure = 1.08f;
        s.shadowContrast = 1.15f;
        s.rimLightIntensity = 0.35f;
        s.globalClearCoat = 0.15f;
        s.globalWrapDiffuse = 0.20f;
        s.fogStartMeters = 22.0f;
        s.fogDensity = 0.55f;
        s.fogColor = glm::vec3(0.44f, 0.48f, 0.54f);
        s.colorGradeTint = glm::vec3(1.0f, 0.99f, 0.97f);
        s.bakeAoStrength = 0.45f;
        s.bakeBounceIntensity = 0.30f;
        s.bakeSoftness = 0.35f;
        break;
    case OgreShowcasePreset::ShadowOfTheColossus:
        // Warm pseudo-HDR bloom, dense atmospheric fog, 512x448i feedback feel, velocity motion trails
        s.gsResolution = OgreGsResolutionMode::Ntsc512x448i;
        s.interlaceScanlines = 0.34f;
        s.crtCurvature = 0.04f;
        s.gsDitherStrength = 0.55f;
        s.gs16BitQuantize = true;
        s.rcaCompositeChroma = 0.14f;
        s.vertexSnapJitter = 0.20f;
        s.bloomIntensity = 1.18f;
        s.bloomThreshold = 0.54f;
        s.bloomTintWarmth = 0.78f;
        s.defocusBlur = 0.28f;
        s.motionBlurAmount = 0.58f;
        s.textureFilter = OgreTextureFilterMode::BilinearMip;
        s.textureMipLodBias = -0.15f;
        s.surfaceMicroGrit = 0.35f;
        s.exposure = 1.22f;
        s.shadowContrast = 1.38f;
        s.rimLightIntensity = 0.52f;
        s.globalClearCoat = 0.08f;
        s.globalWrapDiffuse = 0.28f;
        s.fogStartMeters = 10.0f;
        s.fogDensity = 1.15f;
        s.fogColor = glm::vec3(0.72f, 0.68f, 0.56f);
        s.colorGradeTint = glm::vec3(1.04f, 0.98f, 0.88f);
        s.bakeAoStrength = 0.65f;
        s.bakeBounceIntensity = 0.42f;
        s.bakeSoftness = 0.50f;
        break;
    case OgreShowcasePreset::GodOfWar2:
        // Epic high-contrast shadows, sculptural gold/amber rim light, sharp architectural stone micro-grit
        s.gsResolution = OgreGsResolutionMode::Ntsc640x448i;
        s.interlaceScanlines = 0.30f;
        s.crtCurvature = 0.02f;
        s.gsDitherStrength = 0.38f;
        s.gs16BitQuantize = true;
        s.rcaCompositeChroma = 0.12f;
        s.vertexSnapJitter = 0.08f;
        s.bloomIntensity = 0.85f;
        s.bloomThreshold = 0.62f;
        s.bloomTintWarmth = 0.65f;
        s.defocusBlur = 0.14f;
        s.motionBlurAmount = 0.38f;
        s.textureFilter = OgreTextureFilterMode::CrispAniso;
        s.textureMipLodBias = -0.55f;
        s.surfaceMicroGrit = 0.42f;
        s.exposure = 1.18f;
        s.shadowContrast = 1.48f;
        s.rimLightIntensity = 0.88f;
        s.globalClearCoat = 0.22f;
        s.globalWrapDiffuse = 0.16f;
        s.fogStartMeters = 16.0f;
        s.fogDensity = 0.82f;
        s.fogColor = glm::vec3(0.46f, 0.34f, 0.25f);
        s.colorGradeTint = glm::vec3(1.06f, 0.96f, 0.86f);
        s.bakeAoStrength = 0.68f;
        s.bakeBounceIntensity = 0.36f;
        s.bakeSoftness = 0.40f;
        break;
    case OgreShowcasePreset::GranTurismo4:
        // Progressive 480p clean image, glossy clear-coat paint sheen, anisotropic sharp road textures
        s.gsResolution = OgreGsResolutionMode::Progressive640x448p;
        s.interlaceScanlines = 0.06f;
        s.crtCurvature = 0.0f;
        s.gsDitherStrength = 0.18f;
        s.gs16BitQuantize = false;
        s.rcaCompositeChroma = 0.04f;
        s.vertexSnapJitter = 0.0f;
        s.bloomIntensity = 0.62f;
        s.bloomThreshold = 0.78f;
        s.bloomTintWarmth = 0.15f;
        s.defocusBlur = 0.04f;
        s.motionBlurAmount = 0.32f;
        s.textureFilter = OgreTextureFilterMode::CrispAniso;
        s.textureMipLodBias = -0.85f;
        s.surfaceMicroGrit = 0.12f;
        s.exposure = 1.16f;
        s.shadowContrast = 1.12f;
        s.rimLightIntensity = 0.30f;
        s.globalClearCoat = 0.78f;
        s.globalWrapDiffuse = 0.12f;
        s.fogStartMeters = 40.0f;
        s.fogDensity = 0.28f;
        s.fogColor = glm::vec3(0.58f, 0.64f, 0.72f);
        s.colorGradeTint = glm::vec3(0.98f, 1.00f, 1.03f);
        s.bakeAoStrength = 0.35f;
        s.bakeBounceIntensity = 0.26f;
        s.bakeSoftness = 0.25f;
        break;
    case OgreShowcasePreset::MetalGearSolid3:
        // Jungle olive/amber color grade, micro-grit camo/skin detail, soft atmospheric defocus
        s.gsResolution = OgreGsResolutionMode::Ntsc512x448i;
        s.interlaceScanlines = 0.38f;
        s.crtCurvature = 0.03f;
        s.gsDitherStrength = 0.52f;
        s.gs16BitQuantize = true;
        s.rcaCompositeChroma = 0.20f;
        s.vertexSnapJitter = 0.14f;
        s.bloomIntensity = 0.72f;
        s.bloomThreshold = 0.65f;
        s.bloomTintWarmth = 0.52f;
        s.defocusBlur = 0.24f;
        s.motionBlurAmount = 0.35f;
        s.textureFilter = OgreTextureFilterMode::CrispAniso;
        s.textureMipLodBias = -0.45f;
        s.surfaceMicroGrit = 0.52f;
        s.exposure = 1.05f;
        s.shadowContrast = 1.32f;
        s.rimLightIntensity = 0.28f;
        s.globalClearCoat = 0.18f;
        s.globalWrapDiffuse = 0.34f;
        s.fogStartMeters = 14.0f;
        s.fogDensity = 0.90f;
        s.fogColor = glm::vec3(0.36f, 0.42f, 0.28f);
        s.colorGradeTint = glm::vec3(0.96f, 1.02f, 0.82f);
        s.bakeAoStrength = 0.72f;
        s.bakeBounceIntensity = 0.45f;
        s.bakeSoftness = 0.55f;
        break;
    case OgreShowcasePreset::Burnout3Black:
        // High-energy velocity accumulation trail, crisp gunmetal/wet asphalt grit & bright sparks
        s.gsResolution = OgreGsResolutionMode::Wide800x448;
        s.interlaceScanlines = 0.24f;
        s.crtCurvature = 0.02f;
        s.gsDitherStrength = 0.34f;
        s.gs16BitQuantize = true;
        s.rcaCompositeChroma = 0.18f;
        s.vertexSnapJitter = 0.06f;
        s.bloomIntensity = 1.05f;
        s.bloomThreshold = 0.58f;
        s.bloomTintWarmth = 0.42f;
        s.defocusBlur = 0.18f;
        s.motionBlurAmount = 0.74f;
        s.textureFilter = OgreTextureFilterMode::CrispAniso;
        s.textureMipLodBias = -0.75f;
        s.surfaceMicroGrit = 0.48f;
        s.exposure = 1.24f;
        s.shadowContrast = 1.42f;
        s.rimLightIntensity = 0.48f;
        s.globalClearCoat = 0.48f;
        s.globalWrapDiffuse = 0.14f;
        s.fogStartMeters = 26.0f;
        s.fogDensity = 0.50f;
        s.fogColor = glm::vec3(0.36f, 0.40f, 0.46f);
        s.colorGradeTint = glm::vec3(0.96f, 0.99f, 1.05f);
        s.bakeAoStrength = 0.50f;
        s.bakeBounceIntensity = 0.25f;
        s.bakeSoftness = 0.30f;
        break;
    case OgreShowcasePreset::Tekken5:
        // Crisp 60fps progressive look, wrap-diffuse SSS skin warmth & dramatic rim separation
        s.gsResolution = OgreGsResolutionMode::Progressive640x448p;
        s.interlaceScanlines = 0.08f;
        s.crtCurvature = 0.0f;
        s.gsDitherStrength = 0.22f;
        s.gs16BitQuantize = false;
        s.rcaCompositeChroma = 0.05f;
        s.vertexSnapJitter = 0.02f;
        s.bloomIntensity = 0.55f;
        s.bloomThreshold = 0.70f;
        s.bloomTintWarmth = 0.35f;
        s.defocusBlur = 0.06f;
        s.motionBlurAmount = 0.18f;
        s.textureFilter = OgreTextureFilterMode::CrispAniso;
        s.textureMipLodBias = -0.60f;
        s.surfaceMicroGrit = 0.20f;
        s.exposure = 1.14f;
        s.shadowContrast = 1.22f;
        s.rimLightIntensity = 0.82f;
        s.globalClearCoat = 0.28f;
        s.globalWrapDiffuse = 0.58f;
        s.fogStartMeters = 32.0f;
        s.fogDensity = 0.32f;
        s.fogColor = glm::vec3(0.34f, 0.32f, 0.42f);
        s.colorGradeTint = glm::vec3(1.03f, 0.99f, 0.96f);
        s.bakeAoStrength = 0.42f;
        s.bakeBounceIntensity = 0.38f;
        s.bakeSoftness = 0.35f;
        break;
    case OgreShowcasePreset::PrinceOfPersiaT2T:
        // Sands of Time dreamy amber diffuse glow, soft bloom halo & poetic motion ghosting
        s.gsResolution = OgreGsResolutionMode::Ntsc512x448i;
        s.interlaceScanlines = 0.28f;
        s.crtCurvature = 0.03f;
        s.gsDitherStrength = 0.40f;
        s.gs16BitQuantize = true;
        s.rcaCompositeChroma = 0.12f;
        s.vertexSnapJitter = 0.10f;
        s.bloomIntensity = 1.32f;
        s.bloomThreshold = 0.50f;
        s.bloomTintWarmth = 0.88f;
        s.defocusBlur = 0.32f;
        s.motionBlurAmount = 0.46f;
        s.textureFilter = OgreTextureFilterMode::BilinearMip;
        s.textureMipLodBias = -0.20f;
        s.surfaceMicroGrit = 0.28f;
        s.exposure = 1.20f;
        s.shadowContrast = 1.18f;
        s.rimLightIntensity = 0.62f;
        s.globalClearCoat = 0.20f;
        s.globalWrapDiffuse = 0.42f;
        s.fogStartMeters = 14.0f;
        s.fogDensity = 0.85f;
        s.fogColor = glm::vec3(0.76f, 0.62f, 0.42f);
        s.colorGradeTint = glm::vec3(1.08f, 0.97f, 0.82f);
        s.bakeAoStrength = 0.55f;
        s.bakeBounceIntensity = 0.52f;
        s.bakeSoftness = 0.50f;
        break;
    }
}

// NOGE: the third render engine. Modern and clean, after what Digital Foundry and the press described of the
// engine of "The Legend of Zelda: Ocarina of Time" (Switch 2, 2026): physically based materials, lit
// atmosphere, rich ambient shadowing, a low fog that reacts to who walks through it, soft bloom, doll-like
// characters in very detailed places, SMAA + FSR 1 style upscaling with dynamic resolution for a steady 60 fps.
enum class NogePreset : int32_t { Custom = 0, Forest, Dungeon, Dusk, Night, Count };

struct NogeSettings {
    int32_t preset = static_cast<int32_t>(NogePreset::Forest);
    // Image
    int32_t autoResolution = 1;       // 1: lowers the resolution when a frame takes too long (60 fps)
    float renderScale = 1.0f;         // Resolution of the 3D image (0.5..1); the top in automatic
    float minScale = 0.67f;           // Lowest automatic resolution
    float sharpen = 0.35f;            // RCAS after the upscale
    int32_t antialias = 1;
    // Light
    float exposure = 1.0f;
    float sunStrength = 1.0f;         // Sun and directional lights
    float skyLight = 1.0f;            // Light of the sky (ambient)
    float specular = 1.0f;
    float ambientOcclusion = 0.75f;
    float aoRadius = 0.55f;           // Metres
    float shadowSoftness = 0.6f;
    int32_t shadowResolution = 2048;
    float shadowDistance = 60.0f;
    // Atmosphere
    float atmosphere = 1.0f;          // How much the air tints what is far
    float hazeDistance = 220.0f;      // Metres
    float lowFog = 0.3f;              // Low fog that moves away from what crosses it
    float lowFogHeight = 1.1f;        // Metres above the ground
    float lowFogReact = 1.0f;
    glm::vec3 lowFogColor{0.86f, 0.89f, 0.94f};
    // Look
    float bloom = 0.35f;
    float bloomThreshold = 0.72f;
    float saturation = 1.08f;
    float contrast = 1.06f;
    float warmth = 0.12f;
    float vignette = 0.22f;
    float dollShading = 0.6f;         // Characters: soft light that wraps them and a gentle rim, like painted dolls
    bool operator==(const NogeSettings&) const = default;
};

/// Every parameter, in file order (new ones go at the end).
template <typename S, typename F>
void VisitNogeSettings(S& s, F&& f) {
    f(s.preset); f(s.autoResolution); f(s.renderScale); f(s.minScale); f(s.sharpen); f(s.antialias);
    f(s.exposure); f(s.sunStrength); f(s.skyLight); f(s.specular); f(s.ambientOcclusion); f(s.aoRadius);
    f(s.shadowSoftness); f(s.shadowResolution); f(s.shadowDistance);
    f(s.atmosphere); f(s.hazeDistance); f(s.lowFog); f(s.lowFogHeight); f(s.lowFogReact);
    for (int i = 0; i < 3; ++i) f(s.lowFogColor[i]);
    f(s.bloom); f(s.bloomThreshold); f(s.saturation); f(s.contrast); f(s.warmth); f(s.vignette); f(s.dollShading);
}

inline void ClampNogeSettings(NogeSettings& s) {
    s.preset = std::clamp(s.preset, 0, static_cast<int32_t>(NogePreset::Count) - 1);
    s.autoResolution = s.autoResolution ? 1 : 0;
    s.antialias = s.antialias ? 1 : 0;
    s.renderScale = std::clamp(s.renderScale, 0.5f, 1.0f);
    s.minScale = std::clamp(s.minScale, 0.5f, s.renderScale);
    s.sharpen = std::clamp(s.sharpen, 0.0f, 1.0f);
    s.exposure = std::clamp(s.exposure, 0.2f, 4.0f);
    s.sunStrength = std::clamp(s.sunStrength, 0.0f, 4.0f);
    s.skyLight = std::clamp(s.skyLight, 0.0f, 3.0f);
    s.specular = std::clamp(s.specular, 0.0f, 3.0f);
    s.ambientOcclusion = std::clamp(s.ambientOcclusion, 0.0f, 1.5f);
    s.aoRadius = std::clamp(s.aoRadius, 0.1f, 3.0f);
    s.shadowSoftness = std::clamp(s.shadowSoftness, 0.0f, 1.0f);
    s.shadowResolution = s.shadowResolution >= 4096 ? 4096 : s.shadowResolution >= 2048 ? 2048 : 1024;
    s.shadowDistance = std::clamp(s.shadowDistance, 10.0f, 300.0f);
    s.atmosphere = std::clamp(s.atmosphere, 0.0f, 3.0f);
    s.hazeDistance = std::clamp(s.hazeDistance, 20.0f, 3000.0f);
    s.lowFog = std::clamp(s.lowFog, 0.0f, 1.0f);
    s.lowFogHeight = std::clamp(s.lowFogHeight, 0.2f, 6.0f);
    s.lowFogReact = std::clamp(s.lowFogReact, 0.0f, 2.0f);
    s.lowFogColor = glm::clamp(s.lowFogColor, glm::vec3(0.0f), glm::vec3(1.0f));
    s.bloom = std::clamp(s.bloom, 0.0f, 2.0f);
    s.bloomThreshold = std::clamp(s.bloomThreshold, 0.2f, 1.0f);
    s.saturation = std::clamp(s.saturation, 0.0f, 2.0f);
    s.contrast = std::clamp(s.contrast, 0.5f, 1.6f);
    s.warmth = std::clamp(s.warmth, -1.0f, 1.0f);
    s.vignette = std::clamp(s.vignette, 0.0f, 1.0f);
    s.dollShading = std::clamp(s.dollShading, 0.0f, 1.0f);
}

/// Looks of NOGE. Image quality (resolution, sharpness, shadows) is kept.
inline void ApplyNogePreset(NogeSettings& s, NogePreset preset) {
    s.preset = static_cast<int32_t>(preset);
    auto look = [&](float exposure, float sun, float sky, float ao, float atmosphere, float haze, float fog, glm::vec3 fogColor, float bloom, float threshold,
                    float saturation, float contrast, float warmth, float vignette) {
        s.exposure = exposure; s.sunStrength = sun; s.skyLight = sky; s.ambientOcclusion = ao; s.atmosphere = atmosphere; s.hazeDistance = haze;
        s.lowFog = fog; s.lowFogColor = fogColor; s.bloom = bloom; s.bloomThreshold = threshold; s.saturation = saturation; s.contrast = contrast;
        s.warmth = warmth; s.vignette = vignette;
    };
    switch (preset) {
    case NogePreset::Forest: look(1.0f, 1.0f, 1.0f, 0.75f, 1.0f, 220.0f, 0.3f, {0.86f, 0.89f, 0.94f}, 0.35f, 0.72f, 1.08f, 1.06f, 0.12f, 0.22f); break;
    case NogePreset::Dungeon: look(1.15f, 0.7f, 0.45f, 1.0f, 0.6f, 90.0f, 0.55f, {0.55f, 0.60f, 0.70f}, 0.6f, 0.6f, 0.95f, 1.12f, -0.05f, 0.45f); break;
    case NogePreset::Dusk: look(1.05f, 1.15f, 0.85f, 0.8f, 1.4f, 160.0f, 0.4f, {0.98f, 0.80f, 0.66f}, 0.5f, 0.66f, 1.12f, 1.05f, 0.45f, 0.3f); break;
    case NogePreset::Night: look(1.25f, 0.35f, 0.5f, 0.85f, 0.8f, 120.0f, 0.45f, {0.42f, 0.50f, 0.68f}, 0.7f, 0.55f, 0.9f, 1.04f, -0.35f, 0.4f); break;
    default: break;
    }
}


class TerrainWorld;
class ExtrasWorld;
struct AssetBase;

struct Scene {
    std::string name = "Escena 3D Vacia";
    std::string sourcePath;
    std::string linkedBlendPath; // Original .blend path monitored for automatic Blender -> OGE live sync
    int64_t linkedBlendMtimeTicks = 0; // File modification timestamp when last imported/synced from .blend

    // Recommended camera framing in meters
    glm::vec3 cameraTarget{0.0f, 0.0f, 1.0f};
    float cameraDistance = 12.0f;
    float cameraYaw = -0.95f;
    float cameraPitch = 0.42f;

    TimelineState timeline;
    PegoGlobalSettings pegoGlobal;
    ZegoGlobalSettings zegoGlobal;
    Ps2RainSettings rain;
    OgreRenderSettings ogreSettings;
    NogeSettings noge;                       // Settings of the NOGE render engine
    TerrainSettings terrain;                    // Procedural terrain (Generadores Procedurales)
    CitySettings city;                          // Procedural city
    std::shared_ptr<const AssetBase> landBase;  // Assets from "Bases de Blender" (null: built-in style)
    std::shared_ptr<const AssetBase> cityBase;
    std::shared_ptr<const AssetBase> extrasBase; // Own weapons and adornments of Extras Animados (null: generated ones)
    std::shared_ptr<TerrainWorld> terrainWorld; // Live terrain and city, kept in step by SyncTerrain()
    std::vector<AnimExtra> animExtras;          // Weapons and magic of each animation (Extras Animados)
    std::shared_ptr<ExtrasWorld> extrasWorld;   // The ones that are on screen now
    bool fegoSimulationActive = true;
    ThirdPersonCameraConfig thirdPersonCamera;
    std::vector<MeshAsset> meshAssets;
    std::vector<CharacterAsset> characterAssets;
    std::vector<SceneObject> objects;
    std::vector<Cinematic> cinematics;
    int32_t startCinematicNumber = 0; // Cinematic that opens the game (0 = none)

    Cinematic* FindCinematic(int32_t number) {
        for (auto& c : cinematics) {
            if (c.number == number) return &c;
        }
        return nullptr;
    }

    const Cinematic* FindCinematic(int32_t number) const {
        for (const auto& c : cinematics) {
            if (c.number == number) return &c;
        }
        return nullptr;
    }

    CharacterAsset* FindCharacterAsset(uint32_t assetId) {
        for (auto& c : characterAssets) {
            if (c.id == assetId) return &c;
        }
        return nullptr;
    }

    const CharacterAsset* FindCharacterAsset(uint32_t assetId) const {
        for (const auto& c : characterAssets) {
            if (c.id == assetId) return &c;
        }
        return nullptr;
    }

    SceneObject* FindCharacterObject() {
        for (auto& obj : objects) {
            if (obj.shape == ShapeType::Character) return &obj;
        }
        return nullptr;
    }

    const SceneObject* FindCharacterObject() const {
        for (const auto& obj : objects) {
            if (obj.shape == ShapeType::Character) return &obj;
        }
        return nullptr;
    }

    SceneObject* FindNpcObject() {
        for (auto& obj : objects) {
            if (obj.shape == ShapeType::Npc) return &obj;
        }
        return nullptr;
    }

    const SceneObject* FindNpcObject() const {
        for (const auto& obj : objects) {
            if (obj.shape == ShapeType::Npc) return &obj;
        }
        return nullptr;
    }

    CharacterAsset* FindPlayableCharacterAsset() {
        if (const SceneObject* ch = FindCharacterObject()) {
            return FindCharacterAsset(ch->characterAssetId);
        }
        return nullptr;
    }

    const CharacterAsset* FindPlayableCharacterAsset() const {
        if (const SceneObject* ch = FindCharacterObject()) {
            return FindCharacterAsset(ch->characterAssetId);
        }
        return nullptr;
    }

    CharacterAsset* FindNpcCharacterAsset() {
        if (const SceneObject* npc = FindNpcObject()) {
            const uint32_t aid = (npc->npc.characterAssetId != 0) ? npc->npc.characterAssetId : npc->characterAssetId;
            return FindCharacterAsset(aid);
        }
        return nullptr;
    }

    const CharacterAsset* FindNpcCharacterAsset() const {
        if (const SceneObject* npc = FindNpcObject()) {
            const uint32_t aid = (npc->npc.characterAssetId != 0) ? npc->npc.characterAssetId : npc->characterAssetId;
            return FindCharacterAsset(aid);
        }
        return nullptr;
    }

    SceneObject* FindById(uint32_t id) {
        for (auto& obj : objects) {
            if (obj.id == id) return &obj;
        }
        return nullptr;
    }

    const SceneObject* FindById(uint32_t id) const {
        for (const auto& obj : objects) {
            if (obj.id == id) return &obj;
        }
        return nullptr;
    }

    uint32_t NextObjectId() const {
        uint32_t maxId = 0;
        for (const auto& obj : objects) {
            if (obj.id > maxId) maxId = obj.id;
        }
        return maxId + 1;
    }

    bool HasAnyLights() const {
        for (const auto& obj : objects) {
            if (obj.shape == ShapeType::Light) return true;
        }
        return false;
    }

    const MeshAsset* FindMeshAsset(uint32_t assetId) const {
        for (const auto& asset : meshAssets) {
            if (asset.id == assetId) return &asset;
        }
        return nullptr;
    }
};

} // namespace oge
