#include "environment/env_systems.hpp"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <unordered_map>

namespace oge {

namespace {

constexpr float kTwoPi = 6.28318530718f;
constexpr int kMaxTuftsPerMesh = 24000;

float Hash01(uint32_t seed) {
    seed ^= seed >> 16;
    seed *= 0x7feb352du;
    seed ^= seed >> 15;
    seed *= 0x846ca68bu;
    seed ^= seed >> 16;
    return static_cast<float>(seed & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

glm::mat4 ComputeObjectWorldMatrix(const SceneObject& obj) {
    return glm::translate(glm::mat4(1.0f), obj.position) *
           glm::mat4_cast(glm::normalize(obj.rotation)) *
           glm::scale(glm::mat4(1.0f), obj.scale);
}

struct SolidOccluderObb {
    uint32_t objectId = 0;
    glm::vec3 worldCenter{0.0f};
    float worldRadius = 1.0f;
    glm::mat4 invWorldCore{1.0f}; // Maps world point -> unit box [-1..1]^3 (after safety inset)
    glm::vec3 halfExtents{0.5f};
    bool isSphere = false;
    float sphereRadius = 0.5f;
};

void GatherSolidOccluders(
    const Scene& scene,
    uint32_t ownerObjectId,
    float safetyInsetMeters,
    std::vector<SolidOccluderObb>& outOccluders
) {
    outOccluders.clear();
    const float inset = std::clamp(safetyInsetMeters * 0.45f, 0.05f, 1.5f);

    for (const auto& other : scene.objects) {
        if (other.id == ownerObjectId) continue;
        if (other.shape != ShapeType::Box &&
            other.shape != ShapeType::Sphere &&
            other.shape != ShapeType::Cylinder &&
            other.shape != ShapeType::Capsule &&
            other.shape != ShapeType::Mesh) {
            continue;
        }
        if (other.pegoType == PegoPhysicsType::WaterVolume) continue;

        const glm::vec3 absScale = glm::max(glm::abs(other.scale), glm::vec3(0.01f));
        const glm::mat4 rotMat = glm::mat4_cast(glm::normalize(other.rotation));

        if (other.shape == ShapeType::Mesh && !other.instanceFrames.empty()) {
            const InstanceFrame* iframe = other.FindInstanceFrame(other.evaluatedFrame);
            const MeshAsset* proto = iframe ? scene.FindMeshAsset(iframe->prototypeAssetId) : nullptr;
            if (iframe && proto) {
                const glm::vec3 pCenter = (proto->boundsMin + proto->boundsMax) * 0.5f;
                const glm::vec3 pHalf = (proto->boundsMax - proto->boundsMin) * 0.5f;
                const glm::mat4 parentXform = ComputeObjectWorldMatrix(other);
                for (const glm::mat4& rawM : iframe->transforms) {
                    const glm::mat4 full = parentXform * rawM;
                    glm::vec3 sxVec(glm::length(glm::vec3(full[0])), glm::length(glm::vec3(full[1])), glm::length(glm::vec3(full[2])));
                    sxVec = glm::max(sxVec, glm::vec3(0.01f));
                    const glm::vec3 c0 = glm::vec3(full[0]) / sxVec.x;
                    const glm::vec3 c1 = glm::vec3(full[1]) / sxVec.y;
                    const glm::vec3 c2 = glm::vec3(full[2]) / sxVec.z;
                    const glm::vec3 hx = pHalf * sxVec;
                    const glm::vec3 effHx = glm::max(hx - glm::vec3(inset), glm::vec3(0.02f));
                    const glm::mat4 r(glm::vec4(c0, 0), glm::vec4(c1, 0), glm::vec4(c2, 0), glm::vec4(0, 0, 0, 1));
                    const glm::vec3 wc = glm::vec3(full * glm::vec4(pCenter, 1.0f));
                    const glm::mat4 coreM = glm::translate(glm::mat4(1.0f), wc) * r * glm::scale(glm::mat4(1.0f), effHx);
                    SolidOccluderObb occ;
                    occ.objectId = other.id;
                    occ.worldCenter = wc;
                    occ.worldRadius = glm::length(hx);
                    occ.halfExtents = hx;
                    occ.invWorldCore = glm::inverse(coreM);
                    outOccluders.push_back(occ);
                }
            }
            continue;
        }

        glm::vec3 localCenter(0.0f);
        glm::vec3 hx(0.5f);
        if (other.shape == ShapeType::Mesh) {
            uint32_t aid = other.meshAssetId;
            if (const MeshFrame* mf = other.FindMeshFrame(other.evaluatedFrame)) aid = mf->meshAssetId;
            const MeshAsset* asset = scene.FindMeshAsset(aid);
            if (!asset || asset->vertices.size() < 3) continue;
            localCenter = (asset->boundsMin + asset->boundsMax) * 0.5f * absScale;
            hx = glm::max((asset->boundsMax - asset->boundsMin) * 0.5f * absScale, glm::vec3(0.05f));
        } else {
            hx = glm::max(glm::abs(other.halfExtents) * absScale, glm::vec3(0.05f));
        }

        const glm::vec3 wc = other.position + glm::mat3(rotMat) * localCenter;
        const glm::vec3 effHx = glm::max(hx - glm::vec3(inset), glm::vec3(0.02f));
        const glm::mat4 coreM = glm::translate(glm::mat4(1.0f), wc) * rotMat * glm::scale(glm::mat4(1.0f), effHx);

        SolidOccluderObb occ;
        occ.objectId = other.id;
        occ.worldCenter = wc;
        occ.worldRadius = glm::length(hx);
        occ.halfExtents = hx;
        occ.isSphere = (other.shape == ShapeType::Sphere);
        occ.sphereRadius = std::max(hx.x - inset * 0.5f, 0.02f);
        occ.invWorldCore = glm::inverse(coreM);
        outOccluders.push_back(occ);
    }
}

bool IsPointInsideSolidOccluders(const glm::vec3& worldPos, const std::vector<SolidOccluderObb>& occluders) {
    for (const auto& occ : occluders) {
        const glm::vec3 d = worldPos - occ.worldCenter;
        if (glm::dot(d, d) > occ.worldRadius * occ.worldRadius) continue;
        if (occ.isSphere) {
            if (glm::length(d) <= occ.sphereRadius) return true;
        } else {
            const glm::vec3 u = glm::vec3(occ.invWorldCore * glm::vec4(worldPos, 1.0f));
            // Check unit box [-1..1]^3, allowing slight bottom intersection so grass under ground-resting rocks gets culled cleanly
            if (std::abs(u.x) <= 1.0f && std::abs(u.y) <= 1.0f && u.z >= -1.25f && u.z <= 1.0f) {
                return true;
            }
        }
    }
    return false;
}

bool SegmentIntersectsUnitBox(const glm::vec3& p0, const glm::vec3& p1) {
    const glm::vec3 d = p1 - p0;
    float tmin = 0.0f;
    float tmax = 1.0f;
    for (int i = 0; i < 3; ++i) {
        if (std::abs(d[i]) < 1e-6f) {
            if (p0[i] < -1.0f || p0[i] > 1.0f) return false;
        } else {
            const float invD = 1.0f / d[i];
            float t1 = (-1.0f - p0[i]) * invD;
            float t2 = (1.0f - p0[i]) * invD;
            if (t1 > t2) std::swap(t1, t2);
            tmin = std::max(tmin, t1);
            tmax = std::min(tmax, t2);
            if (tmin > tmax) return false;
        }
    }
    return tmin > 0.005f && tmin < 0.995f;
}

bool IsClusterOccludedByOccluders(
    const glm::vec3& camPos,
    const glm::vec3& clusterCenter,
    float clusterRadius,
    float safetyMargin,
    const std::vector<SolidOccluderObb>& occluders
) {
    const float distToCluster = glm::length(clusterCenter - camPos);
    if (distToCluster <= clusterRadius + safetyMargin + 0.5f) {
        return false; // Camera very close to cluster -> never cull
    }

    const glm::vec3 viewDir = (clusterCenter - camPos) / distToCluster;
    const glm::vec3 upRef = (std::abs(viewDir.z) < 0.92f) ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
    const glm::vec3 right = glm::normalize(glm::cross(viewDir, upRef));
    const glm::vec3 up = glm::normalize(glm::cross(right, viewDir));
    const float span = clusterRadius + safetyMargin;

    const glm::vec3 samples[5] = {
        clusterCenter,
        clusterCenter + right * span + up * span,
        clusterCenter - right * span + up * span,
        clusterCenter + right * span - up * span,
        clusterCenter - right * span - up * span
    };

    for (const auto& occ : occluders) {
        // Small objects cannot hide a cluster completely cleanly without risk of popping
        if (occ.worldRadius < 0.75f) continue;
        const float distToOcc = glm::length(occ.worldCenter - camPos);
        if (distToOcc >= distToCluster) continue;

        bool allBlocked = true;
        for (const glm::vec3& pt : samples) {
            const glm::vec3 lp0 = glm::vec3(occ.invWorldCore * glm::vec4(camPos, 1.0f));
            const glm::vec3 lp1 = glm::vec3(occ.invWorldCore * glm::vec4(pt, 1.0f));
            if (!SegmentIntersectsUnitBox(lp0, lp1)) {
                allBlocked = false;
                break;
            }
        }
        if (allBlocked) {
            return true;
        }
    }
    return false;
}

float SamplePaintMask(const GrassSystemData& g, const glm::vec2& localXY) {
    const int res = GrassSystemData::kPaintGridRes;
    if (g.paintMask.size() != static_cast<size_t>(res * res)) return 0.0f;

    const glm::vec2 span = glm::max(g.boundsMaxXY - g.boundsMinXY, glm::vec2(1e-4f));
    const glm::vec2 uv = glm::clamp((localXY - g.boundsMinXY) / span, glm::vec2(0.0f), glm::vec2(0.9999f));
    const float fx = uv.x * static_cast<float>(res - 1);
    const float fy = uv.y * static_cast<float>(res - 1);
    const int x0 = std::clamp(static_cast<int>(fx), 0, res - 1);
    const int y0 = std::clamp(static_cast<int>(fy), 0, res - 1);
    const int x1 = std::min(x0 + 1, res - 1);
    const int y1 = std::min(y0 + 1, res - 1);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);

    const float v00 = g.paintMask[static_cast<size_t>(y0 * res + x0)];
    const float v10 = g.paintMask[static_cast<size_t>(y0 * res + x1)];
    const float v01 = g.paintMask[static_cast<size_t>(y1 * res + x0)];
    const float v11 = g.paintMask[static_cast<size_t>(y1 * res + x1)];
    return glm::mix(glm::mix(v00, v10, tx), glm::mix(v01, v11, tx), ty);
}

/// Hash of the transforms of every non-dynamic object that can hide grass (and of the grass mesh itself).
/// Dynamic bodies are left out on purpose: they move every frame in play and only push grass aside.
uint64_t ComputeGrassOccluderSignature(const Scene& scene, const SceneObject& meshObj) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](int64_t v) {
        h ^= static_cast<uint64_t>(v);
        h *= 1099511628211ull;
    };
    auto mixVec = [&](const glm::vec3& v, float q) {
        mix(static_cast<int64_t>(std::lround(v.x * q)));
        mix(static_cast<int64_t>(std::lround(v.y * q)));
        mix(static_cast<int64_t>(std::lround(v.z * q)));
    };
    for (const auto& o : scene.objects) {
        const bool self = (o.id == meshObj.id);
        if (!self) {
            if (o.shape != ShapeType::Box && o.shape != ShapeType::Sphere && o.shape != ShapeType::Cylinder &&
                o.shape != ShapeType::Capsule && o.shape != ShapeType::Mesh) continue;
            if (o.pegoType == PegoPhysicsType::WaterVolume) continue;
            if (o.physicsEnabled && o.motion == MotionType::Dynamic) continue;
        }
        mix(static_cast<int64_t>(o.id));
        mix(static_cast<int64_t>(o.shape));
        mixVec(o.position, 100.0f);
        mixVec(o.scale, 1000.0f);
        mixVec(o.halfExtents, 1000.0f);
        mix(static_cast<int64_t>(std::lround(o.rotation.x * 1000.0f)));
        mix(static_cast<int64_t>(std::lround(o.rotation.y * 1000.0f)));
        mix(static_cast<int64_t>(std::lround(o.rotation.z * 1000.0f)));
        mix(static_cast<int64_t>(std::lround(o.rotation.w * 1000.0f)));
        mix(static_cast<int64_t>(o.meshAssetId));
    }
    return h;
}

/// Recomputes only the "inside a solid object" flags of existing tufts (no regeneration), testing each
/// cluster only against the objects that overlap it.
void RefreshGrassInteriorFlags(const Scene& scene, const SceneObject& meshObj) {
    const GrassSystemData& g = meshObj.grass;
    std::vector<SolidOccluderObb> occluders;
    GatherSolidOccluders(scene, meshObj.id, 0.12f, occluders);
    const glm::mat4 worldMat = ComputeObjectWorldMatrix(meshObj);
    std::vector<SolidOccluderObb> nearOcc;
    for (auto& cl : g.clusters) {
        const glm::vec3 cWorld = glm::vec3(worldMat * glm::vec4(cl.localCenter, 1.0f));
        nearOcc.clear();
        for (const auto& occ : occluders) {
            if (glm::length(occ.worldCenter - cWorld) <= occ.worldRadius + cl.boundsRadius) nearOcc.push_back(occ);
        }
        for (auto& t : cl.tufts) {
            t.insideSolidVolume = !nearOcc.empty() &&
                IsPointInsideSolidOccluders(glm::vec3(worldMat * glm::vec4(t.localPos, 1.0f)), nearOcc);
        }
    }
}

} // namespace

