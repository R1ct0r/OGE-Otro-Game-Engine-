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

} // namespace oge
