#pragma once

#include "scene/scene.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace oge {

/// Applies a user-friendly PEGO physics preset to a SceneObject (setting physicsType,
/// physical properties, soft-body tuning, or constraint/motor configuration).
void ApplyPegoPreset(SceneObject& obj, PegoPreset preset);

/// Returns the world-space center of mass of `obj` (using mesh centroid for arbitrary meshes).
glm::vec3 ComputeObjectCenterOfMassWorld(const Scene& scene, const SceneObject& obj);

/// PEGO: Result of a scene physics raycast query.
struct RaycastHit {
    bool hit = false;
    float fraction = 1.0f;
    float distance = 0.0f;
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    uint32_t objectId = 0;
};

/// Live character physics state reported by Jolt CharacterVirtual.
struct PegoCharacterState {
    bool hasCharacter = false;
    bool grounded = false;
    bool onSteepGround = false;
    bool inWater = false;
    float waterSurfaceZ = 0.0f;
    float wadingDepth = 0.0f; // Water depth above the feet while walking in water too shallow to swim (0 = dry)
    float airtimeSeconds = 0.0f;
    glm::vec3 groundNormal{0.0f, 0.0f, 1.0f};
    glm::vec3 groundVelocity{0.0f};
    glm::vec3 linearVelocity{0.0f};
    float horizontalSpeed = 0.0f;
};

/// PEGO: OGE Physics Engine backed by JoltPhysics operating in strict Z-up metric units (m, kg, s).
class PhysicsWorld {
public:
    PhysicsWorld();
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    static bool InitializeEngineGlobals();
    static void ShutdownEngineGlobals();

    bool BuildFromScene(Scene& scene);
    void Clear();

    /// Steps physics using a fixed metric solver, processes triggers & soft bodies, and updates SceneObject transforms.
    void Step(Scene& scene, float deltaTimeSeconds);

    /// Steps a Jolt CharacterVirtual controller attached to a ShapeType::Character object.
    void StepCharacter(
        Scene& scene,
        SceneObject& charObj,
        const glm::vec3& desiredVelocityXY,
        bool jumpPressed,
        float jumpSpeed,
        bool crouched,
        float maxStepHeight,
        float deltaTimeSeconds
    );

    PegoCharacterState GetCharacterState(uint32_t objectId) const;
    /// True while the character uses its crouched capsule (it stays crouched under a low ceiling even
    /// after the crouch key is released, until there is room to stand up).
    bool IsCharacterCrouched(uint32_t objectId) const;

    /// Snaps a simulated Character/NPC controller cleanly onto solid terrain below/under-penetration,
    /// preventing thin TriangleMesh floor pass-through on spawn or manual placement.
    bool SnapCharacterToGround(
        uint32_t objectId,
        Scene& scene,
        float probeUpMeters = 2.2f,
        float probeDownMeters = 4.5f
    );

    /// Places a character controller somewhere else, standing still (cinematics).
    void TeleportCharacter(uint32_t objectId, const glm::vec3& position);

    /// Casts a ray against solid non-sensor scene colliders (for Foot IK, Wall Hand IK, 3rd-person camera spring-arm).
    RaycastHit RaycastScene(
        const Scene& scene,
        const glm::vec3& origin,
        const glm::vec3& dir,
        float maxDistance,
        uint32_t ignoreObjectId = 0
    ) const;

    /// Sweeps a sphere against solid non-sensor scene colliders (for precomputing BOGE debris trajectories).
    RaycastHit SweepSphereScene(
        const Scene& scene,
        const glm::vec3& origin,
        float radiusMeters,
        const glm::vec3& dir,
        float maxDistance,
        uint32_t ignoreObjectId = 0
    ) const;

    /// Updates global gravity immediately without resetting active simulation state.
    void SetGravityZ(float gravityZ);

    struct TriggeredAudioEvent {
        uint32_t triggerObjectId = 0;
        uint32_t targetAudioObjectId = 0;
    };

    /// Collision impact reported by JoltPhysics involving a BOGE destructible body.
    struct BogeCollisionImpact {
        uint32_t bogeObjId = 0;
        uint32_t bogeBodyRaw = 0;
        uint32_t otherBodyRaw = 0;
        glm::vec3 worldPoint{0.0f};
        glm::vec3 worldNormal{0.0f, 0.0f, 1.0f};
        float impactImpulse = 0.0f;
        glm::vec3 strikerRelativeVel{0.0f};
        float otherMassKg = 0.0f;
    };

