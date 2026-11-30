#include "physics/fego_fluid.hpp"

#include "scene/camera.hpp"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace oge {

namespace {

constexpr int kMaxGridDim = 56;
constexpr int kMinGridDim = 8;

float FastHash(int x, int y, float t) {
    const float v = std::sin(static_cast<float>(x) * 12.9898f + static_cast<float>(y) * 78.233f + t * 2.1f) * 43758.5453f;
    return (v - std::floor(v)) * 2.0f - 1.0f;
}

float SampleSceneGroundZAt(
    const Scene& scene,
    const PhysicsWorld* physics,
    uint32_t ignoreFluidId,
    float worldX,
    float worldY,
    float rayTopZ,
    float fallbackBaseZ,
    float maxSearchDist
) {
    if (physics) {
        const RaycastHit hit = physics->RaycastScene(
            scene,
            glm::vec3(worldX, worldY, rayTopZ),
            glm::vec3(0.0f, 0.0f, -1.0f),
            maxSearchDist,
            ignoreFluidId
        );
        if (hit.hit) {
            return hit.position.z;
        }
    }

    float bestZ = fallbackBaseZ;
    for (const auto& obj : scene.objects) {
        if (obj.id == ignoreFluidId || obj.shape == ShapeType::Fluid ||
            obj.shape == ShapeType::Trigger || obj.shape == ShapeType::Light ||
            obj.shape == ShapeType::Audio || obj.shape == ShapeType::Character ||
            obj.shape == ShapeType::Empty || obj.shape == ShapeType::Curve) {
            continue;
        }
        if (obj.pegoType == PegoPhysicsType::WaterVolume) continue;

        float dist = 0.0f;
        glm::vec3 wHit(0.0f);
        if (IntersectRaySceneObject(glm::vec3(worldX, worldY, rayTopZ), glm::vec3(0.0f, 0.0f, -1.0f), scene, obj, dist, &wHit, nullptr)) {
            if (dist <= maxSearchDist) {
                bestZ = std::max(bestZ, wHit.z);
            }
        }
    }
    return bestZ;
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
}

void FegoFluidWorld::BuildFromScene(Scene& scene, const PhysicsWorld* physics) {
    Clear();
    for (auto& obj : scene.objects) {
        if (obj.shape != ShapeType::Fluid || obj.fluid.role != FegoFluidRole::Container) {
            obj.fluidRenderVertices.clear();
            obj.fluidSplashPoints.clear();
            continue;
        }
        InitContainerFromScene(scene, obj, physics);
    }
}

void FegoFluidWorld::InitContainerFromScene(const Scene& scene, SceneObject& containerObj, const PhysicsWorld* physics) {
    FegoFluidData& fd = containerObj.fluid;
    const glm::vec3 absScale = glm::max(glm::abs(containerObj.scale), glm::vec3(0.1f));
    const float worldSpanX = std::max(fd.sizeX * absScale.x, 1.0f);
    const float worldSpanY = std::max(fd.sizeY * absScale.y, 1.0f);
    const float worldMaxZ = std::max(fd.maxDepth * absScale.z, 0.5f);

    containerObj.halfExtents = glm::vec3(fd.sizeX * 0.5f, fd.sizeY * 0.5f, fd.maxDepth * 0.5f);

    const int nx = std::clamp(static_cast<int>(std::lround(worldSpanX * fd.ps2Resolution)), kMinGridDim, kMaxGridDim);
    const int ny = std::clamp(static_cast<int>(std::lround(worldSpanY * fd.ps2Resolution)), kMinGridDim, kMaxGridDim);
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

    const glm::quat contRot = glm::normalize(containerObj.rotation);
    const float halfX = worldSpanX * 0.5f;
    const float halfY = worldSpanY * 0.5f;
    const float contTopZ = sim.baseZ + worldMaxZ;

    // Bake height-field ground & apply Initial fluid volumes
    for (int y = 0; y < ny; ++y) {
        const float ly = -halfY + (static_cast<float>(y) + 0.5f) * sim.cellH;
        for (int x = 0; x < nx; ++x) {
            const float lx = -halfX + (static_cast<float>(x) + 0.5f) * sim.cellW;
            const glm::vec3 wBase = containerObj.position + contRot * glm::vec3(lx, ly, 0.0f);
            const size_t idx = static_cast<size_t>(y * nx + x);

            const float gWorldZ = SampleSceneGroundZAt(scene, physics, containerObj.id, wBase.x, wBase.y, contTopZ, sim.baseZ, worldMaxZ + 0.05f);
            const float gLocal = std::clamp(gWorldZ - sim.baseZ, 0.0f, worldMaxZ);
            sim.groundH[idx] = gLocal;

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

void FegoFluidWorld::Step(Scene& scene, const PhysicsWorld* physics, float dt, float elapsedSeconds) {
    if (dt <= 0.0f) return;
    const float clampedDt = std::min(dt, 0.05f);

    for (auto& obj : scene.objects) {
        if (obj.shape != ShapeType::Fluid || obj.fluid.role != FegoFluidRole::Container) continue;
        auto it = containers_.find(obj.id);
        const glm::vec3 absScale = glm::max(glm::abs(obj.scale), glm::vec3(0.1f));
        const int wantNx = std::clamp(static_cast<int>(std::lround(obj.fluid.sizeX * absScale.x * obj.fluid.ps2Resolution)), kMinGridDim, kMaxGridDim);
        const int wantNy = std::clamp(static_cast<int>(std::lround(obj.fluid.sizeY * absScale.y * obj.fluid.ps2Resolution)), kMinGridDim, kMaxGridDim);

        if (it == containers_.end() || obj.fluid.resetRequested ||
            it->second.nx != wantNx || it->second.ny != wantNy ||
            std::abs(it->second.maxDepth - obj.fluid.maxDepth * absScale.z) > 0.05f) {
            InitContainerFromScene(scene, obj, physics);
            it = containers_.find(obj.id);
            if (it == containers_.end()) continue;
        }

        if (!scene.fegoSimulationActive) continue;

        ContainerSim& sim = it->second;
        obj.halfExtents = glm::vec3(obj.fluid.sizeX * 0.5f, obj.fluid.sizeY * 0.5f, obj.fluid.maxDepth * 0.5f);
        sim.baseZ = obj.position.z - sim.maxDepth * 0.5f;

        const FegoFluidData& fd = obj.fluid;
        const float effDt = clampedDt * std::clamp(fd.timeScale, 0.05f, 3.0f);
        const int subSteps = 2;
        const float subDt = effDt / static_cast<float>(subSteps);
        const glm::quat contRot = glm::normalize(obj.rotation);
        const glm::quat invContRot = glm::inverse(contRot);
        const float halfX = static_cast<float>(sim.nx) * sim.cellW * 0.5f;
        const float halfY = static_cast<float>(sim.ny) * sim.cellH * 0.5f;
        const float area = sim.cellW * sim.cellH;
        const float pipeLen = std::max(std::min(sim.cellW, sim.cellH), 0.1f);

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

                for (int y = yMin; y <= yMax; ++y) {
                    const float ly = -halfY + (static_cast<float>(y) + 0.5f) * sim.cellH;
                    for (int x = xMin; x <= xMax; ++x) {
                        const float lx = -halfX + (static_cast<float>(x) + 0.5f) * sim.cellW;
                        const glm::vec3 wCell = obj.position + contRot * glm::vec3(lx, ly, 0.0f);
                        const glm::vec3 testPt(wCell.x, wCell.y, vol.position.z);
                        if (!PointInsideVolumeBox(vol, testPt)) continue;

                        const size_t idx = static_cast<size_t>(y * sim.nx + x);
                        if (vol.fluid.role == FegoFluidRole::Inflow) {
                            const float headRoom = std::max(0.0f, sim.maxDepth - sim.groundH[idx] - sim.depth[idx]);
                            const float add = std::min(vol.fluid.emitRateMetersPerSec * subDt, headRoom);
                            sim.depth[idx] += add;
                            sim.foam[idx] = std::min(1.0f, sim.foam[idx] + add * fd.foamRate * 1.4f);
                            sim.velX[idx] += vol.fluid.inflowVelocity.x * subDt * 0.8f;
                            sim.velY[idx] += vol.fluid.inflowVelocity.y * subDt * 0.8f;
                        } else {
                            sim.depth[idx] = std::max(0.0f, sim.depth[idx] - vol.fluid.emitRateMetersPerSec * subDt);
                        }
                    }
                }
            }

            // 2. Effectors + Moving Scene Objects (PEGO Dynamic/Kinematic + Character) displace fluid!
            for (const auto& effObj : scene.objects) {
                const bool isExplicitEff = (effObj.shape == ShapeType::Fluid && effObj.fluid.role == FegoFluidRole::Effector);
                const bool isDynamicActor = (effObj.shape == ShapeType::Character) ||
                    (effObj.physicsEnabled && (effObj.pegoType == PegoPhysicsType::Dynamic || effObj.pegoType == PegoPhysicsType::Kinematic));
                if (!isExplicitEff && !isDynamicActor) continue;
                if (effObj.id == obj.id) continue;

                const glm::vec3 prevPos = sim.prevBodyPositions.count(effObj.id) ? sim.prevBodyPositions[effObj.id] : effObj.position;
                const glm::vec3 moveDelta = effObj.position - prevPos;
                sim.prevBodyPositions[effObj.id] = effObj.position;
                const float moveSpeed = (stepIdx == subSteps - 1) ? 0.0f : (glm::length(glm::vec2(moveDelta.x, moveDelta.y)) / std::max(subDt, 1e-4f));
                const float strength = isExplicitEff ? effObj.fluid.effectorStrength : 0.9f;
                if (stepIdx == 0 && (isExplicitEff || moveSpeed > 0.08f)) {
                    const glm::vec3 localP = invContRot * (effObj.position - obj.position);
                    const float effRad = std::clamp(
                        std::max(effObj.halfExtents.x * std::abs(effObj.scale.x), effObj.halfExtents.y * std::abs(effObj.scale.y)),
                        0.35f, 3.5f
                    );
                    const int x0 = std::max(1, static_cast<int>((localP.x - effRad + halfX) / sim.cellW));
                    const int x1 = std::min(sim.nx - 2, static_cast<int>((localP.x + effRad + halfX) / sim.cellW));
                    const int y0 = std::max(1, static_cast<int>((localP.y - effRad + halfY) / sim.cellH));
                    const int y1 = std::min(sim.ny - 2, static_cast<int>((localP.y + effRad + halfY) / sim.cellH));
                    for (int y = y0; y <= y1; ++y) {
                        const float ly = -halfY + (static_cast<float>(y) + 0.5f) * sim.cellH;
                        for (int x = x0; x <= x1; ++x) {
                            const float lx = -halfX + (static_cast<float>(x) + 0.5f) * sim.cellW;
                            const glm::vec2 diff(lx - localP.x, ly - localP.y);
                            const float d = glm::length(diff);
                            if (d > effRad) continue;
                            const size_t idx = static_cast<size_t>(y * sim.nx + x);
                            const float surfWorldZ = sim.baseZ + sim.groundH[idx] + sim.depth[idx];
                            if (effObj.position.z - effObj.halfExtents.z * 2.0f > surfWorldZ || sim.depth[idx] < 0.02f) continue;

                            const glm::vec2 pushDir = (d > 1e-3f) ? (diff / d) : glm::vec2(1.0f, 0.0f);
                            const float pulse = (1.0f - d / effRad) * strength * std::max(moveSpeed * 0.18f, isExplicitEff ? 0.35f : 0.0f);
                            sim.fluxR[idx] += std::max(0.0f, pushDir.x) * pulse * subDt;
                            sim.fluxL[idx] += std::max(0.0f, -pushDir.x) * pulse * subDt;
                            sim.fluxU[idx] += std::max(0.0f, pushDir.y) * pulse * subDt;
                            sim.fluxD[idx] += std::max(0.0f, -pushDir.y) * pulse * subDt;
                            sim.foam[idx] = std::min(1.0f, sim.foam[idx] + pulse * fd.foamRate * 0.25f);
                        }
                    }
                }
            }

            // 3. Shallow-water virtual pipe flux update (strict mass conservation)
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

                    sim.fluxR[idx] = (x + 1 < sim.nx) ? std::max(0.0f, sim.fluxR[idx] * dampMul + (surfCur - (sim.groundH[idx + 1] + sim.depth[idx + 1])) * k) : 0.0f;
                    sim.fluxL[idx] = (x > 0) ? std::max(0.0f, sim.fluxL[idx] * dampMul + (surfCur - (sim.groundH[idx - 1] + sim.depth[idx - 1])) * k) : 0.0f;
                    sim.fluxU[idx] = (y + 1 < sim.ny) ? std::max(0.0f, sim.fluxU[idx] * dampMul + (surfCur - (sim.groundH[idx + sim.nx] + sim.depth[idx + sim.nx])) * k) : 0.0f;
                    sim.fluxD[idx] = (y > 0) ? std::max(0.0f, sim.fluxD[idx] * dampMul + (surfCur - (sim.groundH[idx - sim.nx] + sim.depth[idx - sim.nx])) * k) : 0.0f;

                    const float outSum = sim.fluxR[idx] + sim.fluxL[idx] + sim.fluxU[idx] + sim.fluxD[idx];
                    if (outSum > 1e-6f) {
                        const float maxOut = hCur * area * 0.95f;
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

                    const float vx = 0.5f * ((inR - sim.fluxL[idx]) + (sim.fluxR[idx] - inL));
                    const float vy = 0.5f * ((inU - sim.fluxD[idx]) + (sim.fluxU[idx] - inD));
                    const float sm = std::clamp(fd.velocitySmooth, 0.0f, 0.92f);
                    sim.velX[idx] = glm::mix(vx, sim.velX[idx], sm);
                    sim.velY[idx] = glm::mix(vy, sim.velY[idx], sm);

                    const float spd = std::sqrt(sim.velX[idx] * sim.velX[idx] + sim.velY[idx] * sim.velY[idx]);
                    const float foamGen = std::max(0.0f, spd - 0.14f) * fd.foamRate * subDt * 2.2f;
                    const float foamDec = fd.foamDissolveSpeed * subDt * 0.45f;
                    sim.foam[idx] = std::clamp(sim.foam[idx] + foamGen - foamDec, 0.0f, 1.0f);

                    // Spawn PS2 splash droplets on high turbulence cells
                    if (stepIdx == 0 && fd.enableSplashes && newDepth > 0.04f && spd > 0.45f && sim.splashes.size() < 260) {
                        sim.rngState = sim.rngState * 1664525u + 1013904223u;
                        const float rnd = static_cast<float>(sim.rngState & 0xFFFFu) / 65535.0f;
                        if (rnd < fd.splashRate * 0.18f) {
                            const float lx = -halfX + (static_cast<float>(x) + 0.5f) * sim.cellW;
                            const float ly = -halfY + (static_cast<float>(y) + 0.5f) * sim.cellH;
                            const float lz = -sim.maxDepth * 0.5f + sim.groundH[idx] + newDepth;
                            SplashParticle sp;
                            sp.localPos = glm::vec3(lx, ly, lz);
                            sp.vel = glm::vec3(sim.velX[idx] * 1.4f, sim.velY[idx] * 1.4f, (1.8f + spd * 1.3f) * fd.splashVelocityScale);
                            sp.life = 0.55f + rnd * 0.35f;
                            sim.splashes.push_back(sp);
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

    auto cellPos = [&](int x, int y) -> glm::vec3 {
        const size_t idx = static_cast<size_t>(y * nx + x);
        const float noise = (fd.waveNoiseAmp > 1e-4f && sim.depth[idx] > 0.03f)
            ? FastHash(x, y, elapsedSeconds) * fd.waveNoiseAmp * 0.5f
            : 0.0f;
        const float z = localBaseZ + sim.groundH[idx] + sim.depth[idx] + noise;
        return glm::vec3(
            -halfX + (static_cast<float>(x) + 0.5f) * sim.cellW,
            -halfY + (static_cast<float>(y) + 0.5f) * sim.cellH,
            z
        );
    };

    auto cellColor = [&](int x, int y) -> glm::vec3 {
        const size_t idx = static_cast<size_t>(y * nx + x);
        const float dNorm = std::clamp(sim.depth[idx] / std::max(sim.maxDepth * 0.45f, 0.25f), 0.0f, 1.0f);
        glm::vec3 col = glm::mix(fd.shallowColor, fd.deepColor, dNorm);
        col = glm::mix(col, fd.foamColor, std::clamp(sim.foam[idx], 0.0f, 1.0f));
        col *= (1.0f + std::max(fd.emissiveBoost, 0.0f));
        return col;
    };

    containerObj.fluidRenderVertices.reserve(static_cast<size_t>((nx - 1) * (ny - 1) * 6));
    for (int y = 0; y < ny - 1; ++y) {
        for (int x = 0; x < nx - 1; ++x) {
            const size_t i00 = static_cast<size_t>(y * nx + x);
            const size_t i10 = i00 + 1;
            const size_t i01 = i00 + static_cast<size_t>(nx);
            const size_t i11 = i01 + 1;

            const float maxD = std::max({sim.depth[i00], sim.depth[i10], sim.depth[i01], sim.depth[i11]});
            if (maxD < 0.015f) continue;

            const glm::vec3 p00 = cellPos(x, y);
            const glm::vec3 p10 = cellPos(x + 1, y);
            const glm::vec3 p11 = cellPos(x + 1, y + 1);
            const glm::vec3 p01 = cellPos(x, y + 1);

            const glm::vec3 c00 = cellColor(x, y);
            const glm::vec3 c10 = cellColor(x + 1, y);
            const glm::vec3 c11 = cellColor(x + 1, y + 1);
            const glm::vec3 c01 = cellColor(x, y + 1);

            const glm::vec3 cr1 = glm::cross(p10 - p00, p11 - p00);
            const glm::vec3 cr2 = glm::cross(p11 - p00, p01 - p00);
            const glm::vec3 n1 = (glm::length(cr1) > 1e-6f) ? glm::normalize(cr1) : glm::vec3(0, 0, 1);
            const glm::vec3 n2 = (glm::length(cr2) > 1e-6f) ? glm::normalize(cr2) : glm::vec3(0, 0, 1);

            containerObj.fluidRenderVertices.push_back({p00, n1, c00});
            containerObj.fluidRenderVertices.push_back({p10, n1, c10});
            containerObj.fluidRenderVertices.push_back({p11, n1, c11});

            containerObj.fluidRenderVertices.push_back({p00, n2, c00});
            containerObj.fluidRenderVertices.push_back({p11, n2, c11});
            containerObj.fluidRenderVertices.push_back({p01, n2, c01});
        }
    }

    // Fill perimeter skirts cleanly when fillSides is active (matches Cell Fluids container wall option)
    if (fd.fillSides) {
        auto addWallQuad = [&](const glm::vec3& topA, const glm::vec3& topB, const glm::vec3& n, const glm::vec3& col, float floorZA, float floorZB) {
            const glm::vec3 botA(topA.x, topA.y, floorZA);
            const glm::vec3 botB(topB.x, topB.y, floorZB);
            containerObj.fluidRenderVertices.push_back({botA, n, col});
            containerObj.fluidRenderVertices.push_back({botB, n, col});
            containerObj.fluidRenderVertices.push_back({topB, n, col});
            containerObj.fluidRenderVertices.push_back({botA, n, col});
            containerObj.fluidRenderVertices.push_back({topB, n, col});
            containerObj.fluidRenderVertices.push_back({topA, n, col});
        };
        for (int x = 0; x < nx - 1; ++x) {
            const size_t iS0 = static_cast<size_t>(x);
            const size_t iS1 = static_cast<size_t>(x + 1);
            if (sim.depth[iS0] > 0.02f || sim.depth[iS1] > 0.02f) {
                addWallQuad(cellPos(x, 0), cellPos(x + 1, 0), {0, -1, 0}, fd.deepColor, localBaseZ + sim.groundH[iS0], localBaseZ + sim.groundH[iS1]);
            }
            const size_t iN0 = static_cast<size_t>((ny - 1) * nx + x);
            const size_t iN1 = iN0 + 1;
            if (sim.depth[iN0] > 0.02f || sim.depth[iN1] > 0.02f) {
                addWallQuad(cellPos(x + 1, ny - 1), cellPos(x, ny - 1), {0, 1, 0}, fd.deepColor, localBaseZ + sim.groundH[iN1], localBaseZ + sim.groundH[iN0]);
            }
        }
        for (int y = 0; y < ny - 1; ++y) {
            const size_t iW0 = static_cast<size_t>(y * nx);
            const size_t iW1 = static_cast<size_t>((y + 1) * nx);
            if (sim.depth[iW0] > 0.02f || sim.depth[iW1] > 0.02f) {
                addWallQuad(cellPos(0, y + 1), cellPos(0, y), {-1, 0, 0}, fd.deepColor, localBaseZ + sim.groundH[iW1], localBaseZ + sim.groundH[iW0]);
            }
            const size_t iE0 = static_cast<size_t>(y * nx + (nx - 1));
            const size_t iE1 = static_cast<size_t>((y + 1) * nx + (nx - 1));
            if (sim.depth[iE0] > 0.02f || sim.depth[iE1] > 0.02f) {
                addWallQuad(cellPos(nx - 1, y), cellPos(nx - 1, y + 1), {1, 0, 0}, fd.deepColor, localBaseZ + sim.groundH[iE0], localBaseZ + sim.groundH[iE1]);
            }
        }
    }
}

} // namespace oge
