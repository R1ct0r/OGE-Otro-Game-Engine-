#pragma once

#include "physics/physics_world.hpp"
#include "scene/scene.hpp"
#include <cstdint>
#include <memory>
#include <vector>

namespace oge {

/// Converts `rootObjId` (and all eligible child/sub-part descendants in its hierarchy)
/// into BOGE NVIDIA Blast destructibles, choosing the precise Voronoi preset by default.
/// Returns the number of converted scene objects.
int ConvertObjectHierarchyToBogeDestructible(
    Scene& scene,
    uint32_t rootObjId,
    BogeComplexityLevel complexity = BogeComplexityLevel::UltraVoronoi
);

/// Applies complexity preset defaults (`UltraVoronoi`, `Balanced`, `Fast`) to `BogeDestructibleData`.
void ApplyBogeComplexityPreset(BogeDestructibleData& data, BogeComplexityLevel level);

/// Returns human-readable display name for a CharacterAnimRole action.
std::string FormatCharacterActionLabel(CharacterAnimRole role);

/// BOGE: Destructible Physics Simulation powered by NVIDIA Blast (`NvBlast`, `NvBlastTk`,
/// `NvBlastExtAuthoring` Voronoi fracturing, `NvBlastExtDamageShaders`, and `NvBlastExtStressSolver`),
/// seamlessly integrated with PEGO / JoltPhysics rigid bodies.
class BogeBlastWorld {
public:
    BogeBlastWorld();
    ~BogeBlastWorld();

    BogeBlastWorld(const BogeBlastWorld&) = delete;
    BogeBlastWorld& operator=(const BogeBlastWorld&) = delete;

    /// Pre-fractures & caches Blast Voronoi authoring data for `obj` cleanly (also detects multi-island meshes).
    bool PrepareObjectAsset(const Scene& scene, SceneObject& obj);

    /// Rebuilds Blast TkFamilies, TkActors, StressSolvers, and Jolt rigid bodies inside `physics`.
    void BuildFromScene(Scene& scene, PhysicsWorld& physics);

    /// Clears all live runtime Blast families/actors and destroys managed Jolt bodies (if `physics` provided).
    void Clear(PhysicsWorld* physics = nullptr);

    /// Steps StressSolver, drains PEGO->BOGE collision impacts from Jolt, splits fractured Blast actors,
    /// spawns Dynamic Jolt debris chunks, and syncs `obj.boge.renderChunks`.
    void Step(Scene& scene, PhysicsWorld& physics, float dt);

    /// Applies Blast radial damage to a specific BOGE destructible object at `worldPoint`.
    bool ApplyDamageAtWorldPoint(
        Scene& scene,
        PhysicsWorld& physics,
        uint32_t targetObjId,
        const glm::vec3& worldPoint,
        const glm::vec3& impulseDir,
        float damageHealth,
        float radiusMeters,
        float scatterImpulse
    );

    /// Triggers BOGE destruction for a character action (`role` / `clipId`), using ranged raycast for
    /// `AimShoot` or melee/contact sweep around the character for close actions. Returns damaged object count.
    int TriggerCharacterActionDamage(
        Scene& scene,
        PhysicsWorld& physics,
        uint32_t characterObjId,
        const glm::vec3& charPos,
        const glm::vec3& rayOrigin,
        const glm::vec3& forwardDir,
        CharacterAnimRole role,
        uint32_t clipId = 0,
        float powerMultiplier = 1.0f,
        const glm::vec3& strikerVelocity = glm::vec3(0.0f),
        float strikerMassKg = 75.0f
    );

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace oge
