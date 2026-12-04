#include "physics/fego_fluid.hpp"
#include "procgen/terrain_world.hpp"

#include "scene/camera.hpp"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace oge {

namespace {

constexpr int kMaxGridDim = 128;
constexpr int kMinGridDim = 8;
constexpr int kMaxTotalCells = 8192;

void ComputeContainerGridDims(float spanX, float spanY, float resolution, int& outNx, int& outNy) {
    float nxF = std::clamp(std::round(spanX * resolution), static_cast<float>(kMinGridDim), static_cast<float>(kMaxGridDim));
    float nyF = std::clamp(std::round(spanY * resolution), static_cast<float>(kMinGridDim), static_cast<float>(kMaxGridDim));
    const float prod = nxF * nyF;
    if (prod > static_cast<float>(kMaxTotalCells)) {
        const float shrink = std::sqrt(static_cast<float>(kMaxTotalCells) / prod);
        nxF = std::max(static_cast<float>(kMinGridDim), std::floor(nxF * shrink));
        nyF = std::max(static_cast<float>(kMinGridDim), std::floor(nyF * shrink));
    }
    outNx = static_cast<int>(nxF);
    outNy = static_cast<int>(nyF);
}

float FastHash(int x, int y, float t) {
    const float v = std::sin(static_cast<float>(x) * 12.9898f + static_cast<float>(y) * 78.233f + t * 2.1f) * 43758.5453f;
    return (v - std::floor(v)) * 2.0f - 1.0f;
}

float SampleWaveNoiseBilinear(float fx, float fy, float nx, float ny, float phaseOffset) {
    // Smooth periodic PS2 wave ripple pattern advected smoothly by flowmap velocity
    const float u = fx / std::max(nx, 1.0f);
    const float v = fy / std::max(ny, 1.0f);
    const float w1 = std::sin((u * 18.0f + v * 11.0f) + phaseOffset);
    const float w2 = std::cos((u * 13.0f - v * 21.0f) - phaseOffset * 0.85f);
    return 0.5f * (w1 + w2);
}

bool PointInsideVolumeBox(const SceneObject& vol, const glm::vec3& worldPt, float* outTopWorldZ = nullptr) {
    const glm::vec3 absScale = glm::max(glm::abs(vol.scale), glm::vec3(0.01f));
    const glm::vec3 hx = glm::max(glm::abs(vol.halfExtents) * absScale, glm::vec3(0.05f));
    const glm::quat invR = glm::inverse(glm::normalize(vol.rotation));
    const glm::vec3 local = invR * (worldPt - vol.position);
    if (outTopWorldZ) {
        *outTopWorldZ = vol.position.z + hx.z;
    }
    return std::abs(local.x) <= hx.x && std::abs(local.y) <= hx.y && std::abs(local.z) <= hx.z;
}

void RasterizeMeshAssetIntoContainer(
    const MeshAsset& asset,
    const glm::mat4& meshToContainer,
    int nx,
    int ny,
    float cellW,
    float cellH,
    float maxDepth,
    std::vector<float>& inBoxH,
    std::vector<uint8_t>& aboveParity,
    std::vector<float>& outGroundH
) {
    if (asset.vertices.size() < 3) return;

    const float halfX = static_cast<float>(nx) * cellW * 0.5f;
    const float halfY = static_cast<float>(ny) * cellH * 0.5f;
    const float localBaseZ = -maxDepth * 0.5f;

    std::fill(inBoxH.begin(), inBoxH.end(), -1.0f);
    std::fill(aboveParity.begin(), aboveParity.end(), static_cast<uint8_t>(0));

    for (size_t i = 0; i + 2 < asset.vertices.size(); i += 3) {
        const glm::vec3 p0 = glm::vec3(meshToContainer * glm::vec4(asset.vertices[i].position, 1.0f));
        const glm::vec3 p1 = glm::vec3(meshToContainer * glm::vec4(asset.vertices[i + 1].position, 1.0f));
        const glm::vec3 p2 = glm::vec3(meshToContainer * glm::vec4(asset.vertices[i + 2].position, 1.0f));

        const float minZ = std::min({p0.z, p1.z, p2.z});
        const float maxZ = std::max({p0.z, p1.z, p2.z});
        if (maxZ < localBaseZ) continue; // Completely below fluid box

        const float minX = std::min({p0.x, p1.x, p2.x});
        const float maxX = std::max({p0.x, p1.x, p2.x});
        if (maxX < -halfX || minX > halfX) continue;

        const float minY = std::min({p0.y, p1.y, p2.y});
        const float maxY = std::max({p0.y, p1.y, p2.y});
        if (maxY < -halfY || minY > halfY) continue;

        const float det = (p1.x - p0.x) * (p2.y - p0.y) - (p2.x - p0.x) * (p1.y - p0.y);
        if (std::abs(det) < 1e-8f) continue;
        const float invDet = 1.0f / det;

        const int ix0 = std::clamp(static_cast<int>(std::floor((minX + halfX) / cellW)), 0, nx - 1);
        const int ix1 = std::clamp(static_cast<int>(std::ceil((maxX + halfX) / cellW)), 0, nx - 1);
        const int iy0 = std::clamp(static_cast<int>(std::floor((minY + halfY) / cellH)), 0, ny - 1);
        const int iy1 = std::clamp(static_cast<int>(std::ceil((maxY + halfY) / cellH)), 0, ny - 1);

        for (int y = iy0; y <= iy1; ++y) {
            const float cy = -halfY + (static_cast<float>(y) + 0.5f) * cellH;
            for (int x = ix0; x <= ix1; ++x) {
                const float cx = -halfX + (static_cast<float>(x) + 0.5f) * cellW;
                const float w0 = ((p1.x - cx) * (p2.y - cy) - (p2.x - cx) * (p1.y - cy)) * invDet;
                const float w1 = ((p2.x - cx) * (p0.y - cy) - (p0.x - cx) * (p2.y - cy)) * invDet;
                const float w2 = 1.0f - w0 - w1;
                if (w0 < -1e-3f || w1 < -1e-3f || w2 < -1e-3f) continue;

                const float hitZ = w0 * p0.z + w1 * p1.z + w2 * p2.z;
                const float hRel = hitZ - localBaseZ;
                const size_t idx = static_cast<size_t>(y * nx + x);
                if (hRel >= 0.0f && hRel <= maxDepth) {
                    inBoxH[idx] = std::max(inBoxH[idx], hRel);
                } else if (hRel > maxDepth && minZ <= localBaseZ + maxDepth + 50.0f) {
                    aboveParity[idx] ^= 1u;
                }
            }
        }
    }

    for (size_t idx = 0; idx < outGroundH.size(); ++idx) {
        if ((aboveParity[idx] & 1u) != 0u) {
            outGroundH[idx] = std::max(outGroundH[idx], maxDepth);
        } else if (inBoxH[idx] >= 0.0f) {
            outGroundH[idx] = std::max(outGroundH[idx], inBoxH[idx]);
        }
    }
}

bool PrimitivePointInsideAtZ(const SceneObject& prim, const glm::vec3& worldPt) {
    const glm::vec3 absScale = glm::max(glm::abs(prim.scale), glm::vec3(0.01f));
    const glm::vec3 hx = glm::max(glm::abs(prim.halfExtents) * absScale, glm::vec3(0.02f));
    const glm::quat invR = glm::inverse(glm::normalize(prim.rotation));
    const glm::vec3 lp = invR * (worldPt - prim.position);
    if (prim.shape == ShapeType::Box) {
        return std::abs(lp.x) <= hx.x && std::abs(lp.y) <= hx.y && std::abs(lp.z) <= hx.z;
    }
    if (prim.shape == ShapeType::Sphere) {
        const glm::vec3 n = lp / hx;
        return glm::dot(n, n) <= 1.0f;
    }
    if (prim.shape == ShapeType::Cylinder || prim.shape == ShapeType::Capsule) {
        const float rx = std::max(hx.x, 0.02f);
        const float ry = std::max(hx.y, 0.02f);
        return ((lp.x * lp.x) / (rx * rx) + (lp.y * lp.y) / (ry * ry)) <= 1.0f && std::abs(lp.z) <= hx.z;
    }
    return false;
}

template <typename T>
T SampleGridBilinear(const std::vector<T>& grid, int nx, int ny, float fx, float fy) {
    const float cx = std::clamp(fx, 0.0f, static_cast<float>(nx - 1));
    const float cy = std::clamp(fy, 0.0f, static_cast<float>(ny - 1));
    const int x0 = std::clamp(static_cast<int>(cx), 0, nx - 1);
    const int y0 = std::clamp(static_cast<int>(cy), 0, ny - 1);
    const int x1 = std::min(x0 + 1, nx - 1);
    const int y1 = std::min(y0 + 1, ny - 1);
    const float tx = cx - static_cast<float>(x0);
    const float ty = cy - static_cast<float>(y0);

    const T v00 = grid[static_cast<size_t>(y0 * nx + x0)];
    const T v10 = grid[static_cast<size_t>(y0 * nx + x1)];
    const T v01 = grid[static_cast<size_t>(y1 * nx + x0)];
    const T v11 = grid[static_cast<size_t>(y1 * nx + x1)];
    return glm::mix(glm::mix(v00, v10, tx), glm::mix(v01, v11, tx), ty);
}

} // namespace

