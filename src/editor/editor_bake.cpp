// Light baking ("Hornear") and wall-trigger proxy generation.
// Moved verbatim from src/main.cpp during the Step 3 reorganisation (no behaviour change).

#include "editor/editor_actions.hpp"

#include "animation/scene_evaluator.hpp"
#include "audio/audio_engine.hpp"
#include "character/fbx_importer.hpp"
#include "core/file_dialog.hpp"
#include "core/gl_loader.hpp"
#include "core/paths.hpp"
#include "environment/env_systems.hpp"
#include "export/game_exporter.hpp"
#include "import/blend_importer.hpp"
#include "material/light_baker.hpp"
#include "material/ogre_material.hpp"
#include "material/texture_manager.hpp"
#include "physics/boge_world.hpp"
#include "physics/fego_fluid.hpp"
#include "physics/physics_world.hpp"
#include "render/renderer.hpp"
#include "runtime/game_pack.hpp"
#include "runtime/game_runner.hpp"
#include "scene/camera.hpp"
#include "scene/demo_scene.hpp"
#include "scene/oge_format.hpp"
#include "scene/scene.hpp"
#include "tests/test_report.hpp"
#include "ui/editor_ui.hpp"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace oge_editor {

void SyncBakedLightsAtFrame(AppState& state, float frame) {
    oge::SyncBakedLightsForScene(state.animatedBakedLights, frame, state.renderer);
}

bool IsBakeProtectedObject(const oge::SceneObject& obj) {
    return obj.shape == oge::ShapeType::Light ||
           obj.shape == oge::ShapeType::Curve ||
           obj.shape == oge::ShapeType::Empty ||
           obj.shape == oge::ShapeType::Trigger ||
           obj.shape == oge::ShapeType::Audio ||
           obj.shape == oge::ShapeType::Fluid ||
           obj.shape == oge::ShapeType::GodRay ||
           obj.shape == oge::ShapeType::Character ||
           obj.shape == oge::ShapeType::Npc ||
           obj.pegoType == oge::PegoPhysicsType::WaterVolume;
}

bool HasAnyNonBaseSurfaceNode(const oge::OgreMaterialGraph& g) {
    for (const auto& n : g.nodes) {
        if (n.type == oge::OgreNodeType::Metal || n.type == oge::OgreNodeType::Glass ||
            n.type == oge::OgreNodeType::Water || n.type == oge::OgreNodeType::Emissive ||
            n.type == oge::OgreNodeType::Fur || n.type == oge::OgreNodeType::Volume) {
            return true;
        }
    }
    return false;
}

bool IsMaterialBakeableBase(const oge::OgreMaterialLibrary& materials, uint32_t materialId) {
    const auto ev = materials.EvaluateSurface(materialId);
    const oge::OgreMaterialGraph* existingG = materials.FindGraph(materialId);
    if (ev.hasCustomSurface && ev.surfaceType != oge::OgreNodeType::Base) {
        return false;
    }
    if (!ev.hasCustomSurface && existingG && HasAnyNonBaseSurfaceNode(*existingG)) {
        return false;
    }
    return true;
}

void RunBakeLights(AppState& state, uint32_t materialId) {
    oge::OgreMaterialGraph& graph = state.materials.GetOrCreateGraph(materialId);
    const oge::EvaluatedOgreSurface surf = state.materials.EvaluateSurface(materialId);
    if (!surf.useLightBaker || !IsMaterialBakeableBase(state.materials, materialId)) return;

    int lightCount = 0;
    for (const auto& obj : state.scene.objects) {
        if (obj.shape == oge::ShapeType::Light) ++lightCount;
    }

    int totalVerts = 0;
    size_t bakedFramesCount = 1;
    for (const auto& obj : state.scene.objects) {
        if (IsBakeProtectedObject(obj)) {
            continue;
        }
        bool usesMat = (obj.materialId == materialId);
        if (!usesMat) {
            for (uint32_t sid : obj.materialSlots) {
                if (sid == materialId) {
                    usesMat = true;
                    break;
                }
            }
        }
        if (!usesMat) continue;

        auto frames = oge::LightBaker::BakeObjectAnimated(state.scene, obj.id);
        if (!frames.empty()) {
            bakedFramesCount = std::max(bakedFramesCount, frames.size());
            totalVerts += static_cast<int>(frames.front().colors.size());
            state.animatedBakedLights[obj.id] = std::move(frames);
        }
    }

    SyncBakedLightsAtFrame(state, state.scene.timeline.currentFrame);

    if (oge::OgreNode* baker = graph.FindNode(surf.lightBakerNodeId)) {
        baker->bakedReady = true;
        baker->bakedVertexCount = totalVerts;
        baker->bakedLightCount = lightCount;
    }

    if (bakedFramesCount > 1) {
        state.statusMessage = "Luces horneadas (" + std::to_string(bakedFramesCount) + " frames animados, " +
                              std::to_string(lightCount) + " luces)";
    } else {
        state.statusMessage = "Luces horneadas (" + std::to_string(totalVerts) + " vertices, " +
                              std::to_string(lightCount) + " luces)";
    }
    state.statusIsError = false;
}