void MeasureMeshForGrass(const Scene& scene, SceneObject& meshObj) {
    if (meshObj.shape != ShapeType::Mesh) return;
    const MeshAsset* asset = scene.FindMeshAsset(meshObj.meshAssetId);
    if (!asset || asset->vertices.size() < 3) return;

    const glm::vec3 absScale = glm::max(glm::abs(meshObj.scale), glm::vec3(0.01f));
    const glm::vec3 dims = glm::max((asset->boundsMax - asset->boundsMin) * absScale, glm::vec3(0.1f));

    double upAreaSqM = 0.0;
    const glm::mat3 normRot = glm::mat3_cast(glm::normalize(meshObj.rotation));
    for (size_t i = 0; i + 2 < asset->vertices.size(); i += 3) {
        const glm::vec3 p0 = asset->vertices[i].position * absScale;
        const glm::vec3 p1 = asset->vertices[i + 1].position * absScale;
        const glm::vec3 p2 = asset->vertices[i + 2].position * absScale;
        const glm::vec3 crossP = glm::cross(p1 - p0, p2 - p0);
        const float doubleArea = glm::length(crossP);
        if (doubleArea > 1e-6f) {
            const glm::vec3 wNorm = normRot * (crossP / doubleArea);
            if (wNorm.z > 0.35f) {
                upAreaSqM += 0.5 * static_cast<double>(doubleArea);
            }
        }
    }
    const float safeArea = std::max(static_cast<float>(upAreaSqM), dims.x * dims.y * 0.25f);
    const float effArea = std::max(safeArea, 1.0f);

    GrassSystemData& g = meshObj.grass;
    g.boundsMinXY = glm::vec2(asset->boundsMin.x, asset->boundsMin.y);
    g.boundsMaxXY = glm::vec2(asset->boundsMax.x, asset->boundsMax.y);
    g.measuredDimensionsMeters = dims;
    g.measuredSurfaceAreaSqM = safeArea;

    // Performance-safe lush PS2 target: ~16000 multi-blade clumps max by default (75,000+ blades in 1 instanced draw)
    g.suggestedHeightMeters = std::clamp(0.32f + std::sqrt(effArea) * 0.012f, 0.28f, 0.70f);
    g.suggestedDensityPerSqM = std::clamp(16000.0f / effArea, 18.0f, 80.0f);

    if (!g.enabled) {
        g.heightMeters = g.suggestedHeightMeters;
        g.densityPerSqM = g.suggestedDensityPerSqM;
        g.bladeWidthMeters = std::clamp(g.heightMeters * 0.34f, 0.09f, 0.24f);
        g.brushRadiusMeters = std::clamp(std::max(dims.x, dims.y) * 0.08f, 0.6f, 4.0f);
    }

    const size_t maskLen = static_cast<size_t>(GrassSystemData::kPaintGridRes * GrassSystemData::kPaintGridRes);
    if (g.paintMask.size() != maskLen) {
        g.paintMask.assign(maskLen, 0.0f);
    }
    g.enabled = true;
    g.rebuildDirty = true;
}