void ApplyFegoPreset(FegoFluidData& f, FegoPs2Preset preset) {
    f.preset = preset;
    switch (preset) {
    case FegoPs2Preset::WaterPS2:
        f.flowSpeed = 8.0f;
        f.damping = 0.07f;
        f.velocitySmooth = 0.26f;
        f.foamRate = 0.65f;
        f.foamDissolveSpeed = 0.85f;
        f.waveNoiseAmp = 0.03f;
        f.deepColor = glm::vec3(0.06f, 0.26f, 0.56f);
        f.shallowColor = glm::vec3(0.18f, 0.64f, 0.82f);
        f.foamColor = glm::vec3(0.84f, 0.93f, 0.98f);
        f.alpha = 0.78f;
        f.emissiveBoost = 0.0f;
        f.enableSplashes = true;
        break;
    case FegoPs2Preset::LavaPS2:
        f.flowSpeed = 2.4f;
        f.damping = 0.22f;
        f.velocitySmooth = 0.58f;
        f.foamRate = 0.55f;
        f.foamDissolveSpeed = 0.55f;
        f.waveNoiseAmp = 0.04f;
        f.deepColor = glm::vec3(0.28f, 0.04f, 0.02f);
        f.shallowColor = glm::vec3(0.95f, 0.30f, 0.03f);
        f.foamColor = glm::vec3(1.0f, 0.82f, 0.24f);
        f.alpha = 0.96f;
        f.emissiveBoost = 1.25f;
        f.enableSplashes = true;
        break;
    case FegoPs2Preset::ViscousOil:
        f.flowSpeed = 1.6f;
        f.damping = 0.32f;
        f.velocitySmooth = 0.68f;
        f.foamRate = 0.30f;
        f.foamDissolveSpeed = 0.45f;
        f.waveNoiseAmp = 0.015f;
        f.deepColor = glm::vec3(0.03f, 0.03f, 0.04f);
        f.shallowColor = glm::vec3(0.10f, 0.11f, 0.14f);
        f.foamColor = glm::vec3(0.28f, 0.30f, 0.35f);
        f.alpha = 0.96f;
        f.emissiveBoost = 0.0f;
        f.enableSplashes = false;
        break;
    case FegoPs2Preset::ToxicAcid:
        f.flowSpeed = 6.2f;
        f.damping = 0.10f;
        f.velocitySmooth = 0.30f;
        f.foamRate = 0.70f;
        f.foamDissolveSpeed = 0.75f;
        f.waveNoiseAmp = 0.035f;
        f.deepColor = glm::vec3(0.05f, 0.26f, 0.04f);
        f.shallowColor = glm::vec3(0.32f, 0.88f, 0.14f);
        f.foamColor = glm::vec3(0.84f, 1.0f, 0.46f);
        f.alpha = 0.85f;
        f.emissiveBoost = 0.75f;
        f.enableSplashes = true;
        break;
    case FegoPs2Preset::Custom:
        break;
    }
}

void FegoFluidWorld::Clear() {
    containers_.clear();
    buoyancyPrevPos_.clear();
}

bool FegoFluidWorld::SampleSurface(const Scene& scene, const glm::vec3& worldPos, float& outSurfaceZ, glm::vec2& outFlowVelocity) const {
    bool found = false;
    for (const auto& [contId, sim] : containers_) {
        if (sim.nx < 3 || sim.ny < 3 || sim.depth.empty()) continue;
        const SceneObject* cont = scene.FindById(contId);
        if (!cont || cont->shape != ShapeType::Fluid) continue;
        const glm::quat contRot = glm::normalize(cont->rotation);
        const glm::vec3 localP = glm::inverse(contRot) * (worldPos - cont->position);
        const float halfX = static_cast<float>(sim.nx) * sim.cellW * 0.5f;
        const float halfY = static_cast<float>(sim.ny) * sim.cellH * 0.5f;
        const int x = static_cast<int>((localP.x + halfX) / sim.cellW);
        const int y = static_cast<int>((localP.y + halfY) / sim.cellH);
        if (x < 0 || y < 0 || x >= sim.nx || y >= sim.ny) continue;
        const size_t idx = static_cast<size_t>(y * sim.nx + x);
        if (sim.depth[idx] < 0.02f) continue;
        float surf = sim.baseZ + sim.groundH[idx] + sim.depth[idx];
        if (idx < sim.rippleH.size()) surf += sim.rippleH[idx];
        if (found && surf <= outSurfaceZ) continue;
        outSurfaceZ = surf;
        const glm::vec3 v = contRot * glm::vec3(idx < sim.velX.size() ? sim.velX[idx] : 0.0f,
                                                idx < sim.velY.size() ? sim.velY[idx] : 0.0f, 0.0f);
        outFlowVelocity = glm::vec2(v.x, v.y);
        found = true;
    }
    return found;
}

int FegoFluidWorld::ApplyBuoyancyToBodies(Scene& scene, PhysicsWorld& physics, float dt) {
    if (dt <= 0.0f || containers_.empty()) return 0;
    const float step = std::min(dt, 0.05f);
    const float g = std::max(std::abs(scene.pegoGlobal.gravityZ), 0.1f);
    int inWater = 0;
    for (auto& obj : scene.objects) {
        if (!obj.interactsWithFluid || !obj.physicsEnabled || obj.pegoType != PegoPhysicsType::Dynamic ||
            obj.boge.enabled || obj.shape == ShapeType::Character || obj.shape == ShapeType::Npc ||
            obj.shape == ShapeType::Fluid || obj.physicsBodyId == 0xffffffffu) {
            continue;
        }
        // Velocity from the last two positions (the body has already been stepped this frame)
        const auto prevIt = buoyancyPrevPos_.find(obj.id);
        const glm::vec3 vel = (prevIt != buoyancyPrevPos_.end()) ? (obj.position - prevIt->second) / step : glm::vec3(0.0f);
        buoyancyPrevPos_[obj.id] = obj.position;

        float surfZ = 0.0f;
        glm::vec2 flow(0.0f);
        if (!SampleSurface(scene, obj.position, surfZ, flow)) continue;
        // Vertical extent of the body (rotation-safe: use the largest scaled half extent for spheres/rotated boxes)
        const glm::vec3 he = obj.halfExtents * glm::abs(obj.scale);
        const float halfH = std::max(obj.shape == ShapeType::Sphere ? std::max({he.x, he.y, he.z}) : he.z, 0.05f);
        const float frac = std::clamp((surfZ - (obj.position.z - halfH)) / (2.0f * halfH), 0.0f, 1.0f);
        if (frac <= 0.0f) continue;
        ++inWater;
        const float mass = std::max(obj.material.massKg, 0.1f);
        // 1.35 = default PEGO water buoyancy: a fully submerged body floats up, so it settles partly submerged
        const float buoyancy = 1.35f * std::max(obj.material.waterBuoyancyScale, 0.05f);
        glm::vec3 impulse(0.0f, 0.0f, mass * g * buoyancy * frac * step);
        // Water drag toward the current (horizontal) and against vertical bobbing
        const glm::vec3 relVel = glm::vec3(flow.x, flow.y, 0.0f) - vel;
        impulse += mass * frac * step * glm::vec3(1.6f * relVel.x, 1.6f * relVel.y, 2.4f * relVel.z);
        physics.ApplyManagedRigidBodyImpulse(obj.physicsBodyId, impulse, obj.position - glm::vec3(0.0f, 0.0f, halfH * 0.25f));
    }
    return inWater;
}