    struct BakedDebrisSpec {
        uint32_t chunkIndex = 0;
        uint64_t userToken = 0;
        std::vector<glm::vec3> hullPointsLocal;
        glm::vec3 fallbackHalfExtents{0.15f};
        glm::vec3 worldPos{0.0f};
        glm::quat worldRot{1.0f, 0.0f, 0.0f, 0.0f};
        float massKg = 5.0f;
        float friction = 0.6f;
        float restitution = 0.15f;
        glm::vec3 initialVel{0.0f};
        glm::vec3 initialAngVel{0.0f};
        glm::vec3 impulseWorld{0.0f};
        glm::vec3 impulseWorldPoint{0.0f};
        bool canSecondaryFracture = false;
        float secondaryThresholdNs = 7.5f;
    };

    struct BakedDebrisPoseFrame {
        float timeSec = 0.0f;
        glm::vec3 pos{0.0f};
        glm::quat rot{1.0f, 0.0f, 0.0f, 0.0f};
    };

    struct BakedDebrisTrajectoryResult {
        std::vector<BakedDebrisPoseFrame> frames;
        float startTimeSec = 0.0f;
        float restTimeSec = 0.0f;
        float endTimeSec = 0.0f;
        bool didSplit = false;
    };

    struct BakedStrikerProxySpec {
        bool active = false;
        bool isCapsule = false;
        bool isKinematic = true;
        uint32_t sourceBodyRaw = 0xFFFFFFFFu;
        glm::vec3 worldPos{0.0f};
        glm::quat worldRot{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3 velocity{0.0f};
        float capsuleRadius = 0.35f;
        float capsuleHalfHeight = 0.55f;
        float massKg = 75.0f;
        float activeDurationSec = 0.36f;
    };

    using OfflineFractureCallback = std::function<bool(
        size_t entryIdx,
        uint64_t userToken,
        const glm::vec3& impactWorldPt,
        const glm::vec3& impactNormal,
        float impactImpulseNs,
        const glm::vec3& otherVel,
        bool hitByStriker,
        const glm::vec3& curPos,
        const glm::quat& curRot,
        const glm::vec3& curLinVel,
        const glm::vec3& curAngVel,
        float timeSec,
        std::vector<BakedDebrisSpec>& outChildSpecs
    )>;

    /// Returns object IDs of Audio objects recently activated by Trigger volumes since last call.
    std::vector<uint32_t> ConsumeTriggeredAudioIds();

    /// Returns (triggerObjectId, targetAudioObjectId) events fired by TriggerAudio volumes since last call.
    std::vector<TriggeredAudioEvent> ConsumeTriggeredAudioEvents();

    /// Creates a Jolt rigid body managed externally (e.g., by BogeBlastWorld for destructible actors/chunks).
    uint32_t CreateManagedBodyForObject(const Scene& scene, const SceneObject& obj, bool registerAsBogeBody);
    uint32_t CreateManagedRigidBody(
        uint32_t ownerObjId,
        bool registerAsBogeBody,
        const std::vector<glm::vec3>& convexPointsLocal,
        const glm::vec3& fallbackHalfExtents,
        const glm::vec3& worldPos,
        const glm::quat& worldRot,
        bool isDynamic,
        float massKg,
        float friction,
        float restitution,
        const glm::vec3& initialVel = glm::vec3(0.0f),
        const glm::vec3& initialAngVel = glm::vec3(0.0f),
        const std::vector<MeshVertex>* exactStaticMeshTris = nullptr
    );
    void DestroyManagedRigidBody(uint32_t bodyRaw);
    bool GetManagedRigidBodyTransform(
        uint32_t bodyRaw,
        glm::vec3& outPos,
        glm::quat& outRot,
        glm::vec3* outLinVel = nullptr,
        glm::vec3* outAngVel = nullptr
    ) const;
    void ApplyManagedRigidBodyImpulse(uint32_t bodyRaw, const glm::vec3& linearImpulse, const glm::vec3& worldPoint);
    void ApplyStrikerBreakthroughVelocity(uint32_t bodyRaw, const glm::vec3& preImpactVel, float keepFraction);
    bool BakeRigidDebrisTrajectories(
        const Scene& scene,
        uint32_t brokenObjId,
        uint32_t ignoreDynamicStrikerBodyRaw,
        const BakedStrikerProxySpec& strikerProxy,
        std::vector<BakedDebrisSpec>& inOutSpecs,
        std::vector<BakedDebrisTrajectoryResult>& outResults,
        const OfflineFractureCallback& fractureCb = {},
        float maxDurationSec = 4.2f
    ) const;
    std::vector<BogeCollisionImpact> ConsumeBogeCollisionImpacts();

    double ElapsedSimulationTime() const { return simulationTime_; }
    int ActiveBodyCount() const { return bodyCount_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    double simulationTime_ = 0.0;
    float accumulator_ = 0.0f;
    int bodyCount_ = 0;
};

} // namespace oge