void PaintGrassZone(
    const Scene& /*scene*/,
    SceneObject& meshObj,
    const glm::vec3& localHit,
    float radiusMeters,
    float targetValue
) {
    GrassSystemData& g = meshObj.grass;
    if (!g.enabled) return;

    const int res = GrassSystemData::kPaintGridRes;
    if (g.paintMask.size() != static_cast<size_t>(res * res)) {
        g.paintMask.assign(static_cast<size_t>(res * res), 0.0f);
    }

    const glm::vec2 absScaleXY = glm::max(glm::vec2(std::abs(meshObj.scale.x), std::abs(meshObj.scale.y)), glm::vec2(0.01f));
    const glm::vec2 localRadius = glm::vec2(std::max(radiusMeters, 0.15f)) / absScaleXY;
    const glm::vec2 span = glm::max(g.boundsMaxXY - g.boundsMinXY, glm::vec2(1e-4f));

    for (int y = 0; y < res; ++y) {
        const float ty = static_cast<float>(y) / static_cast<float>(res - 1);
        const float ly = g.boundsMinXY.y + ty * span.y;
        const float dyNorm = (ly - localHit.y) / localRadius.y;
        if (std::abs(dyNorm) > 1.0f) continue;

        for (int x = 0; x < res; ++x) {
            const float tx = static_cast<float>(x) / static_cast<float>(res - 1);
            const float lx = g.boundsMinXY.x + tx * span.x;
            const float dxNorm = (lx - localHit.x) / localRadius.x;
            const float dist = std::sqrt(dxNorm * dxNorm + dyNorm * dyNorm);
            if (dist <= 1.0f) {
                const float brushWeight = (dist < 0.65f) ? 1.0f : (1.0f - (dist - 0.65f) / 0.35f);
                float& cell = g.paintMask[static_cast<size_t>(y * res + x)];
                if (targetValue >= 0.5f) {
                    cell = std::max(cell, brushWeight);
                } else {
                    cell = std::max(0.0f, cell * (1.0f - brushWeight));
                }
            }
        }
    }
    g.rebuildDirty = true;
}

