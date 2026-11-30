#pragma once

#include "character/als_animator.hpp"
#include "character/character_data.hpp"
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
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
    Fluid = 11      // FEGO Real-Time PS2 Fluid Domain / Inflow / Outflow / Initial / Effector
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
    std::vector<glm::vec3> curveSegments;  // Line segment pairs (v0, v1, ...) for ShapeType::Curve
    std::vector<glm::vec3> curvePath;      // Ordered path points for FollowPath constraint
    bool curveClosed = false;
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
    InteractCharacter = 7  // Interactable event/animation trigger (F key)
};

struct TriggerData {
    TriggerActionType action = TriggerActionType::DetectOnly;
    float strength = 8.5f;
    uint32_t targetAudioObjectId = 0;
    uint32_t targetObjectId = 0;     // Animated / target object activated on Interact (F)
    bool togglePlayOnInteract = true;
    bool triggeredByInteract = false;
    int activeOverlapCount = 0;      // Runtime telemetry (not persisted)
    std::string lastEnteredName;     // Runtime telemetry (not persisted)
};

enum class AudioSpatialMode : uint8_t {
    General = 0,   // Global non-attenuated, ignores obstacles & distance
    Localized = 1  // 3D distance attenuation + mesh raycast occlusion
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
    bool playOnTriggerOnly = false;
    float effectiveGain = 0.0f;      // Runtime telemetry
    int occludingHits = 0;           // Runtime telemetry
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

    // Live runtime telemetry (not serialized)
    int gridCellsX = 0;
    int gridCellsY = 0;
    bool resetRequested = false;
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
    uint32_t materialId = 1; // OGRE material graph ID (1 = default/shared or per-object assigned)
    uint32_t characterAssetId = 0;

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

    // Runtime physics handle (JPH::BodyID::cInvalidBodyID = 0xFFFFFFFF)
    uint32_t physicsBodyId = 0xFFFFFFFFu;
    std::vector<MeshVertex> softBodyDeformedVertices; // Live deformed mesh for SoftBody rendering
    std::vector<SkinnedRenderVertex> skinnedCharacterVertices; // Live deformed mesh for Character rendering
    std::vector<FegoFluidRenderVertex> fluidRenderVertices;    // Live simulated PS2 FEGO fluid surface triangles
    std::vector<glm::vec3> fluidSplashPoints;                  // Live FEGO splash droplets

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
            shape == ShapeType::Empty || shape == ShapeType::Character || shape == ShapeType::Fluid) {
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

struct Scene {
    std::string name = "Escena 3D Vacia";
    std::string sourcePath;

    // Recommended camera framing in meters
    glm::vec3 cameraTarget{0.0f, 0.0f, 1.0f};
    float cameraDistance = 12.0f;
    float cameraYaw = -0.95f;
    float cameraPitch = 0.42f;

    TimelineState timeline;
    PegoGlobalSettings pegoGlobal;
    Ps2RainSettings rain;
    bool fegoSimulationActive = true;
    ThirdPersonCameraConfig thirdPersonCamera;
    std::vector<MeshAsset> meshAssets;
    std::vector<CharacterAsset> characterAssets;
    std::vector<SceneObject> objects;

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
