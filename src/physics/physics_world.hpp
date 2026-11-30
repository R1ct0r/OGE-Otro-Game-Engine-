#pragma once

#include "scene/scene.hpp"
#include <cstdint>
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
        bool jumpRequested,
        float jumpSpeed,
        bool crouched,
        float maxStepHeight,
        float deltaTimeSeconds
    );

    PegoCharacterState GetCharacterState(uint32_t objectId) const;

    /// Casts a ray against solid non-sensor scene colliders (for Foot IK, Wall Hand IK, 3rd-person camera spring-arm).
    RaycastHit RaycastScene(
        const Scene& scene,
        const glm::vec3& origin,
        const glm::vec3& dir,
        float maxDistance,
        uint32_t ignoreObjectId = 0
    ) const;

    /// Updates global gravity immediately without resetting active simulation state.
    void SetGravityZ(float gravityZ);

    /// Returns object IDs of Audio objects recently activated by Trigger volumes since last call.
    std::vector<uint32_t> ConsumeTriggeredAudioIds();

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