void FegoFluidWorld::SyncFollowCharacterEffectors(Scene& scene) const {
    const SceneObject* charObj = nullptr;
    for (const auto& obj : scene.objects) {
        if (obj.shape == ShapeType::Character && obj.characterAssetId != 0) {
            charObj = &obj;
            break;
        }
    }
    if (!charObj) return;

    for (auto& obj : scene.objects) {
        if (obj.shape == ShapeType::Fluid &&
            obj.fluid.role == FegoFluidRole::Effector &&
            obj.fluid.followCharacter) {
            const float effHalfZ = std::abs(obj.halfExtents.z * obj.scale.z);
            obj.position = charObj->position + glm::vec3(0.0f, 0.0f, std::max(effHalfZ * 0.45f, 0.35f));
            obj.initialPosition = obj.position;
            obj.localPosition = obj.position;
        }
    }
}

void FegoFluidWorld::BuildFromScene(Scene& scene, const PhysicsWorld* physics) {
    Clear();
    SyncFollowCharacterEffectors(scene);
    for (auto& obj : scene.objects) {
        if (obj.shape != ShapeType::Fluid || obj.fluid.role != FegoFluidRole::Container) {
            obj.fluidRenderVertices.clear();
            obj.fluidSplashPoints.clear();
            continue;
        }
        InitContainerFromScene(scene, obj, physics);
    }
}

void FegoFluidWorld::SampleOptedInTerrainForContainer(const Scene& scene, const SceneObject& containerObj, ContainerSim& sim) const {
    const size_t nCells = static_cast<size_t>(sim.nx * sim.ny);
    sim.groundH.assign(nCells, 0.0f);
    if (nCells == 0) return;

    const glm::quat contRot = glm::normalize(containerObj.rotation);
    const glm::mat4 contWorld = glm::translate(glm::mat4(1.0f), containerObj.position) * glm::mat4_cast(contRot);
    const glm::mat4 invCont = glm::inverse(contWorld);
    const float halfX = static_cast<float>(sim.nx) * sim.cellW * 0.5f;
    const float halfY = static_cast<float>(sim.ny) * sim.cellH * 0.5f;

    if (scene.terrainWorld) { // The procedural terrain is always solid for fluids
        for (int y = 0; y < sim.ny; ++y) {
            for (int x = 0; x < sim.nx; ++x) {
                const glm::vec3 p = containerObj.position + contRot * glm::vec3(-halfX + (static_cast<float>(x) + 0.5f) * sim.cellW, -halfY + (static_cast<float>(y) + 0.5f) * sim.cellH, 0.0f);
                sim.groundH[static_cast<size_t>(y * sim.nx + x)] = std::clamp(scene.terrainWorld->HeightAt(glm::vec2(p)) - sim.baseZ, 0.0f, sim.maxDepth);
            }
        }
    }

    std::vector<float> inBoxH(nCells, -1.0f);
    std::vector<uint8_t> aboveParity(nCells, 0u);

    for (const auto& obj : scene.objects) {
        if (!obj.interactsWithFluid || obj.id == containerObj.id) continue;
        // Moving dynamic bodies are not terrain: they make waves (effector) and float (ApplyBuoyancyToBodies)
        // instead of leaving a fixed "ghost" obstacle where they started
        if (obj.physicsEnabled && obj.pegoType == PegoPhysicsType::Dynamic) continue;
        if (obj.shape == ShapeType::Fluid || obj.shape == ShapeType::Trigger ||
            obj.shape == ShapeType::Light || obj.shape == ShapeType::Audio ||
            obj.shape == ShapeType::Character || obj.shape == ShapeType::Npc ||
            obj.shape == ShapeType::GodRay || obj.shape == ShapeType::Empty ||
            obj.shape == ShapeType::Curve) {
            continue;
        }

        const glm::mat4 objWorld =
            glm::translate(glm::mat4(1.0f), obj.position) *
            glm::mat4_cast(glm::normalize(obj.rotation)) *
            glm::scale(glm::mat4(1.0f), obj.scale);

        if (obj.shape == ShapeType::Mesh) {
            if (!obj.instanceFrames.empty()) {
                const InstanceFrame* iframe = obj.FindInstanceFrame(obj.evaluatedFrame);
                const MeshAsset* proto = iframe ? scene.FindMeshAsset(iframe->prototypeAssetId) : nullptr;
                if (iframe && proto) {
                    for (const glm::mat4& rawM : iframe->transforms) {
                        RasterizeMeshAssetIntoContainer(
                            *proto, invCont * (objWorld * rawM),
                            sim.nx, sim.ny, sim.cellW, sim.cellH, sim.maxDepth,
                            inBoxH, aboveParity, sim.groundH
                        );
                    }
                }
            }
            uint32_t assetId = obj.meshAssetId;
            if (const MeshFrame* mf = obj.FindMeshFrame(obj.evaluatedFrame)) {
                assetId = mf->meshAssetId;
            }
            if (const MeshAsset* asset = scene.FindMeshAsset(assetId)) {
                RasterizeMeshAssetIntoContainer(
                    *asset, invCont * objWorld,
                    sim.nx, sim.ny, sim.cellW, sim.cellH, sim.maxDepth,
                    inBoxH, aboveParity, sim.groundH
                );
            }
            continue;
        }

        // Solid primitives opted-in to interact with fluid (portion inside fluid box)
        const glm::vec3 pLocal = glm::vec3(invCont * glm::vec4(obj.position, 1.0f));
        const glm::vec3 hx = glm::abs(obj.halfExtents * obj.scale);
        const float rBound = glm::length(hx);
        const int x0 = std::max(0, static_cast<int>(std::floor((pLocal.x - rBound + halfX) / sim.cellW)));
        const int x1 = std::min(sim.nx - 1, static_cast<int>(std::ceil((pLocal.x + rBound + halfX) / sim.cellW)));
        const int y0 = std::max(0, static_cast<int>(std::floor((pLocal.y - rBound + halfY) / sim.cellH)));
        const int y1 = std::min(sim.ny - 1, static_cast<int>(std::ceil((pLocal.y + rBound + halfY) / sim.cellH)));

        for (int y = y0; y <= y1; ++y) {
            const float ly = -halfY + (static_cast<float>(y) + 0.5f) * sim.cellH;
            for (int x = x0; x <= x1; ++x) {
                const float lx = -halfX + (static_cast<float>(x) + 0.5f) * sim.cellW;
                const glm::vec3 wTop = containerObj.position + contRot * glm::vec3(lx, ly, sim.maxDepth * 0.5f);
                const size_t idx = static_cast<size_t>(y * sim.nx + x);
                if (PrimitivePointInsideAtZ(obj, wTop)) {
                    sim.groundH[idx] = std::max(sim.groundH[idx], sim.maxDepth);
                    continue;
                }
                float dist = 0.0f;
                glm::vec3 wHit(0.0f);
                if (IntersectRaySceneObject(wTop, glm::vec3(0.0f, 0.0f, -1.0f), scene, obj, dist, &wHit, nullptr)) {
                    if (dist <= sim.maxDepth + 0.05f) {
                        const float gLocal = std::clamp(wHit.z - sim.baseZ, 0.0f, sim.maxDepth);
                        sim.groundH[idx] = std::max(sim.groundH[idx], gLocal);
                    }
                }
            }
        }
    }
}

void FegoFluidWorld::RefreshTerrainFromScene(Scene& scene) {
    for (auto& obj : scene.objects) {
        if (obj.shape != ShapeType::Fluid || obj.fluid.role != FegoFluidRole::Container) continue;
        auto it = containers_.find(obj.id);
        if (it == containers_.end()) continue;
        ContainerSim& sim = it->second;
        sim.baseZ = obj.position.z - sim.maxDepth * 0.5f;
        SampleOptedInTerrainForContainer(scene, obj, sim);
        for (size_t i = 0; i < sim.depth.size(); ++i) {
            sim.depth[i] = std::min(sim.depth[i], std::max(0.0f, sim.maxDepth - sim.groundH[i]));
        }
        if (obj.fluid.bakedFlowmap && obj.fluid.bakedGroundH.size() == sim.groundH.size()) {
            obj.fluid.bakedGroundH = sim.groundH;
            obj.fluid.bakedDepth = sim.depth;
        }
        RebuildRenderMesh(obj, sim, 0.0f);
    }
}

