#pragma once

#include "render/renderer.hpp"
#include "scene/scene.hpp"
#include <glm/glm.hpp>
#include <vector>

namespace oge {

struct GrassRenderTuft {
    glm::vec3 worldPos{0.0f};
    float heightMeters = 0.4f;
    float widthMeters = 0.08f;
    float yawRad = 0.0f;
    float tint = 0.5f;
};

/// Measures 3D mesh dimensions and surface area to choose safe, balanced PS2 grass height & density defaults.
void MeasureMeshForGrass(const Scene& scene, SceneObject& meshObj);

/// Paints or erases grass coverage inside the 2D local paint mask around `localHit`.
void PaintGrassZone(
    const Scene& scene,
    SceneObject& meshObj,
    const glm::vec3& localHit,
    float radiusMeters,
    float targetValue
);

/// Rebuilds spatial grass clusters and caches interior solid-volume occlusion flags.
void RebuildGrassClusters(const Scene& scene, const SceneObject& meshObj);

/// Filters grass tufts by painted mask, interior object volumes, frustum, and behind-object occlusion (with safety margin).
void CollectVisibleGrassTufts(
    const Scene& scene,
    const SceneObject& meshObj,
    const glm::vec3& cameraPos,
    const FrustumPlanes* frustum,
    bool forceRebuildInterior,
    std::vector<GrassRenderTuft>& outTufts,
    int* outCulledTufts = nullptr
);

/// Max number of objects that bend grass at once (shader uniform array size).
inline constexpr int kMaxGrassPushers = 8;

/// Interactive grass: gathers what pushes grass aside (player character, NPCs and dynamic physics bodies),
/// nearest to the camera first. Each entry: xyz = bottom/feet point in world space, w = push radius (m).
void CollectGrassPushers(const Scene& scene, const glm::vec3& cameraPos, std::vector<glm::vec4>& outPushers);

/// CPU mirror of the grass shader bend (used by tests and kept identical to kGrassVertexShader):
/// world-space offset added to a blade point at normalized height `heightFrac` (0 root .. 1 tip).
glm::vec3 ComputeGrassPushOffset(const glm::vec3& tuftBase, float tuftHeight, float heightFrac,
                                 const std::vector<glm::vec4>& pushers);

} // namespace oge