void RebuildGrassClusters(const Scene& scene, const SceneObject& meshObj) {
    const GrassSystemData& g = meshObj.grass;
    g.clusters.clear();
    g.totalTuftCount = 0;
    g.rebuildDirty = false;
    if (!g.enabled || meshObj.shape != ShapeType::Mesh) return;

    const MeshAsset* asset = scene.FindMeshAsset(meshObj.meshAssetId);
    if (!asset || asset->vertices.size() < 3) return;

    const glm::mat4 worldMat = ComputeObjectWorldMatrix(meshObj);
    const glm::mat3 worldNormMat = glm::mat3_cast(glm::normalize(meshObj.rotation));
    const glm::vec3 absScale = glm::max(glm::abs(meshObj.scale), glm::vec3(0.01f));

    std::vector<SolidOccluderObb> occluders;
    if (g.objectCullingEnabled) {
        GatherSolidOccluders(scene, meshObj.id, 0.12f, occluders);
    }

    // Count upward surface area & track how much paint exists to cap total tuft budget dynamically
    float paintedAreaApprox = 0.0f;
    struct UpTri {
        size_t idx0 = 0;
        float area = 0.0f;
        glm::vec3 nLocal{0, 0, 1};
    };
    std::vector<UpTri> upTris;
    upTris.reserve(asset->vertices.size() / 3);

    for (size_t i = 0; i + 2 < asset->vertices.size(); i += 3) {
        const glm::vec3 a = asset->vertices[i].position * absScale;
        const glm::vec3 b = asset->vertices[i + 1].position * absScale;
        const glm::vec3 c = asset->vertices[i + 2].position * absScale;
        const glm::vec3 crossP = glm::cross(b - a, c - a);
        const float dblA = glm::length(crossP);
        if (dblA <= 1e-6f) continue;
        const glm::vec3 nW = worldNormMat * (crossP / dblA);
        if (nW.z > 0.35f) {
            const float triArea = 0.5f * dblA;
            const glm::vec3 centroid = (asset->vertices[i].position + asset->vertices[i + 1].position + asset->vertices[i + 2].position) / 3.0f;
            if (SamplePaintMask(g, glm::vec2(centroid.x, centroid.y)) > 0.05f) {
                paintedAreaApprox += triArea;
            }
            upTris.push_back({i, triArea, crossP / dblA});
        }
    }
    if (upTris.empty()) return;

    float effectiveDensity = std::max(g.densityPerSqM, 0.5f);
    if (paintedAreaApprox > 0.1f && paintedAreaApprox * effectiveDensity > static_cast<float>(kMaxTuftsPerMesh)) {
        effectiveDensity = static_cast<float>(kMaxTuftsPerMesh) / paintedAreaApprox;
    }

    constexpr float kClusterSize = 2.5f;
    std::unordered_map<uint64_t, size_t> clusterMap;

    for (const UpTri& tri : upTris) {
        const glm::vec3 v0 = asset->vertices[tri.idx0].position;
        const glm::vec3 v1 = asset->vertices[tri.idx0 + 1].position;
        const glm::vec3 v2 = asset->vertices[tri.idx0 + 2].position;

        const float exactCount = tri.area * effectiveDensity;
        const uint32_t seedBase = static_cast<uint32_t>(tri.idx0 * 2654435761u + 17u);
        const int sampleCount = static_cast<int>(exactCount) + (Hash01(seedBase) < (exactCount - std::floor(exactCount)) ? 1 : 0);

        for (int s = 0; s < sampleCount; ++s) {
            if (g.totalTuftCount >= kMaxTuftsPerMesh) break;

            const uint32_t sd = seedBase + static_cast<uint32_t>(s) * 747796405u;
            float r1 = Hash01(sd + 1u);
            float r2 = Hash01(sd + 2u);
            if (r1 + r2 > 1.0f) {
                r1 = 1.0f - r1;
                r2 = 1.0f - r2;
            }
            const float r0 = 1.0f - r1 - r2;
            const glm::vec3 localP = v0 * r0 + v1 * r1 + v2 * r2;

            // Strictly no grass in unpainted zones
            const float paintW = SamplePaintMask(g, glm::vec2(localP.x, localP.y));
            if (paintW <= 0.12f) continue;

            const glm::vec3 worldP = glm::vec3(worldMat * glm::vec4(localP, 1.0f));
            const bool inside = g.objectCullingEnabled ? IsPointInsideSolidOccluders(worldP, occluders) : false;

            GrassTuftInstance tuft;
            tuft.localPos = localP;
            tuft.localNormal = tri.nLocal;
            tuft.heightScale = (0.72f + 0.56f * Hash01(sd + 3u)) * std::clamp(paintW, 0.45f, 1.0f);
            tuft.yawRad = Hash01(sd + 4u) * kTwoPi;
            tuft.colorTint = Hash01(sd + 5u);
            tuft.insideSolidVolume = inside;

            const int cx = static_cast<int>(std::floor(localP.x * absScale.x / kClusterSize));
            const int cy = static_cast<int>(std::floor(localP.y * absScale.y / kClusterSize));
            const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) | static_cast<uint32_t>(cy);

            auto [it, inserted] = clusterMap.emplace(key, g.clusters.size());
            if (inserted) {
                g.clusters.emplace_back();
            }
            g.clusters[it->second].tufts.push_back(tuft);
            ++g.totalTuftCount;
        }
        if (g.totalTuftCount >= kMaxTuftsPerMesh) break;
    }

    for (auto& cl : g.clusters) {
        if (cl.tufts.empty()) continue;
        glm::vec3 bMin(1e9f), bMax(-1e9f);
        for (const auto& t : cl.tufts) {
            bMin = glm::min(bMin, t.localPos);
            bMax = glm::max(bMax, t.localPos);
        }
        cl.localCenter = (bMin + bMax) * 0.5f;
        const glm::vec3 halfWorld = (bMax - bMin) * 0.5f * absScale;
        cl.boundsRadius = std::max(glm::length(halfWorld) + g.heightMeters, 0.6f);
    }
}