void RunBakeAllSceneLights(AppState& state) {
    int lightCount = 0;
    for (const auto& obj : state.scene.objects) {
        if (obj.shape == oge::ShapeType::Light) ++lightCount;
    }

    int bakedObjs = 0;
    int skippedNonBase = 0;
    int totalVerts = 0;
    size_t maxFrames = 1;
    for (const auto& obj : state.scene.objects) {
        if (IsBakeProtectedObject(obj)) {
            state.animatedBakedLights.erase(obj.id);
            if (obj.pegoType == oge::PegoPhysicsType::WaterVolume) {
                const auto wEv = state.materials.EvaluateSurface(obj.materialId);
                const oge::OgreMaterialGraph* wg = state.materials.FindGraph(obj.materialId);
                // If an earlier bake accidentally stamped a textureless Base+LightBaker onto WaterVolume, restore default water shader
                if (wg && wg->nodes.size() <= 3 && wEv.hasCustomSurface &&
                    wEv.surfaceType == oge::OgreNodeType::Base && wEv.useLightBaker && wEv.colorTexId == 0) {
                    state.materials.RemoveGraph(obj.materialId);
                }
                ++skippedNonBase;
            }
            continue;
        }

        // Collect Base/default materials used by this object; NEVER overwrite Metal/Glass/Water/Emissive/Fur/Volume!
        std::vector<uint32_t> candidateMatIds;
        candidateMatIds.push_back(obj.materialId);
        for (uint32_t sid : obj.materialSlots) {
            if (sid != 0 && std::find(candidateMatIds.begin(), candidateMatIds.end(), sid) == candidateMatIds.end()) {
                candidateMatIds.push_back(sid);
            }
        }

        std::vector<uint32_t> bakeableMatIds;
        for (uint32_t mid : candidateMatIds) {
            if (IsMaterialBakeableBase(state.materials, mid)) {
                bakeableMatIds.push_back(mid);
            }
        }

        if (bakeableMatIds.empty()) {
            state.animatedBakedLights.erase(obj.id);
            ++skippedNonBase;
            continue;
        }

        auto frames = oge::LightBaker::BakeObjectAnimated(state.scene, obj.id);
        if (frames.empty()) continue;

        maxFrames = std::max(maxFrames, frames.size());
        const int vCount = static_cast<int>(frames.front().colors.size());
        totalVerts += vCount;
        state.animatedBakedLights[obj.id] = std::move(frames);
        ++bakedObjs;

        // Ensure ONLY Base/default materials connect a LightBaker node (preserving all non-Base shaders)
        for (uint32_t mid : bakeableMatIds) {
            auto& g = state.materials.GetOrCreateGraph(mid);
            auto eval = state.materials.EvaluateSurface(mid);
            if (!eval.useLightBaker) {
                uint32_t surfaceId = 0;
                for (const auto& n : g.nodes) {
                    if (n.type == oge::OgreNodeType::Base) {
                        surfaceId = n.id;
                        break;
                    }
                }
                if (surfaceId == 0) {
                    surfaceId = g.AddNode(oge::OgreNodeType::Base, {0.0f, 0.0f});
                    if (oge::OgreNode* newBase = g.FindNode(surfaceId)) {
                        newBase->baseColor = obj.color;
                    }
                    g.AddOrReplaceLink(surfaceId, 0, 1, 0);
                }
                uint32_t bakerId = 0;
                for (const auto& n : g.nodes) {
                    if (n.type == oge::OgreNodeType::LightBaker) {
                        bakerId = n.id;
                        break;
                    }
                }
                if (bakerId == 0) {
                    bakerId = g.AddNode(oge::OgreNodeType::LightBaker, {-230.0f, -40.0f});
                }
                g.AddOrReplaceLink(bakerId, 0, surfaceId, 4);
            }
            for (auto& n : g.nodes) {
                if (n.type == oge::OgreNodeType::LightBaker) {
                    n.bakedReady = true;
                    n.bakedVertexCount = vCount;
                    n.bakedLightCount = lightCount;
                }
            }
        }
    }

    state.renderer.ClearBakedLighting();
    SyncBakedLightsAtFrame(state, state.scene.timeline.currentFrame);
    state.statusMessage = "Escena horneada (AO + Rebote): " + std::to_string(bakedObjs) + " objetos Base, " +
                          std::to_string(totalVerts) + " vertices (" + std::to_string(maxFrames) + " frames" +
                          (skippedNonBase > 0 ? (", " + std::to_string(skippedNonBase) + " no-Base intactos") : "") + ")";
    state.statusIsError = false;
}