void FegoFluidWorld::InitContainerFromScene(const Scene& scene, SceneObject& containerObj, const PhysicsWorld* /*physics*/) {
    FegoFluidData& fd = containerObj.fluid;
    const glm::vec3 absScale = glm::max(glm::abs(containerObj.scale), glm::vec3(0.1f));
    const float worldSpanX = std::max(fd.sizeX * absScale.x, 1.0f);
    const float worldSpanY = std::max(fd.sizeY * absScale.y, 1.0f);
    const float worldMaxZ = std::max(fd.maxDepth * absScale.z, 0.5f);

    containerObj.halfExtents = glm::vec3(fd.sizeX * 0.5f, fd.sizeY * 0.5f, fd.maxDepth * 0.5f);

    // If a valid Baked Flowmap exists, restore its pre-baked grid cleanly (for Play Mode, Reload, and Exported EXE!)
    if (fd.bakedFlowmap && fd.flowmapNx >= kMinGridDim && fd.flowmapNy >= kMinGridDim) {
        const size_t nExpected = static_cast<size_t>(fd.flowmapNx * fd.flowmapNy);
        if (fd.bakedGroundH.size() == nExpected &&
            fd.bakedDepth.size() == nExpected &&
            fd.bakedVelocity.size() == nExpected &&
            fd.bakedFoam.size() == nExpected) {
            ContainerSim sim;
            sim.objectId = containerObj.id;
            sim.nx = fd.flowmapNx;
            sim.ny = fd.flowmapNy;
            sim.cellW = fd.flowmapCellW;
            sim.cellH = fd.flowmapCellH;
            sim.maxDepth = worldMaxZ;
            sim.baseZ = containerObj.position.z - worldMaxZ * 0.5f;
            sim.groundH = fd.bakedGroundH;
            sim.depth = fd.bakedDepth;
            sim.fluxR.assign(nExpected, 0.0f);
            sim.fluxL.assign(nExpected, 0.0f);
            sim.fluxU.assign(nExpected, 0.0f);
            sim.fluxD.assign(nExpected, 0.0f);
            sim.velX.resize(nExpected);
            sim.velY.resize(nExpected);
            for (size_t i = 0; i < nExpected; ++i) {
                sim.velX[i] = fd.bakedVelocity[i].x;
                sim.velY[i] = fd.bakedVelocity[i].y;
            }
            sim.foam = fd.bakedFoam;
            sim.rippleH.assign(nExpected, 0.0f);
            sim.rippleVel.assign(nExpected, 0.0f);

            fd.gridCellsX = sim.nx;
            fd.gridCellsY = sim.ny;
            fd.resetRequested = false;

            RebuildRenderMesh(containerObj, sim, 0.0f);
            containers_[containerObj.id] = std::move(sim);
            return;
        }
    }

    int nx = 0, ny = 0;
    ComputeContainerGridDims(worldSpanX, worldSpanY, fd.ps2Resolution, nx, ny);
    fd.gridCellsX = nx;
    fd.gridCellsY = ny;
    fd.resetRequested = false;

    ContainerSim sim;
    sim.objectId = containerObj.id;
    sim.nx = nx;
    sim.ny = ny;
    sim.cellW = worldSpanX / static_cast<float>(nx);
    sim.cellH = worldSpanY / static_cast<float>(ny);
    sim.maxDepth = worldMaxZ;
    sim.baseZ = containerObj.position.z - worldMaxZ * 0.5f;

    const size_t nCells = static_cast<size_t>(nx * ny);
    sim.groundH.assign(nCells, 0.0f);
    sim.depth.assign(nCells, 0.0f);
    sim.fluxR.assign(nCells, 0.0f);
    sim.fluxL.assign(nCells, 0.0f);
    sim.fluxU.assign(nCells, 0.0f);
    sim.fluxD.assign(nCells, 0.0f);
    sim.velX.assign(nCells, 0.0f);
    sim.velY.assign(nCells, 0.0f);
    sim.foam.assign(nCells, 0.0f);
    sim.rippleH.assign(nCells, 0.0f);
    sim.rippleVel.assign(nCells, 0.0f);

    const glm::quat contRot = glm::normalize(containerObj.rotation);
    const float halfX = worldSpanX * 0.5f;
    const float halfY = worldSpanY * 0.5f;

    // Carve ground/obstacle heights strictly from objects with `interactsWithFluid == true` inside the box
    SampleOptedInTerrainForContainer(scene, containerObj, sim);

    // Fill Initial fluid volumes above ground
    for (int y = 0; y < ny; ++y) {
        const float ly = -halfY + (static_cast<float>(y) + 0.5f) * sim.cellH;
        for (int x = 0; x < nx; ++x) {
            const float lx = -halfX + (static_cast<float>(x) + 0.5f) * sim.cellW;
            const glm::vec3 wBase = containerObj.position + contRot * glm::vec3(lx, ly, 0.0f);
            const size_t idx = static_cast<size_t>(y * nx + x);
            const float gLocal = sim.groundH[idx];

            for (const auto& vol : scene.objects) {
                if (vol.shape != ShapeType::Fluid || vol.fluid.role != FegoFluidRole::Initial) continue;
                if (vol.fluid.targetContainerId != 0 && vol.fluid.targetContainerId != containerObj.id) continue;
                float topZ = sim.baseZ;
                const glm::vec3 samplePt(wBase.x, wBase.y, vol.position.z);
                if (PointInsideVolumeBox(vol, samplePt, &topZ)) {
                    const float targetWaterTop = std::clamp(topZ - sim.baseZ, 0.0f, worldMaxZ);
                    if (targetWaterTop > gLocal) {
                        sim.depth[idx] = std::max(sim.depth[idx], targetWaterTop - gLocal);
                    }
                }
            }
        }
    }

    RebuildRenderMesh(containerObj, sim, 0.0f);
    containers_[containerObj.id] = std::move(sim);
}

bool FegoFluidWorld::BakeContainerFlowmap(Scene& scene, SceneObject& containerObj, const PhysicsWorld* physics) {
    if (containerObj.shape != ShapeType::Fluid || containerObj.fluid.role != FegoFluidRole::Container) {
        return false;
    }

    // Temporarily clear baked flag if re-baking from live state
    containerObj.fluid.bakedFlowmap = false;
    auto it = containers_.find(containerObj.id);
    if (it == containers_.end()) {
        InitContainerFromScene(scene, containerObj, physics);
        it = containers_.find(containerObj.id);
        if (it == containers_.end()) return false;
    }

    // If user clicks "Hornear Fluido" before running any frames, pre-warm briefly so inflows/initial settle nicely
    double totalDepth = 0.0;
    for (float d : it->second.depth) {
        totalDepth += static_cast<double>(d);
    }
    if (totalDepth < 0.05) {
        const bool prevActive = scene.fegoSimulationActive;
        scene.fegoSimulationActive = true;
        for (int s = 0; s < 35; ++s) {
            Step(scene, physics, 1.0f / 60.0f, static_cast<float>(s) / 60.0f);
        }
        scene.fegoSimulationActive = prevActive;
        it = containers_.find(containerObj.id);
        if (it == containers_.end()) return false;
    }

    ContainerSim& sim = it->second;
    const size_t nCells = static_cast<size_t>(sim.nx * sim.ny);
    if (sim.depth.size() != nCells || nCells == 0) return false;

    FegoFluidData& fd = containerObj.fluid;
    fd.bakedFlowmap = true;
    fd.flowmapNx = sim.nx;
    fd.flowmapNy = sim.ny;
    fd.flowmapCellW = sim.cellW;
    fd.flowmapCellH = sim.cellH;
    fd.flowmapBaseZ = sim.baseZ;
    fd.bakedGroundH = sim.groundH;
    fd.bakedDepth = sim.depth;
    fd.bakedFoam = sim.foam;
    fd.bakedVelocity.resize(nCells);
    for (size_t i = 0; i < nCells; ++i) {
        fd.bakedVelocity[i] = glm::vec2(sim.velX[i], sim.velY[i]);
    }
    sim.rippleH.assign(nCells, 0.0f);
    sim.rippleVel.assign(nCells, 0.0f);

    RebuildRenderMesh(containerObj, sim, 0.0f);
    return true;
}

void FegoFluidWorld::UnbakeContainerFlowmap(SceneObject& containerObj) {
    if (containerObj.shape != ShapeType::Fluid) return;
    FegoFluidData& fd = containerObj.fluid;
    fd.bakedFlowmap = false;
    fd.bakedGroundH.clear();
    fd.bakedDepth.clear();
    fd.bakedVelocity.clear();
    fd.bakedFoam.clear();
    fd.flowmapNx = 0;
    fd.flowmapNy = 0;
    fd.resetRequested = true;
}