void CollectVisibleGrassTufts(
    const Scene& scene,
    const SceneObject& meshObj,
    const glm::vec3& cameraPos,
    const FrustumPlanes* frustum,
    bool forceRebuildInterior,
    std::vector<GrassRenderTuft>& outTufts,
    int* outCulledTufts
) {
    outTufts.clear();
    if (outCulledTufts) *outCulledTufts = 0;
    const GrassSystemData& g = meshObj.grass;
    if (!g.enabled) return;

    if (g.rebuildDirty || forceRebuildInterior) {
        RebuildGrassClusters(scene, meshObj);
        g.hasOccluderSignature = false;
    }
    if (g.clusters.empty()) return;

    // A rock / box / platform that hides grass was moved (editor G, keyframed animation, ...):
    // refresh which tufts are inside solid objects so grass neither pokes through it nor leaves a bald patch.
    if (g.objectCullingEnabled) {
        const uint64_t sig = ComputeGrassOccluderSignature(scene, meshObj);
        if (g.hasOccluderSignature && sig != g.occluderSignature) {
            RefreshGrassInteriorFlags(scene, meshObj);
        }
        g.occluderSignature = sig;
        g.hasOccluderSignature = true;
    }

    const glm::mat4 worldMat = ComputeObjectWorldMatrix(meshObj);
    const float margin = std::max(g.cullingMarginMeters, 0.5f);

    std::vector<SolidOccluderObb> occluders;
    if (g.objectCullingEnabled) {
        GatherSolidOccluders(scene, meshObj.id, margin, occluders);
    }

    outTufts.reserve(static_cast<size_t>(g.totalTuftCount));
    for (const auto& cl : g.clusters) {
        if (cl.tufts.empty()) continue;

        if (frustum != nullptr || g.objectCullingEnabled) {
            const glm::vec3 cWorld = glm::vec3(worldMat * glm::vec4(cl.localCenter, 1.0f));
            if (frustum != nullptr && !Renderer::IsSphereInFrustum(*frustum, cWorld, cl.boundsRadius + margin)) {
                if (outCulledTufts) *outCulledTufts += static_cast<int>(cl.tufts.size());
                continue;
            }
            if (g.objectCullingEnabled &&
                IsClusterOccludedByOccluders(cameraPos, cWorld, cl.boundsRadius, margin, occluders)) {
                if (outCulledTufts) *outCulledTufts += static_cast<int>(cl.tufts.size());
                continue;
            }
        }

        for (const auto& t : cl.tufts) {
            if (g.objectCullingEnabled && t.insideSolidVolume) {
                if (outCulledTufts) ++(*outCulledTufts);
                continue;
            }
            GrassRenderTuft rt;
            rt.worldPos = glm::vec3(worldMat * glm::vec4(t.localPos, 1.0f));
            rt.heightMeters = g.heightMeters * t.heightScale;
            rt.widthMeters = g.bladeWidthMeters;
            rt.yawRad = t.yawRad;
            rt.tint = t.colorTint;
            outTufts.push_back(rt);
        }
    }
}