oge::MeshAsset BuildWallTriggerProxyMeshAsset(const oge::MeshAsset& src, uint32_t newAssetId) {
    oge::MeshAsset proxy;
    proxy.id = newAssetId;
    proxy.boundsMin = glm::vec3(1e9f);
    proxy.boundsMax = glm::vec3(-1e9f);

    const size_t srcTriCount = src.vertices.size() / 3;
    std::vector<glm::vec3> triPos;
    triPos.reserve(std::min<size_t>(srcTriCount, 240u) * 3u);

    constexpr size_t kMaxProxyTris = 220u;
    if (srcTriCount == 0) {
        return proxy;
    }

    if (srcTriCount <= kMaxProxyTris) {
        for (size_t i = 0; i + 2 < src.vertices.size(); i += 3) {
            triPos.push_back(src.vertices[i].position);
            triPos.push_back(src.vertices[i + 1].position);
            triPos.push_back(src.vertices[i + 2].position);
        }
    } else {
        // High-poly mesh approximation: 3D voxel vertex clustering down to <= kMaxProxyTris unique triangles
        const glm::vec3 bMin = src.boundsMin;
        const glm::vec3 bMax = src.boundsMax;
        const glm::vec3 bExt = glm::max(bMax - bMin, glm::vec3(0.01f));

        auto buildClustered = [&](int gridRes, std::vector<glm::vec3>& outPos) {
            outPos.clear();
            struct CellAccum {
                glm::vec3 posSum{0.0f};
                uint32_t count = 0;
            };
            std::unordered_map<uint32_t, CellAccum> cells;
            cells.reserve(src.vertices.size() / 2);

            auto cellKeyFor = [&](const glm::vec3& p) -> uint32_t {
                const glm::vec3 u = glm::clamp((p - bMin) / bExt, glm::vec3(0.0f), glm::vec3(0.9999f));
                const uint32_t gx = static_cast<uint32_t>(u.x * static_cast<float>(gridRes));
                const uint32_t gy = static_cast<uint32_t>(u.y * static_cast<float>(gridRes));
                const uint32_t gz = static_cast<uint32_t>(u.z * static_cast<float>(gridRes));
                return (gz * static_cast<uint32_t>(gridRes) + gy) * static_cast<uint32_t>(gridRes) + gx;
            };

            for (size_t i = 0; i + 2 < src.vertices.size(); i += 3) {
                for (int k = 0; k < 3; ++k) {
                    const glm::vec3& p = src.vertices[i + static_cast<size_t>(k)].position;
                    auto& c = cells[cellKeyFor(p)];
                    c.posSum += p;
                    ++c.count;
                }
            }

            std::unordered_set<uint64_t> seenTris;
            seenTris.reserve(kMaxProxyTris * 2);
            for (size_t i = 0; i + 2 < src.vertices.size(); i += 3) {
                const uint32_t k0 = cellKeyFor(src.vertices[i].position);
                const uint32_t k1 = cellKeyFor(src.vertices[i + 1].position);
                const uint32_t k2 = cellKeyFor(src.vertices[i + 2].position);
                if (k0 == k1 || k1 == k2 || k2 == k0) continue;

                uint32_t a = k0, b = k1, c = k2;
                if (a > b) std::swap(a, b);
                if (b > c) std::swap(b, c);
                if (a > b) std::swap(a, b);
                const uint64_t triHash = (static_cast<uint64_t>(a) << 40) | (static_cast<uint64_t>(b) << 20) | static_cast<uint64_t>(c);
                if (!seenTris.insert(triHash).second) continue;

                const auto& ca = cells[k0];
                const auto& cb = cells[k1];
                const auto& cc = cells[k2];
                const glm::vec3 va = ca.posSum / static_cast<float>(ca.count);
                const glm::vec3 vb = cb.posSum / static_cast<float>(cb.count);
                const glm::vec3 vc = cc.posSum / static_cast<float>(cc.count);
                if (glm::length(glm::cross(vb - va, vc - va)) < 1e-6f) continue;

                outPos.push_back(va);
                outPos.push_back(vb);
                outPos.push_back(vc);
                if (outPos.size() / 3 >= kMaxProxyTris) {
                    return;
                }
            }
        };

        for (int res : {9, 7, 5}) {
            std::vector<glm::vec3> cand;
            buildClustered(res, cand);
            if (!cand.empty() && cand.size() / 3 <= kMaxProxyTris) {
                triPos = std::move(cand);
                if (triPos.size() / 3 >= 24u || res == 5) {
                    break;
                }
            }
        }
        if (triPos.size() < 3) {
            // Fallback clean 12-triangle bounding envelope if clustering collapsed thin geometry
            const glm::vec3 p000(bMin.x, bMin.y, bMin.z), p100(bMax.x, bMin.y, bMin.z);
            const glm::vec3 p110(bMax.x, bMax.y, bMin.z), p010(bMin.x, bMax.y, bMin.z);
            const glm::vec3 p001(bMin.x, bMin.y, bMax.z), p101(bMax.x, bMin.y, bMax.z);
            const glm::vec3 p111(bMax.x, bMax.y, bMax.z), p011(bMin.x, bMax.y, bMax.z);
            auto addQuad = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d) {
                triPos.push_back(a); triPos.push_back(b); triPos.push_back(c);
                triPos.push_back(a); triPos.push_back(c); triPos.push_back(d);
            };
            addQuad(p000, p010, p110, p100);
            addQuad(p001, p101, p111, p011);
            addQuad(p000, p100, p101, p001);
            addQuad(p100, p110, p111, p101);
            addQuad(p110, p010, p011, p111);
            addQuad(p010, p000, p001, p011);
        }
    }

    // Smooth-weld positions at 1mm grid so wall envelope expands cleanly outward along welded vertex normals
    auto posHash = [](const glm::vec3& p) -> uint64_t {
        const auto qx = static_cast<int64_t>(std::llround(p.x * 1000.0)) + 1048576;
        const auto qy = static_cast<int64_t>(std::llround(p.y * 1000.0)) + 1048576;
        const auto qz = static_cast<int64_t>(std::llround(p.z * 1000.0)) + 1048576;
        return (static_cast<uint64_t>(qx & 0x1FFFFF) << 42) |
               (static_cast<uint64_t>(qy & 0x1FFFFF) << 21) |
               static_cast<uint64_t>(qz & 0x1FFFFF);
    };

    glm::vec3 centroid(0.0f);
    for (const glm::vec3& p : triPos) centroid += p;
    centroid /= static_cast<float>(std::max<size_t>(triPos.size(), 1u));

    std::unordered_map<uint64_t, glm::vec3> weldedNormalSum;
    weldedNormalSum.reserve(triPos.size());
    for (size_t i = 0; i + 2 < triPos.size(); i += 3) {
        const glm::vec3 n = glm::cross(triPos[i + 1] - triPos[i], triPos[i + 2] - triPos[i]);
        const float nLen = glm::length(n);
        const glm::vec3 unitN = (nLen > 1e-6f) ? (n / nLen) : glm::vec3(0.0f, 0.0f, 1.0f);
        for (int k = 0; k < 3; ++k) {
            weldedNormalSum[posHash(triPos[i + static_cast<size_t>(k)])] += unitN;
        }
    }

    constexpr float kOutwardOffsetXY = 0.16f;
    constexpr float kOutwardOffsetZ = 0.06f;
    std::vector<glm::vec3> expandedPos = triPos;
    for (size_t i = 0; i < expandedPos.size(); ++i) {
        const glm::vec3& p = triPos[i];
        glm::vec3 wn = weldedNormalSum[posHash(p)];
        const float wnLen = glm::length(wn);
        if (wnLen > 1e-4f) {
            wn /= wnLen;
        } else {
            const glm::vec3 out = p - centroid;
            wn = (glm::length(out) > 1e-4f) ? glm::normalize(out) : glm::vec3(0.0f, 0.0f, 1.0f);
        }
        expandedPos[i] = p + glm::vec3(wn.x * kOutwardOffsetXY, wn.y * kOutwardOffsetXY, wn.z * kOutwardOffsetZ);
    }

    proxy.vertices.reserve(expandedPos.size());
    for (size_t i = 0; i + 2 < expandedPos.size(); i += 3) {
        const glm::vec3& a = expandedPos[i];
        const glm::vec3& b = expandedPos[i + 1];
        const glm::vec3& c = expandedPos[i + 2];
        const glm::vec3 nRaw = glm::cross(b - a, c - a);
        const glm::vec3 n = (glm::length(nRaw) > 1e-6f) ? glm::normalize(nRaw) : glm::vec3(0.0f, 0.0f, 1.0f);
        for (const glm::vec3& v : {a, b, c}) {
            oge::MeshVertex mv{};
            mv.position = v;
            mv.normal = n;
            proxy.vertices.push_back(mv);
            proxy.boundsMin = glm::min(proxy.boundsMin, v);
            proxy.boundsMax = glm::max(proxy.boundsMax, v);
        }
    }
    return proxy;
}

