#pragma once

#include "physics/physics_world.hpp"
#include "scene/scene.hpp"
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace oge {

/// Applies PS2-era presets to a FEGO fluid object (Water, Lava, Viscous Oil, Toxic Acid).
void ApplyFegoPreset(FegoFluidData& data, FegoPs2Preset preset);

/// Real-time 2.5D cellular height-field fluid solver inspired by Cell Fluids, tuned for PS2 budgets.
class FegoFluidWorld {
public:
    void BuildFromScene(Scene& scene, const PhysicsWorld* physics);
    void Clear();

    /// Advances active FEGO fluid containers, inflows, outflows, dynamic effectors, foam, and PS2 splashes.
    void Step(Scene& scene, const PhysicsWorld* physics, float dt, float elapsedSeconds);

private:
    struct SplashParticle {
        glm::vec3 localPos{0.0f};
        glm::vec3 vel{0.0f};
        float life = 0.0f;
    };

    struct ContainerSim {
        uint32_t objectId = 0;
        int nx = 0;
        int ny = 0;
        float cellW = 0.25f;
        float cellH = 0.25f;
        float baseZ = 0.0f;
        float maxDepth = 4.0f;

        std::vector<float> groundH;  // Local ground/obstacle surface above baseZ [0..maxDepth]
        std::vector<float> depth;    // Water column depth >= 0
        std::vector<float> fluxR;    // Virtual pipe outflow +X
        std::vector<float> fluxL;    // Virtual pipe outflow -X
        std::vector<float> fluxU;    // Virtual pipe outflow +Y
        std::vector<float> fluxD;    // Virtual pipe outflow -Y
        std::vector<float> velX;     // Smoothed velocity X for foam & splashes
        std::vector<float> velY;     // Smoothed velocity Y for foam & splashes
        std::vector<float> foam;     // [0..1] per cell
        std::vector<SplashParticle> splashes;
        std::unordered_map<uint32_t, glm::vec3> prevBodyPositions;
        uint32_t rngState = 1337u;
    };

    void InitContainerFromScene(const Scene& scene, SceneObject& containerObj, const PhysicsWorld* physics);
    void RebuildRenderMesh(SceneObject& containerObj, const ContainerSim& sim, float elapsedSeconds) const;

    std::unordered_map<uint32_t, ContainerSim> containers_;
};

} // namespace oge