void CollectGrassPushers(const Scene& scene, const glm::vec3& cameraPos, std::vector<glm::vec4>& outPushers) {
    struct Cand {
        glm::vec4 p;
        float d2;
    };
    std::vector<Cand> cands;
    for (const auto& o : scene.objects) {
        const glm::vec3 absScale = glm::max(glm::abs(o.scale), glm::vec3(0.01f));
        if (o.shape == ShapeType::Character || o.shape == ShapeType::Npc) {
            // Character origin is at the feet
            const float r = std::clamp(std::max(o.halfExtents.x, o.halfExtents.y) * absScale.x * 1.5f, 0.45f, 1.2f);
            cands.push_back({glm::vec4(o.position, r), glm::dot(o.position - cameraPos, o.position - cameraPos)});
        } else if (o.physicsEnabled && o.motion == MotionType::Dynamic &&
                   (o.shape == ShapeType::Box || o.shape == ShapeType::Sphere || o.shape == ShapeType::Cylinder ||
                    o.shape == ShapeType::Capsule || o.shape == ShapeType::Mesh)) {
            glm::vec3 half = glm::abs(o.halfExtents) * absScale;
            if (o.shape == ShapeType::Mesh) {
                if (const MeshAsset* a = scene.FindMeshAsset(o.meshAssetId)) half = (a->boundsMax - a->boundsMin) * 0.5f * absScale;
            }
            const float r = std::clamp(std::max(half.x, half.y) + 0.15f, 0.25f, 2.5f);
            const glm::vec3 bottom(o.position.x, o.position.y, o.position.z - half.z);
            cands.push_back({glm::vec4(bottom, r), glm::dot(o.position - cameraPos, o.position - cameraPos)});
        }
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.d2 < b.d2; });
    outPushers.clear();
    for (size_t i = 0; i < cands.size() && static_cast<int>(i) < kMaxGrassPushers; ++i) outPushers.push_back(cands[i].p);
}