bool AssignWallTriggerToMeshInScene(
    oge::Scene& scene,
    uint32_t materialId,
    uint32_t targetObjId,
    uint32_t& outTriggerId
) {
    outTriggerId = 0;
    const oge::SceneObject* tgt = scene.FindById(targetObjId);
    if (!tgt || tgt->shape != oge::ShapeType::Mesh) {
        return false;
    }

    uint32_t srcAssetId = tgt->meshAssetId;
    if (const oge::MeshFrame* mf = tgt->FindMeshFrame(tgt->evaluatedFrame)) {
        srcAssetId = mf->meshAssetId;
    }
    const oge::MeshAsset* srcMesh = scene.FindMeshAsset(srcAssetId);
    if (!srcMesh || srcMesh->vertices.size() < 3) {
        return false;
    }

    uint32_t newAssetId = 1;
    for (const auto& ma : scene.meshAssets) {
        newAssetId = std::max(newAssetId, ma.id + 1);
    }
    oge::MeshAsset proxy = BuildWallTriggerProxyMeshAsset(*srcMesh, newAssetId);
    if (proxy.vertices.size() < 3) {
        return false;
    }

    const std::string tgtName = tgt->name;
    const glm::vec3 tgtPos = tgt->position;
    const glm::quat tgtRot = glm::normalize(tgt->rotation);
    const glm::vec3 tgtScale = tgt->scale;
    const glm::vec3 tgtHalfExt = tgt->halfExtents;

    scene.meshAssets.push_back(std::move(proxy));
    const oge::MeshAsset& storedProxy = scene.meshAssets.back();

    oge::SceneObject trigObj;
    trigObj.id = scene.NextObjectId();
    trigObj.materialId = materialId;
    trigObj.name = "Trigger Pared - " + tgtName;
    trigObj.shape = oge::ShapeType::Trigger;
    trigObj.pegoType = oge::PegoPhysicsType::Static;
    trigObj.motion = oge::MotionType::Static;
    trigObj.physicsEnabled = true;
    trigObj.meshAssetId = storedProxy.id;
    trigObj.halfExtents = glm::max((storedProxy.boundsMax - storedProxy.boundsMin) * 0.5f, tgtHalfExt);
    trigObj.trigger.action = oge::TriggerActionType::WallTouchIK;
    trigObj.trigger.targetObjectId = targetObjId;
    trigObj.trigger.lockedToObject = true;
    trigObj.trigger.matchTargetShape = true;
    trigObj.trigger.lockedLocalOffset = glm::vec3(0.0f);
    trigObj.localPosition = tgtPos;
    trigObj.initialPosition = tgtPos;
    trigObj.position = tgtPos;
    trigObj.localRotation = tgtRot;
    trigObj.initialRotation = tgtRot;
    trigObj.rotation = tgtRot;
    trigObj.localScale = tgtScale;
    trigObj.scale = tgtScale;

    outTriggerId = trigObj.id;
    scene.objects.push_back(std::move(trigObj));
    return true;
}

} // namespace oge_editor