void FegoFluidWorld::Step(Scene& scene, const PhysicsWorld* physics, float dt, float elapsedSeconds) {
    if (dt <= 0.0f) return;
    const float clampedDt = std::min(dt, 0.05f);

    SyncFollowCharacterEffectors(scene);

    for (auto& obj : scene.objects) {
        if (obj.shape != ShapeType::Fluid || obj.fluid.role != FegoFluidRole::Container) continue;
        auto it = containers_.find(obj.id);
        const glm::vec3 absScale = glm::max(glm::abs(obj.scale), glm::vec3(0.1f));
        const float worldSpanX = std::max(obj.fluid.sizeX * absScale.x, 1.0f);
        const float worldSpanY = std::max(obj.fluid.sizeY * absScale.y, 1.0f);
        int wantNx = 0, wantNy = 0;
        if (obj.fluid.bakedFlowmap && obj.fluid.flowmapNx >= kMinGridDim && obj.fluid.flowmapNy >= kMinGridDim) {
            wantNx = obj.fluid.flowmapNx;
            wantNy = obj.fluid.flowmapNy;
        } else {
            ComputeContainerGridDims(worldSpanX, worldSpanY, obj.fluid.ps2Resolution, wantNx, wantNy);
        }

        if (it == containers_.end() || obj.fluid.resetRequested ||
            it->second.nx != wantNx || it->second.ny != wantNy ||
            std::abs(it->second.maxDepth - obj.fluid.maxDepth * absScale.z) > 0.05f) {
            InitContainerFromScene(scene, obj, physics);
            it = containers_.find(obj.id);
            if (it == containers_.end()) continue;
        }

        ContainerSim& sim = it->second;
        obj.halfExtents = glm::vec3(obj.fluid.sizeX * 0.5f, obj.fluid.sizeY * 0.5f, obj.fluid.maxDepth * 0.5f);
        sim.baseZ = obj.position.z - sim.maxDepth * 0.5f;

        const FegoFluidData& fd = obj.fluid;
        if (!scene.fegoSimulationActive && !fd.bakedFlowmap) continue;

        const float effDt = clampedDt * std::clamp(fd.timeScale, 0.05f, 3.0f);
        const glm::quat contRot = glm::normalize(obj.rotation);
        const glm::quat invContRot = glm::inverse(contRot);
        const float halfX = static_cast<float>(sim.nx) * sim.cellW * 0.5f;
        const float halfY = static_cast<float>(sim.ny) * sim.cellH * 0.5f;
        const float area = sim.cellW * sim.cellH;
        const float pipeLen = std::max(std::min(sim.cellW, sim.cellH), 0.08f);

        auto injectEffectorRipples = [&](float stepDt, bool applyFluxPush, bool applyRippleLayer) {
            for (const auto& effObj : scene.objects) {
                const bool isExplicitEff = (effObj.shape == ShapeType::Fluid && effObj.fluid.role == FegoFluidRole::Effector);
                const bool isFollowCharEff = isExplicitEff && effObj.fluid.followCharacter;
                const bool isDynamicActor = (effObj.shape == ShapeType::Character || effObj.shape == ShapeType::Npc) ||
                    (effObj.interactsWithFluid && effObj.physicsEnabled &&
                     (effObj.pegoType == PegoPhysicsType::Dynamic || effObj.pegoType == PegoPhysicsType::Kinematic));
                if (!isExplicitEff && !isDynamicActor) continue;
                if (effObj.id == obj.id) continue;

                const glm::vec3 prevPos = sim.prevBodyPositions.count(effObj.id) ? sim.prevBodyPositions[effObj.id] : effObj.position;
                const glm::vec3 moveDelta = effObj.position - prevPos;
                sim.prevBodyPositions[effObj.id] = effObj.position;
                const float moveSpeed = glm::length(glm::vec2(moveDelta.x, moveDelta.y)) / std::max(stepDt, 1e-4f);
                const float strength = isExplicitEff ? effObj.fluid.effectorStrength : 0.9f;
                if (!isExplicitEff && moveSpeed <= 0.06f) continue;
                if (isFollowCharEff && moveSpeed <= 0.03f) {
                    // Subtle standing idle ripple on character feet if immersed
                } else if (!isExplicitEff && moveSpeed <= 0.06f) {
                    continue;
                }

                const glm::vec3 localP = invContRot * (effObj.position - obj.position);
                const float effRad = std::clamp(
                    std::max(effObj.halfExtents.x * std::abs(effObj.scale.x), effObj.halfExtents.y * std::abs(effObj.scale.y)),
                    0.35f, 3.8f
                );
                const int x0 = std::max(1, static_cast<int>((localP.x - effRad + halfX) / sim.cellW));
                const int x1 = std::min(sim.nx - 2, static_cast<int>((localP.x + effRad + halfX) / sim.cellW));
                const int y0 = std::max(1, static_cast<int>((localP.y - effRad + halfY) / sim.cellH));
                const int y1 = std::min(sim.ny - 2, static_cast<int>((localP.y + effRad + halfY) / sim.cellH));

                const glm::vec2 moveDir = (moveSpeed > 0.05f)
                    ? glm::vec2(moveDelta.x, moveDelta.y) / std::max(glm::length(glm::vec2(moveDelta.x, moveDelta.y)), 1e-4f)
                    : glm::vec2(0.0f);

                for (int y = y0; y <= y1; ++y) {
                    const float ly = -halfY + (static_cast<float>(y) + 0.5f) * sim.cellH;
                    for (int x = x0; x <= x1; ++x) {
                        const float lx = -halfX + (static_cast<float>(x) + 0.5f) * sim.cellW;
                        const glm::vec2 diff(lx - localP.x, ly - localP.y);
                        const float d = glm::length(diff);
                        if (d > effRad) continue;
                        const size_t idx = static_cast<size_t>(y * sim.nx + x);
                        if (sim.depth[idx] < 0.02f) continue;
                        const float surfWorldZ = sim.baseZ + sim.groundH[idx] + sim.depth[idx];
                        const float effBotZ = effObj.position.z - std::abs(effObj.halfExtents.z * effObj.scale.z) * 1.4f;
                        if (effBotZ > surfWorldZ + 0.25f) continue;

                        const float falloff = (1.0f - d / effRad);
                        const glm::vec2 radDir = (d > 1e-3f) ? (diff / d) : glm::vec2(1.0f, 0.0f);
                        const glm::vec2 pushDir = glm::normalize(radDir + moveDir * 0.65f);
                        const float motionPower = isFollowCharEff
                            ? std::max(moveSpeed * 0.28f, 0.08f)
                            : std::max(moveSpeed * 0.20f, isExplicitEff ? 0.35f : 0.0f);
                        const float pulse = falloff * strength * motionPower;

                        if (applyFluxPush) {
                            sim.fluxR[idx] += std::max(0.0f, pushDir.x) * pulse * stepDt;
                            sim.fluxL[idx] += std::max(0.0f, -pushDir.x) * pulse * stepDt;
                            sim.fluxU[idx] += std::max(0.0f, pushDir.y) * pulse * stepDt;
                            sim.fluxD[idx] += std::max(0.0f, -pushDir.y) * pulse * stepDt;
                            sim.foam[idx] = std::min(1.0f, sim.foam[idx] + pulse * fd.foamRate * 0.25f);
                        }
                        if (applyRippleLayer && idx < sim.rippleVel.size()) {
                            const float ringProfile = (d < effRad * 0.45f) ? -1.0f : 1.0f;
                            sim.rippleVel[idx] = std::clamp(
                                sim.rippleVel[idx] + ringProfile * pulse * stepDt * 3.8f,
                                -2.5f, 2.5f
                            );
                            sim.foam[idx] = std::min(1.0f, sim.foam[idx] + pulse * fd.foamRate * 0.14f);
                        }
                    }
                }
            }
        };

        if (fd.bakedFlowmap) {
            // --- BAKED FLOWMAP MODE (Endless waterfalls, fountains, rivers + interactive character ripples) ---
            const size_t nCells = static_cast<size_t>(sim.nx * sim.ny);
            if (sim.rippleH.size() != nCells) {
                sim.rippleH.assign(nCells, 0.0f);
                sim.rippleVel.assign(nCells, 0.0f);
            }
            // Gently relax dynamic ripple foam back toward baked foam steady-state
            if (fd.bakedFoam.size() == nCells) {
                for (size_t i = 0; i < nCells; ++i) {
                    sim.foam[i] = glm::mix(sim.foam[i], fd.bakedFoam[i], std::clamp(clampedDt * fd.foamDissolveSpeed * 1.4f, 0.0f, 1.0f));
                }
            }

            injectEffectorRipples(clampedDt, false, true);

            // Fast damped 2D surface ripple wave over the baked flowmap
            for (int y = 1; y < sim.ny - 1; ++y) {
                for (int x = 1; x < sim.nx - 1; ++x) {
                    const size_t idx = static_cast<size_t>(y * sim.nx + x);
                    if (sim.depth[idx] < 0.02f) {
                        sim.rippleH[idx] = 0.0f;
                        sim.rippleVel[idx] = 0.0f;
                        continue;
                    }
                    const float avgNbr = 0.25f * (sim.rippleH[idx - 1] + sim.rippleH[idx + 1] +
                                                  sim.rippleH[idx - sim.nx] + sim.rippleH[idx + sim.nx]);
                    const float accel = (avgNbr - sim.rippleH[idx]) * 48.0f;
                    sim.rippleVel[idx] = (sim.rippleVel[idx] + accel * clampedDt) * std::clamp(1.0f - clampedDt * 3.2f, 0.5f, 0.99f);
                }
            }
            for (size_t i = 0; i < nCells; ++i) {
                sim.rippleH[i] = std::clamp((sim.rippleH[i] + sim.rippleVel[i] * clampedDt) * 0.992f, -0.35f, 0.35f);
            }

            // Continuous PS2 cascade/fountain/river splashes driven by baked flow velocity + wakes
            if (fd.enableSplashes && sim.splashes.size() < 280) {
                for (int y = 0; y < sim.ny; ++y) {
                    for (int x = 0; x < sim.nx; ++x) {
                        const size_t idx = static_cast<size_t>(y * sim.nx + x);
                        const float spd = std::sqrt(sim.velX[idx] * sim.velX[idx] + sim.velY[idx] * sim.velY[idx]);
                        const float wakeSpd = std::abs(sim.rippleVel[idx]);
                        if (sim.depth[idx] > 0.03f && (spd > 0.38f || wakeSpd > 0.45f) && sim.splashes.size() < 280) {
                            sim.rngState = sim.rngState * 1664525u + 1013904223u;
                            const float rnd = static_cast<float>(sim.rngState & 0xFFFFu) / 65535.0f;
                            if (rnd < fd.splashRate * 0.09f) {
                                const float lx = -halfX + (static_cast<float>(x) + 0.5f) * sim.cellW;
                                const float ly = -halfY + (static_cast<float>(y) + 0.5f) * sim.cellH;
                                const float lz = -sim.maxDepth * 0.5f + sim.groundH[idx] + sim.depth[idx] + sim.rippleH[idx];
                                SplashParticle sp;
                                sp.localPos = glm::vec3(lx, ly, lz);
                                sp.vel = glm::vec3(sim.velX[idx] * 1.15f, sim.velY[idx] * 1.15f, (1.5f + spd * 1.1f + wakeSpd) * fd.splashVelocityScale);
                                sp.life = 0.50f + rnd * 0.35f;
                                sim.splashes.push_back(sp);
                            }
                        }
                    }
                }
            }
        } else {
            // --- LIVE 2.5D SHALLOW-WATER SOLVER WITH ADAPTIVE CFL SUB-STEPPING ---
            const float celerity = std::sqrt(std::max(fd.flowSpeed, 0.2f) * std::max(sim.maxDepth * 0.5f, 0.5f));
            const int subSteps = std::clamp(static_cast<int>(std::ceil((celerity * effDt) / (0.35f * pipeLen))), 2, 8);
            const float subDt = effDt / static_cast<float>(subSteps);

            for (int stepIdx = 0; stepIdx < subSteps; ++stepIdx) {
                // 1. Inflows & Outflows
                for (const auto& vol : scene.objects) {
                    if (vol.shape != ShapeType::Fluid) continue;
                    if (vol.fluid.targetContainerId != 0 && vol.fluid.targetContainerId != obj.id) continue;
                    if (vol.fluid.role != FegoFluidRole::Inflow && vol.fluid.role != FegoFluidRole::Outflow) continue;

                    const glm::vec3 vAbsS = glm::max(glm::abs(vol.scale), glm::vec3(0.01f));
                    const glm::vec3 vHx = glm::max(glm::abs(vol.halfExtents) * vAbsS, glm::vec3(0.05f));
                    const glm::vec3 localCenter = invContRot * (vol.position - obj.position);
                    const float rBound = glm::length(vHx);
                    const int xMin = std::max(0, static_cast<int>(std::floor((localCenter.x - rBound + halfX) / sim.cellW)));
                    const int xMax = std::min(sim.nx - 1, static_cast<int>(std::ceil((localCenter.x + rBound + halfX) / sim.cellW)));
                    const int yMin = std::max(0, static_cast<int>(std::floor((localCenter.y - rBound + halfY) / sim.cellH)));
                    const int yMax = std::min(sim.ny - 1, static_cast<int>(std::ceil((localCenter.y + rBound + halfY) / sim.cellH)));

                    const float inflowTopLocal = std::clamp((vol.position.z + vHx.z) - sim.baseZ, 0.0f, sim.maxDepth);

                    for (int y = yMin; y <= yMax; ++y) {
                        const float ly = -halfY + (static_cast<float>(y) + 0.5f) * sim.cellH;
                        for (int x = xMin; x <= xMax; ++x) {
                            const float lx = -halfX + (static_cast<float>(x) + 0.5f) * sim.cellW;
                            const glm::vec3 wCell = obj.position + contRot * glm::vec3(lx, ly, 0.0f);
                            const glm::vec3 testPt(wCell.x, wCell.y, vol.position.z);
                            if (!PointInsideVolumeBox(vol, testPt)) continue;

                            const size_t idx = static_cast<size_t>(y * sim.nx + x);
                            if (vol.fluid.role == FegoFluidRole::Inflow) {
                                // Respect solid rock obstructions and inflow nozzle top height
                                if (sim.groundH[idx] >= sim.maxDepth - 0.04f) continue;
                                const float maxWaterTop = std::max(inflowTopLocal, std::min(sim.maxDepth, sim.groundH[idx] + 0.35f));
                                const float headRoom = std::max(0.0f, maxWaterTop - sim.groundH[idx] - sim.depth[idx]);
                                const float add = std::min(vol.fluid.emitRateMetersPerSec * subDt, headRoom);
                                sim.depth[idx] += add;
                                sim.foam[idx] = std::min(1.0f, sim.foam[idx] + add * fd.foamRate * 1.3f);
                                sim.velX[idx] += vol.fluid.inflowVelocity.x * subDt * 0.8f;
                                sim.velY[idx] += vol.fluid.inflowVelocity.y * subDt * 0.8f;
                            } else {
                                sim.depth[idx] = std::max(0.0f, sim.depth[idx] - vol.fluid.emitRateMetersPerSec * subDt);
                            }
                        }
                    }
                }

                // 2. Effectors (including Seguir Personaje) + Moving Scene Actors displace fluid
                if (stepIdx == 0) {
                    injectEffectorRipples(effDt, true, false);
                }

                // 3. Shallow-water virtual pipe flux update (strict mass conservation & obstacle reflection)
                const float gravAccel = std::clamp(fd.flowSpeed, 0.2f, 22.0f);
                const float dampMul = std::clamp(1.0f - fd.damping * subDt * 6.0f, 0.2f, 0.998f);

                for (int y = 0; y < sim.ny; ++y) {
                    for (int x = 0; x < sim.nx; ++x) {
                        const size_t idx = static_cast<size_t>(y * sim.nx + x);
                        const float hCur = sim.depth[idx];
                        if (hCur <= 1e-5f) {
                            sim.fluxR[idx] = sim.fluxL[idx] = sim.fluxU[idx] = sim.fluxD[idx] = 0.0f;
                            continue;
                        }
                        const float surfCur = sim.groundH[idx] + hCur;
                        const float k = subDt * gravAccel / pipeLen;

                        auto compFlux = [&](size_t nbrIdx, float prevFlux) -> float {
                            // Only flow if current water surface exceeds neighbor total surface (ground + depth)
                            const float nbrSurf = sim.groundH[nbrIdx] + sim.depth[nbrIdx];
                            return std::max(0.0f, prevFlux * dampMul + (surfCur - nbrSurf) * k);
                        };

                        sim.fluxR[idx] = (x + 1 < sim.nx) ? compFlux(idx + 1, sim.fluxR[idx]) : 0.0f;
                        sim.fluxL[idx] = (x > 0) ? compFlux(idx - 1, sim.fluxL[idx]) : 0.0f;
                        sim.fluxU[idx] = (y + 1 < sim.ny) ? compFlux(idx + static_cast<size_t>(sim.nx), sim.fluxU[idx]) : 0.0f;
                        sim.fluxD[idx] = (y > 0) ? compFlux(idx - static_cast<size_t>(sim.nx), sim.fluxD[idx]) : 0.0f;

                        const float outSum = sim.fluxR[idx] + sim.fluxL[idx] + sim.fluxU[idx] + sim.fluxD[idx];
                        if (outSum > 1e-6f) {
                            const float maxOut = hCur * area * 0.92f;
                            const float kScale = std::min(1.0f, maxOut / (outSum * subDt));
                            sim.fluxR[idx] *= kScale;
                            sim.fluxL[idx] *= kScale;
                            sim.fluxU[idx] *= kScale;
                            sim.fluxD[idx] *= kScale;
                        }
                    }
                }

                // 4. Integrate water depth + velocity + foam
                for (int y = 0; y < sim.ny; ++y) {
                    for (int x = 0; x < sim.nx; ++x) {
                        const size_t idx = static_cast<size_t>(y * sim.nx + x);
                        const float inR = (x > 0) ? sim.fluxR[idx - 1] : 0.0f;
                        const float inL = (x + 1 < sim.nx) ? sim.fluxL[idx + 1] : 0.0f;
                        const float inU = (y > 0) ? sim.fluxU[idx - sim.nx] : 0.0f;
                        const float inD = (y + 1 < sim.ny) ? sim.fluxD[idx + sim.nx] : 0.0f;
                        const float outSum = sim.fluxR[idx] + sim.fluxL[idx] + sim.fluxU[idx] + sim.fluxD[idx];

                        const float newDepth = std::clamp(sim.depth[idx] + subDt * ((inR + inL + inU + inD) - outSum) / std::max(area, 0.01f), 0.0f, sim.maxDepth);
                        sim.depth[idx] = newDepth;

                        const float vx = 0.5f * ((inR - sim.fluxL[idx]) + (sim.fluxR[idx] - inL)) / std::max(sim.cellH, 0.05f);
                        const float vy = 0.5f * ((inU - sim.fluxD[idx]) + (sim.fluxU[idx] - inD)) / std::max(sim.cellW, 0.05f);
                        const float sm = std::clamp(fd.velocitySmooth, 0.0f, 0.92f);
                        sim.velX[idx] = glm::mix(vx, sim.velX[idx], sm);
                        sim.velY[idx] = glm::mix(vy, sim.velY[idx], sm);

                        const float spd = std::sqrt(sim.velX[idx] * sim.velX[idx] + sim.velY[idx] * sim.velY[idx]);
                        const float foamGen = std::max(0.0f, spd - 0.16f) * fd.foamRate * subDt * 1.9f;
                        const float foamDec = fd.foamDissolveSpeed * subDt * 0.45f;
                        sim.foam[idx] = std::clamp(sim.foam[idx] + foamGen - foamDec, 0.0f, 1.0f);

                        // Spawn PS2 splash droplets on high turbulence / cascade cells
                        if (stepIdx == 0 && fd.enableSplashes && newDepth > 0.04f && spd > 0.45f && sim.splashes.size() < 260) {
                            sim.rngState = sim.rngState * 1664525u + 1013904223u;
                            const float rnd = static_cast<float>(sim.rngState & 0xFFFFu) / 65535.0f;
                            if (rnd < fd.splashRate * 0.16f) {
                                const float lx = -halfX + (static_cast<float>(x) + 0.5f) * sim.cellW;
                                const float ly = -halfY + (static_cast<float>(y) + 0.5f) * sim.cellH;
                                const float lz = -sim.maxDepth * 0.5f + sim.groundH[idx] + newDepth;
                                SplashParticle sp;
                                sp.localPos = glm::vec3(lx, ly, lz);
                                sp.vel = glm::vec3(sim.velX[idx] * 1.25f, sim.velY[idx] * 1.25f, (1.6f + spd * 1.1f) * fd.splashVelocityScale);
                                sp.life = 0.55f + rnd * 0.35f;
                                sim.splashes.push_back(sp);
                            }
                        }
                    }
                }
            }
        }

        // Update PS2 splash droplets
        obj.fluidSplashPoints.clear();
        for (size_t i = 0; i < sim.splashes.size();) {
            SplashParticle& sp = sim.splashes[i];
            sp.vel.z -= 9.81f * clampedDt;
            sp.localPos += sp.vel * clampedDt;
            sp.life -= clampedDt;
            if (sp.life <= 0.0f || sp.localPos.z < -sim.maxDepth * 0.5f) {
                sim.splashes[i] = sim.splashes.back();
                sim.splashes.pop_back();
                continue;
            }
            obj.fluidSplashPoints.push_back(sp.localPos);
            ++i;
        }

        RebuildRenderMesh(obj, sim, elapsedSeconds);
    }
}