glm::vec3 ComputeGrassPushOffset(const glm::vec3& tuftBase, float tuftHeight, float heightFrac,
                                 const std::vector<glm::vec4>& pushers) {
    // Keep in sync with kGrassVertexShader (uPushers block)
    glm::vec2 bend(0.0f);
    for (const glm::vec4& p : pushers) {
        if (p.z > tuftBase.z + tuftHeight || p.z < tuftBase.z - 0.6f) continue; // above the tips / far below
        const glm::vec2 d(tuftBase.x - p.x, tuftBase.y - p.y);
        const float dist = glm::length(d);
        const float r = std::max(p.w, 0.05f);
        const float e0 = r * 0.35f;
        const float t = std::clamp((dist - e0) / std::max(r - e0, 1e-4f), 0.0f, 1.0f);
        const float f = 1.0f - t * t * (3.0f - 2.0f * t);
        const glm::vec2 dir = (dist > 1e-3f) ? d / dist : glm::vec2(1.0f, 0.0f);
        bend += dir * f;
    }
    const float bl = glm::length(bend);
    if (bl > 1.0f) bend /= bl;
    const float k = heightFrac * heightFrac;
    return glm::vec3(bend * (tuftHeight * 0.75f * k), -glm::length(bend) * tuftHeight * 0.45f * heightFrac);
}

} // namespace oge