void FegoFluidWorld::RebuildRenderMesh(SceneObject& containerObj, const ContainerSim& sim, float elapsedSeconds) const {
    containerObj.fluidRenderVertices.clear();
    const int nx = sim.nx;
    const int ny = sim.ny;
    if (nx < 2 || ny < 2) return;

    const FegoFluidData& fd = containerObj.fluid;
    const float halfX = static_cast<float>(nx) * sim.cellW * 0.5f;
    const float halfY = static_cast<float>(ny) * sim.cellH * 0.5f;
    const float localBaseZ = -sim.maxDepth * 0.5f;
    const size_t nCells = static_cast<size_t>(nx * ny);

    // Precompute visual cell surface heights, smoothed normals, and advected flowmap colors
    std::vector<float> surfLocalZ(nCells, localBaseZ);
    std::vector<glm::vec3> cellColors(nCells, fd.shallowColor);
    std::vector<glm::vec3> cellNormals(nCells, glm::vec3(0.0f, 0.0f, 1.0f));

    // Dual-phase flowmap blend parameters for seamless endless rivers, waterfalls & fountains
    const float flowCycle = elapsedSeconds * std::max(fd.timeScale, 0.1f) * 0.95f;
    const float phase0 = flowCycle - std::floor(flowCycle);
    const float phase1 = (flowCycle + 0.5f) - std::floor(flowCycle + 0.5f);
    const float flowBlend = std::abs(2.0f * phase0 - 1.0f);

    for (int y = 0; y < ny; ++y) {
        for (int x = 0; x < nx; ++x) {
            const size_t idx = static_cast<size_t>(y * nx + x);
            const float d = sim.depth[idx];
            const float ripple = (idx < sim.rippleH.size()) ? sim.rippleH[idx] : 0.0f;

            float noise = 0.0f;
            float effFoam = sim.foam[idx];
            if (d > 0.02f) {
                if (fd.bakedFlowmap) {
                    const glm::vec2 uvShift(
                        (sim.velX[idx] / std::max(sim.cellW, 0.08f)) * 0.65f,
                        (sim.velY[idx] / std::max(sim.cellH, 0.08f)) * 0.65f
                    );
                    const float n0 = SampleWaveNoiseBilinear(static_cast<float>(x) - uvShift.x * phase0, static_cast<float>(y) - uvShift.y * phase0, static_cast<float>(nx), static_cast<float>(ny), phase0 * 6.28318f);
                    const float n1 = SampleWaveNoiseBilinear(static_cast<float>(x) - uvShift.x * phase1, static_cast<float>(y) - uvShift.y * phase1, static_cast<float>(nx), static_cast<float>(ny), phase1 * 6.28318f);
                    const float f0 = SampleGridBilinear(sim.foam, nx, ny, static_cast<float>(x) - uvShift.x * phase0, static_cast<float>(y) - uvShift.y * phase0);
                    const float f1 = SampleGridBilinear(sim.foam, nx, ny, static_cast<float>(x) - uvShift.x * phase1, static_cast<float>(y) - uvShift.y * phase1);
                    noise = glm::mix(n0, n1, flowBlend) * std::max(fd.waveNoiseAmp, 0.018f);
                    effFoam = std::clamp(0.45f * sim.foam[idx] + 0.55f * glm::mix(f0, f1, flowBlend), 0.0f, 1.0f);
                } else if (fd.waveNoiseAmp > 1e-4f) {
                    noise = FastHash(x, y, elapsedSeconds) * fd.waveNoiseAmp * 0.45f;
                }
            }

            surfLocalZ[idx] = localBaseZ + sim.groundH[idx] + d + noise + ripple;

            const float dNorm = std::clamp(d / std::max(sim.maxDepth * 0.45f, 0.25f), 0.0f, 1.0f);
            glm::vec3 col = glm::mix(fd.shallowColor, fd.deepColor, dNorm);
            col = glm::mix(col, fd.foamColor, std::clamp(effFoam, 0.0f, 1.0f));
            col *= (1.0f + std::max(fd.emissiveBoost, 0.0f));
            cellColors[idx] = col;
        }
    }

    // Smooth vertex normals computed only across wet neighbors (prevents jagged rock normals from polluting flat water)
    for (int y = 0; y < ny; ++y) {
        for (int x = 0; x < nx; ++x) {
            const size_t idx = static_cast<size_t>(y * nx + x);
            const float zC = surfLocalZ[idx];
            const float zL = (x > 0 && sim.depth[idx - 1] > 0.01f) ? surfLocalZ[idx - 1] : zC;
            const float zR = (x + 1 < nx && sim.depth[idx + 1] > 0.01f) ? surfLocalZ[idx + 1] : zC;
            const float zD = (y > 0 && sim.depth[idx - nx] > 0.01f) ? surfLocalZ[idx - nx] : zC;
            const float zU = (y + 1 < ny && sim.depth[idx + nx] > 0.01f) ? surfLocalZ[idx + nx] : zC;
            const float dx = std::max(sim.cellW * 2.0f, 0.1f);
            const float dy = std::max(sim.cellH * 2.0f, 0.1f);
            cellNormals[idx] = glm::normalize(glm::vec3((zL - zR) / dx, (zD - zU) / dy, 1.0f));
        }
    }

    auto cellXY = [&](int x, int y) -> glm::vec2 {
        return glm::vec2(
            -halfX + (static_cast<float>(x) + 0.5f) * sim.cellW,
            -halfY + (static_cast<float>(y) + 0.5f) * sim.cellH
        );
    };

    containerObj.fluidRenderVertices.reserve(static_cast<size_t>((nx - 1) * (ny - 1) * 6));
    for (int y = 0; y < ny - 1; ++y) {
        for (int x = 0; x < nx - 1; ++x) {
            const size_t i00 = static_cast<size_t>(y * nx + x);
            const size_t i10 = i00 + 1;
            const size_t i01 = i00 + static_cast<size_t>(nx);
            const size_t i11 = i01 + 1;

            const size_t ids[4] = {i00, i10, i11, i01};
            float wetSumZ = 0.0f;
            int wetCount = 0;
            for (size_t id : ids) {
                if (sim.depth[id] >= 0.012f) {
                    wetSumZ += surfLocalZ[id];
                    ++wetCount;
                }
            }
            if (wetCount == 0) continue;
            const float avgWetZ = wetSumZ / static_cast<float>(wetCount);

            // Prevent dry mountain/rock corners above water level from stretching giant vertical blue triangles up cliffs!
            auto cornerZ = [&](size_t id) -> float {
                if (sim.depth[id] >= 0.012f) return surfLocalZ[id];
                const float dryZ = localBaseZ + sim.groundH[id];
                return (dryZ > avgWetZ) ? (avgWetZ - 0.015f) : dryZ;
            };

            const glm::vec2 xy00 = cellXY(x, y);
            const glm::vec2 xy10 = cellXY(x + 1, y);
            const glm::vec2 xy11 = cellXY(x + 1, y + 1);
            const glm::vec2 xy01 = cellXY(x, y + 1);

            const glm::vec3 p00(xy00.x, xy00.y, cornerZ(i00));
            const glm::vec3 p10(xy10.x, xy10.y, cornerZ(i10));
            const glm::vec3 p11(xy11.x, xy11.y, cornerZ(i11));
            const glm::vec3 p01(xy01.x, xy01.y, cornerZ(i01));

            containerObj.fluidRenderVertices.push_back({p00, cellNormals[i00], cellColors[i00]});
            containerObj.fluidRenderVertices.push_back({p10, cellNormals[i10], cellColors[i10]});
            containerObj.fluidRenderVertices.push_back({p11, cellNormals[i11], cellColors[i11]});

            containerObj.fluidRenderVertices.push_back({p00, cellNormals[i00], cellColors[i00]});
            containerObj.fluidRenderVertices.push_back({p11, cellNormals[i11], cellColors[i11]});
            containerObj.fluidRenderVertices.push_back({p01, cellNormals[i01], cellColors[i01]});
        }
    }

    // Fill perimeter skirts cleanly when fillSides is active (clamped strictly to floor <= topZ)
    if (fd.fillSides) {
        auto addWallQuad = [&](const glm::vec3& topA, const glm::vec3& topB, const glm::vec3& n, const glm::vec3& col, float floorZA, float floorZB) {
            const float fA = std::min(floorZA, topA.z);
            const float fB = std::min(floorZB, topB.z);
            if ((topA.z - fA) < 0.01f && (topB.z - fB) < 0.01f) return;
            const glm::vec3 botA(topA.x, topA.y, fA);
            const glm::vec3 botB(topB.x, topB.y, fB);
            containerObj.fluidRenderVertices.push_back({botA, n, col});
            containerObj.fluidRenderVertices.push_back({botB, n, col});
            containerObj.fluidRenderVertices.push_back({topB, n, col});
            containerObj.fluidRenderVertices.push_back({botA, n, col});
            containerObj.fluidRenderVertices.push_back({topB, n, col});
            containerObj.fluidRenderVertices.push_back({topA, n, col});
        };
        auto edgePt = [&](int x, int y, size_t idx, float otherSurfZ) -> glm::vec3 {
            const glm::vec2 xy = cellXY(x, y);
            const float z = (sim.depth[idx] >= 0.012f) ? surfLocalZ[idx] : std::min(localBaseZ + sim.groundH[idx], otherSurfZ);
            return glm::vec3(xy.x, xy.y, z);
        };
        for (int x = 0; x < nx - 1; ++x) {
            const size_t iS0 = static_cast<size_t>(x);
            const size_t iS1 = static_cast<size_t>(x + 1);
            if (sim.depth[iS0] > 0.02f || sim.depth[iS1] > 0.02f) {
                const float refZ = std::max(surfLocalZ[iS0], surfLocalZ[iS1]);
                addWallQuad(edgePt(x, 0, iS0, refZ), edgePt(x + 1, 0, iS1, refZ), {0, -1, 0}, fd.deepColor, localBaseZ + sim.groundH[iS0], localBaseZ + sim.groundH[iS1]);
            }
            const size_t iN0 = static_cast<size_t>((ny - 1) * nx + x);
            const size_t iN1 = iN0 + 1;
            if (sim.depth[iN0] > 0.02f || sim.depth[iN1] > 0.02f) {
                const float refZ = std::max(surfLocalZ[iN0], surfLocalZ[iN1]);
                addWallQuad(edgePt(x + 1, ny - 1, iN1, refZ), edgePt(x, ny - 1, iN0, refZ), {0, 1, 0}, fd.deepColor, localBaseZ + sim.groundH[iN1], localBaseZ + sim.groundH[iN0]);
            }
        }
        for (int y = 0; y < ny - 1; ++y) {
            const size_t iW0 = static_cast<size_t>(y * nx);
            const size_t iW1 = static_cast<size_t>((y + 1) * nx);
            if (sim.depth[iW0] > 0.02f || sim.depth[iW1] > 0.02f) {
                const float refZ = std::max(surfLocalZ[iW0], surfLocalZ[iW1]);
                addWallQuad(edgePt(0, y + 1, iW1, refZ), edgePt(0, y, iW0, refZ), {-1, 0, 0}, fd.deepColor, localBaseZ + sim.groundH[iW1], localBaseZ + sim.groundH[iW0]);
            }
            const size_t iE0 = static_cast<size_t>(y * nx + (nx - 1));
            const size_t iE1 = static_cast<size_t>((y + 1) * nx + (nx - 1));
            if (sim.depth[iE0] > 0.02f || sim.depth[iE1] > 0.02f) {
                const float refZ = std::max(surfLocalZ[iE0], surfLocalZ[iE1]);
                addWallQuad(edgePt(nx - 1, y, iE0, refZ), edgePt(nx - 1, y + 1, iE1, refZ), {1, 0, 0}, fd.deepColor, localBaseZ + sim.groundH[iE0], localBaseZ + sim.groundH[iE1]);
            }
        }
    }
}

} // namespace oge
