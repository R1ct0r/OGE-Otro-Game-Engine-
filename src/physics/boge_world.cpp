#include "physics/boge_world.hpp"

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include "NvBlast.h"
#include "NvBlastExtAuthoring.h"
#include "NvBlastExtAuthoringBondGenerator.h"
#include "NvBlastExtAuthoringConvexMeshBuilder.h"
#include "NvBlastExtAuthoringFractureTool.h"
#include "NvBlastExtAuthoringMesh.h"
#include "NvBlastExtAuthoringTypes.h"
#include "NvBlastExtDamageShaders.h"
#include "NvBlastExtStressSolver.h"
#include "NvBlastGlobals.h"
#include "NvBlastTk.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <mutex>
#include <numeric>
#include <random>
#include <unordered_map>
#include <unordered_set>

namespace oge {

namespace {

constexpr float kPi = 3.14159265359f;

bool IsEligibleForBoge(ShapeType s) {
    return s == ShapeType::Box ||
           s == ShapeType::Sphere ||
           s == ShapeType::Cylinder ||
           s == ShapeType::Capsule ||
           s == ShapeType::Mesh;
}

class OgeBlastRng final : public Nv::Blast::RandomGeneratorBase {
public:
    explicit OgeBlastRng(int32_t s = 1337) : rng_(static_cast<uint32_t>(s)) {}

    float getRandomValue() override {
        return dist_(rng_);
    }

    void seed(int32_t s) override {
        rng_.seed(static_cast<uint32_t>(s));
    }

private:
    std::mt19937 rng_;
    std::uniform_real_distribution<float> dist_{0.0f, 1.0f};
};

class OgeConvexMeshBuilder final : public Nv::Blast::ConvexMeshBuilder {
public:
    void release() override {
        delete this;
    }

    Nv::Blast::CollisionHull* buildCollisionGeometry(uint32_t verticesCount, const NvcVec3* vertexData) override {
        auto* hull = new Nv::Blast::CollisionHull{};
        if (verticesCount == 0 || !vertexData) {
            hull->pointsCount = 0;
            hull->indicesCount = 0;
            hull->polygonDataCount = 0;
            hull->points = nullptr;
            hull->indices = nullptr;
            hull->polygonData = nullptr;
            return hull;
        }
        hull->pointsCount = verticesCount;
        hull->points = reinterpret_cast<NvcVec3*>(NVBLAST_ALLOC(sizeof(NvcVec3) * verticesCount));
        std::memcpy(hull->points, vertexData, sizeof(NvcVec3) * verticesCount);
        hull->indicesCount = 0;
        hull->indices = nullptr;
        hull->polygonDataCount = 0;
        hull->polygonData = nullptr;
        return hull;
    }

    void releaseCollisionHull(Nv::Blast::CollisionHull* hull) const override {
        if (!hull) return;
        if (hull->points) NVBLAST_FREE(hull->points);
        if (hull->indices) NVBLAST_FREE(hull->indices);
        if (hull->polygonData) NVBLAST_FREE(hull->polygonData);
        delete hull;
    }
};

uint64_t HashCombine(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h;
}

uint32_t FloatBits(float f) {
    uint32_t u = 0;
    std::memcpy(&u, &f, sizeof(u));
    return u;
}

uint64_t ComputeBogeAssetSignature(const Scene& scene, const SceneObject& obj) {
    uint64_t h = 0x517cc1b727220a95ull;
    h = HashCombine(h, static_cast<uint64_t>(obj.shape));
    h = HashCombine(h, obj.meshAssetId);
    h = HashCombine(h, FloatBits(obj.halfExtents.x));
    h = HashCombine(h, FloatBits(obj.halfExtents.y));
    h = HashCombine(h, FloatBits(obj.halfExtents.z));
    h = HashCombine(h, FloatBits(std::abs(obj.scale.x)));
    h = HashCombine(h, FloatBits(std::abs(obj.scale.y)));
    h = HashCombine(h, FloatBits(std::abs(obj.scale.z)));
    h = HashCombine(h, static_cast<uint64_t>(obj.boge.fragmentCount));
    h = HashCombine(h, static_cast<uint64_t>(obj.boge.randomSeed));
    h = HashCombine(h, obj.boge.supportAnchoredBase ? 1ull : 0ull);
    h = HashCombine(h, static_cast<uint64_t>(obj.boge.complexity));
    if (obj.shape == ShapeType::Mesh) {
        if (const MeshAsset* ma = scene.FindMeshAsset(obj.meshAssetId)) {
            h = HashCombine(h, ma->vertices.size());
        }
    }
    return h;
}

void PushTriangle(
    std::vector<Nv::Blast::Triangle>& tris,
    const glm::vec3& p0,
    const glm::vec3& p1,
    const glm::vec3& p2
) {
    glm::vec3 n = glm::cross(p1 - p0, p2 - p0);
    const float l = glm::length(n);
    if (l <= 1e-7f) return;
    n /= l;
    const NvcVec3 nv{n.x, n.y, n.z};
    Nv::Blast::Vertex va({p0.x, p0.y, p0.z}, nv, {0.0f, 0.0f});
    Nv::Blast::Vertex vb({p1.x, p1.y, p1.z}, nv, {1.0f, 0.0f});
    Nv::Blast::Vertex vc({p2.x, p2.y, p2.z}, nv, {0.5f, 1.0f});
    tris.emplace_back(va, vb, vc, 0, 0, 0);
}

void BuildPrimitiveTriangles(const SceneObject& obj, std::vector<Nv::Blast::Triangle>& outTris) {
    outTris.clear();
    const glm::vec3 s = glm::max(glm::abs(obj.scale), glm::vec3(0.01f));
    const glm::vec3 hx = glm::max(glm::abs(obj.halfExtents) * s, glm::vec3(0.03f));

    if (obj.shape == ShapeType::Box) {
        const glm::vec3 c[8] = {
            {-hx.x, -hx.y, -hx.z}, { hx.x, -hx.y, -hx.z}, { hx.x,  hx.y, -hx.z}, {-hx.x,  hx.y, -hx.z},
            {-hx.x, -hx.y,  hx.z}, { hx.x, -hx.y,  hx.z}, { hx.x,  hx.y,  hx.z}, {-hx.x,  hx.y,  hx.z}
        };
        const int faces[6][4] = {
            {4, 5, 6, 7}, {1, 0, 3, 2}, {1, 2, 6, 5},
            {3, 0, 4, 7}, {2, 3, 7, 6}, {0, 1, 5, 4}
        };
        for (const auto& f : faces) {
            PushTriangle(outTris, c[f[0]], c[f[1]], c[f[2]]);
            PushTriangle(outTris, c[f[0]], c[f[2]], c[f[3]]);
        }
        return;
    }

    if (obj.shape == ShapeType::Sphere) {
        const float r = std::max(hx.x, 0.04f);
        constexpr int kStacks = 8;
        constexpr int kSlices = 12;
        auto ptAt = [r](int st, int sl) {
            const float phi = kPi * static_cast<float>(st) / static_cast<float>(kStacks);
            const float th = 2.0f * kPi * static_cast<float>(sl) / static_cast<float>(kSlices);
            return glm::vec3(
                r * std::sin(phi) * std::cos(th),
                r * std::sin(phi) * std::sin(th),
                r * std::cos(phi)
            );
        };
        for (int st = 0; st < kStacks; ++st) {
            for (int sl = 0; sl < kSlices; ++sl) {
                const glm::vec3 a = ptAt(st, sl);
                const glm::vec3 b = ptAt(st + 1, sl);
                const glm::vec3 c = ptAt(st + 1, (sl + 1) % kSlices);
                const glm::vec3 d = ptAt(st, (sl + 1) % kSlices);
                PushTriangle(outTris, a, b, c);
                PushTriangle(outTris, a, c, d);
            }
        }
        return;
    }

    // Cylinder / Capsule along Z
    const float r = std::max(hx.x, 0.04f);
    const float hh = std::max(hx.z, 0.05f);
    constexpr int kSegs = 14;
    const glm::vec3 topCenter(0.0f, 0.0f, hh);
    const glm::vec3 botCenter(0.0f, 0.0f, -hh);
    for (int i = 0; i < kSegs; ++i) {
        const float a0 = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(kSegs);
        const float a1 = 2.0f * kPi * static_cast<float>((i + 1) % kSegs) / static_cast<float>(kSegs);
        const glm::vec3 b0(r * std::cos(a0), r * std::sin(a0), -hh);
        const glm::vec3 b1(r * std::cos(a1), r * std::sin(a1), -hh);
        const glm::vec3 t0(r * std::cos(a0), r * std::sin(a0), hh);
        const glm::vec3 t1(r * std::cos(a1), r * std::sin(a1), hh);
        PushTriangle(outTris, b0, b1, t1);
        PushTriangle(outTris, b0, t1, t0);
        PushTriangle(outTris, topCenter, t0, t1);
        PushTriangle(outTris, botCenter, b1, b0);
    }
}

void ExtractIslandsForMesh(
    const Scene& scene,
    const SceneObject& obj,
    std::vector<std::vector<Nv::Blast::Triangle>>& outIslands
) {
    outIslands.clear();
    if (obj.shape != ShapeType::Mesh) {
        std::vector<Nv::Blast::Triangle> prim;
        BuildPrimitiveTriangles(obj, prim);
        if (!prim.empty()) outIslands.push_back(std::move(prim));
        return;
    }

    std::vector<Nv::Blast::Triangle> allTris;
    const glm::vec3 absScale = glm::max(glm::abs(obj.scale), glm::vec3(0.01f));

    auto appendFromMeshAsset = [&](const MeshAsset* asset, const glm::mat4& xform) {
        if (!asset || asset->vertices.size() < 3) return;
        const glm::mat3 nMat = glm::transpose(glm::inverse(glm::mat3(xform)));
        for (size_t i = 0; i + 2 < asset->vertices.size(); i += 3) {
            const glm::vec3 p0 = glm::vec3(xform * glm::vec4(asset->vertices[i + 0].position, 1.0f));
            const glm::vec3 p1 = glm::vec3(xform * glm::vec4(asset->vertices[i + 1].position, 1.0f));
            const glm::vec3 p2 = glm::vec3(xform * glm::vec4(asset->vertices[i + 2].position, 1.0f));
            glm::vec3 n0 = glm::normalize(nMat * asset->vertices[i + 0].normal);
            glm::vec3 n1 = glm::normalize(nMat * asset->vertices[i + 1].normal);
            glm::vec3 n2 = glm::normalize(nMat * asset->vertices[i + 2].normal);
            if (!std::isfinite(n0.x)) n0 = glm::vec3(0, 0, 1);
            if (!std::isfinite(n1.x)) n1 = glm::vec3(0, 0, 1);
            if (!std::isfinite(n2.x)) n2 = glm::vec3(0, 0, 1);
            Nv::Blast::Vertex va({p0.x, p0.y, p0.z}, {n0.x, n0.y, n0.z}, {0.0f, 0.0f});
            Nv::Blast::Vertex vb({p1.x, p1.y, p1.z}, {n1.x, n1.y, n1.z}, {1.0f, 0.0f});
            Nv::Blast::Vertex vc({p2.x, p2.y, p2.z}, {n2.x, n2.y, n2.z}, {0.5f, 1.0f});
            allTris.emplace_back(va, vb, vc, 0, 0, 0);
        }
    };

    const glm::mat4 scaleMat = glm::scale(glm::mat4(1.0f), absScale);
    if (!obj.instanceFrames.empty()) {
        if (const InstanceFrame* iframe = obj.FindInstanceFrame(obj.evaluatedFrame)) {
            const MeshAsset* proto = scene.FindMeshAsset(iframe->prototypeAssetId);
            for (const glm::mat4& instMat : iframe->transforms) {
                appendFromMeshAsset(proto, scaleMat * instMat);
            }
        }
    }
    if (const MeshAsset* baseAsset = scene.FindMeshAsset(obj.meshAssetId)) {
        appendFromMeshAsset(baseAsset, scaleMat);
    }

    if (allTris.empty()) {
        std::vector<Nv::Blast::Triangle> fallback;
        BuildPrimitiveTriangles(obj, fallback);
        if (!fallback.empty()) outIslands.push_back(std::move(fallback));
        return;
    }

    // Detect connected geometric components ("compuesto por varias mallas") via 1mm vertex weld + Union-Find
    const size_t triCount = allTris.size();
    std::vector<size_t> parent(triCount);
    std::iota(parent.begin(), parent.end(), 0);
    auto findRoot = [&](size_t x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };
    auto unite = [&](size_t a, size_t b) {
        a = findRoot(a);
        b = findRoot(b);
        if (a != b) parent[b] = a;
    };

    std::unordered_map<uint64_t, size_t> vtxOwner;
    vtxOwner.reserve(triCount * 3);
    auto weldKey = [](const NvcVec3& p) -> uint64_t {
        const int64_t ix = static_cast<int64_t>(std::llround(p.x * 500.0));
        const int64_t iy = static_cast<int64_t>(std::llround(p.y * 500.0));
        const int64_t iz = static_cast<int64_t>(std::llround(p.z * 500.0));
        return (static_cast<uint64_t>(ix & 0x1FFFFF) << 42) |
               (static_cast<uint64_t>(iy & 0x1FFFFF) << 21) |
               static_cast<uint64_t>(iz & 0x1FFFFF);
    };

    for (size_t t = 0; t < triCount; ++t) {
        const NvcVec3 pts[3] = {allTris[t].a.p, allTris[t].b.p, allTris[t].c.p};
        for (const NvcVec3& p : pts) {
            const uint64_t k = weldKey(p);
            auto [it, ins] = vtxOwner.emplace(k, t);
            if (!ins) unite(it->second, t);
        }
    }

    std::unordered_map<size_t, size_t> rootToIslandIdx;
    for (size_t t = 0; t < triCount; ++t) {
        const size_t r = findRoot(t);
        auto [it, ins] = rootToIslandIdx.emplace(r, outIslands.size());
        if (ins) outIslands.emplace_back();
        outIslands[it->second].push_back(allTris[t]);
    }

    // Ensure open/thin single-sided planar islands have minimal thickness for Blast Voronoi 3D cutting
    for (auto& isl : outIslands) {
        if (isl.empty()) continue;
        glm::vec3 bMin(1e9f), bMax(-1e9f);
        glm::vec3 avgN(0.0f);
        for (const auto& tr : isl) {
            const NvcVec3 pts[3] = {tr.a.p, tr.b.p, tr.c.p};
            for (const NvcVec3& p : pts) {
                const glm::vec3 gp(p.x, p.y, p.z);
                bMin = glm::min(bMin, gp);
                bMax = glm::max(bMax, gp);
            }
            avgN += glm::vec3(tr.a.n.x, tr.a.n.y, tr.a.n.z);
        }
        const glm::vec3 span = bMax - bMin;
        if (std::min({span.x, span.y, span.z}) < 0.04f) {
            const float nLen = glm::length(avgN);
            const glm::vec3 offDir = (nLen > 1e-4f) ? (avgN / nLen) : glm::vec3(0.0f, 0.0f, 1.0f);
            const glm::vec3 extrude = -offDir * 0.08f;
            const size_t origCount = isl.size();
            isl.reserve(origCount * 2);
            for (size_t i = 0; i < origCount; ++i) {
                Nv::Blast::Triangle back = isl[i];
                std::swap(back.b, back.c);
                back.a.p = {back.a.p.x + extrude.x, back.a.p.y + extrude.y, back.a.p.z + extrude.z};
                back.b.p = {back.b.p.x + extrude.x, back.b.p.y + extrude.y, back.b.p.z + extrude.z};
                back.c.p = {back.c.p.x + extrude.x, back.c.p.y + extrude.y, back.c.p.z + extrude.z};
                back.a.n = {-back.a.n.x, -back.a.n.y, -back.a.n.z};
                back.b.n = {-back.b.n.x, -back.b.n.y, -back.b.n.z};
                back.c.n = {-back.c.n.x, -back.c.n.y, -back.c.n.z};
                isl.push_back(back);
            }
        }
    }
}

struct PreparedChunkData {
    std::vector<MeshVertex> vertices;
    std::vector<uint8_t> isInteriorTri;
    std::vector<glm::vec3> hullPoints;
    glm::vec3 centroid{0.0f};
    glm::vec3 halfExtents{0.1f};
    float volume = 0.05f;
    bool isSupport = false;
};

struct PreparedBlastAsset {
    uint64_t signature = 0;
    int detectedPartIslands = 1;
    uint32_t chunkCount = 0;
    uint32_t bondCount = 0;
    std::vector<NvBlastChunkDesc> chunkDescs;
    std::vector<NvBlastBondDesc> bondDescs;
    std::vector<PreparedChunkData> chunks;
    glm::vec3 boundsMin{-0.5f};
    glm::vec3 boundsMax{0.5f};
};

struct RuntimeActorState {
    uint64_t token = 0;
    Nv::Blast::TkActor* actor = nullptr;
    uint32_t bodyRaw = 0xFFFFFFFFu;
    bool isDynamic = false;
    bool isBoundToWorld = false;
    float massKg = 20.0f;
    std::vector<uint32_t> visibleChunkIndices;
    glm::vec3 boundsHalfExtents{0.25f};
    glm::vec3 centroidLocal{0.0f};
};

struct BakedDebrisKeyframe {
    float timeSec = 0.0f;
    glm::vec3 pos{0.0f};
    glm::quat rot{1.0f, 0.0f, 0.0f, 0.0f};
};

struct BakedDebrisChunk {
    uint32_t chunkIndex = 0;
    std::vector<MeshVertex> vertices;
    std::vector<uint8_t> isInteriorTri;
    glm::vec3 centroidLocal{0.0f};
    glm::vec3 boundsHalfExtents{0.15f};
    float supportRadius = 0.10f;
    std::vector<BakedDebrisKeyframe> trajectory;
    float spawnTimeSec = 0.0f;
    float restStartTimeSec = 0.0f;
    float restDwellSec = 2.5f;
    float fadeDurationSec = 1.15f;
    float endTimeSec = 1e6f;
    float elapsedSec = 0.0f;
    bool didSplit = false;
    bool finished = false;
};

struct BogeRuntimeObject {
    uint32_t objId = 0;
    std::shared_ptr<PreparedBlastAsset> prepared;
    Nv::Blast::TkAsset* tkAsset = nullptr;
    Nv::Blast::TkFamily* tkFamily = nullptr;
    Nv::Blast::ExtStressSolver* stressSolver = nullptr;
    NvBlastExtDamageAccelerator* accelerator = nullptr;
    std::vector<RuntimeActorState> actors;
    std::vector<BakedDebrisChunk> debrisChunks;
    bool hasFractured = false;
    float nudgeCooldownSec = 0.0f;
};

} // namespace

void ApplyBogeComplexityPreset(BogeDestructibleData& data, BogeComplexityLevel level) {
    data.complexity = level;
    switch (level) {
    case BogeComplexityLevel::UltraVoronoi:
        data.fragmentCount = 24;
        data.bondStrength = 100.0f;
        data.impactThreshold = 7.5f;
        data.damageRadiusMeters = 1.15f;
        data.scatterImpulse = 2.2f;
        break;
    case BogeComplexityLevel::Balanced:
        data.fragmentCount = 14;
        data.bondStrength = 85.0f;
        data.impactThreshold = 8.5f;
        data.damageRadiusMeters = 1.05f;
        data.scatterImpulse = 2.0f;
        break;
    case BogeComplexityLevel::Fast:
        data.fragmentCount = 7;
        data.bondStrength = 70.0f;
        data.impactThreshold = 9.5f;
        data.damageRadiusMeters = 0.95f;
        data.scatterImpulse = 1.8f;
        break;
    case BogeComplexityLevel::Custom:
        break;
    }
}

std::string FormatCharacterActionLabel(CharacterAnimRole role) {
    switch (role) {
    case CharacterAnimRole::AttackPrimary:   return "Ataque Principal (Click Izq)";
    case CharacterAnimRole::AttackSecondary: return "Ataque Secundario (Click Der)";
    case CharacterAnimRole::AimShoot:        return "Apuntar / Disparo (Shift + Click)";
    case CharacterAnimRole::Interact:        return "Interactuar (F)";
    case CharacterAnimRole::Run:             return "Embestir Corriendo (R)";
    case CharacterAnimRole::Jump:            return "Salto / Aterrizaje (Espacio)";
    case CharacterAnimRole::Block:           return "Bloqueo / Empuje";
    case CharacterAnimRole::CrouchIdle:
    case CharacterAnimRole::CrouchWalk:      return "Golpe Agachado (Ctrl)";
    default:                                 return "Accion Personalizada";
    }
}

int ConvertObjectHierarchyToBogeDestructible(
    Scene& scene,
    uint32_t rootObjId,
    BogeComplexityLevel complexity
) {
    std::vector<uint32_t> stack{rootObjId};
    std::unordered_set<uint32_t> visited;
    int converted = 0;

    while (!stack.empty()) {
        const uint32_t id = stack.back();
        stack.pop_back();
        if (!visited.insert(id).second) continue;

        for (const auto& candidate : scene.objects) {
            if (candidate.parentId == id) {
                stack.push_back(candidate.id);
            }
        }

        SceneObject* obj = scene.FindById(id);
        if (!obj || !IsEligibleForBoge(obj->shape)) continue;

        obj->boge.enabled = true;
        if (obj->pegoType == PegoPhysicsType::None) {
            obj->pegoType = PegoPhysicsType::Static;
            obj->SyncMotionFromPegoType();
        }
        ApplyBogeComplexityPreset(obj->boge, complexity);
        obj->boge.runtimeFractured = false;
        obj->boge.renderChunks.clear();
        ++converted;
    }
    return converted;
}

struct BogeBlastWorld::Impl final : public Nv::Blast::TkEventListener {
    Nv::Blast::TkFramework* tkFramework = nullptr;
    Nv::Blast::TkGroup* tkGroup = nullptr;
    uint64_t nextActorToken = 1;
    std::unordered_map<uint64_t, std::shared_ptr<PreparedBlastAsset>> assetCache;
    std::unordered_map<uint32_t, BogeRuntimeObject> runtimeObjects;

    // Context used during synchronous tkGroup->process() callbacks
    BogeRuntimeObject* activeProcessObj = nullptr;
    const Scene* activeScene = nullptr;
    PhysicsWorld* activePhysics = nullptr;
    glm::vec3 pendingDamageWorldPoint{0.0f};
    glm::vec3 pendingDamageDir{0.0f, 0.0f, 1.0f};
    float pendingScatterImpulse = 3.5f;
    uint32_t pendingStrikerBodyRaw = 0xFFFFFFFFu;
    glm::vec3 pendingStrikerVel{0.0f};
    float pendingStrikerMassKg = 0.0f;
    PhysicsWorld::BakedStrikerProxySpec pendingStrikerProxy{};
    bool splitOccurredInProcess = false;

    struct PendingPrebakeItem {
        Nv::Blast::TkActor* actor = nullptr;
        glm::vec3 parentPos{0.0f};
        glm::quat parentRot{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3 parentVel{0.0f};
        glm::vec3 parentAngVel{0.0f};
    };
    struct PendingPrebakeBatch {
        uint32_t objId = 0;
        glm::vec3 dmgWorldPoint{0.0f};
        glm::vec3 dmgDir{0.0f, 0.0f, 1.0f};
        float scatterImpulse = 3.5f;
        uint32_t strikerBodyRaw = 0xFFFFFFFFu;
        glm::vec3 strikerVel{0.0f};
        float strikerMassKg = 0.0f;
        PhysicsWorld::BakedStrikerProxySpec strikerProxy{};
        std::vector<PendingPrebakeItem> items;
    };
    std::vector<PendingPrebakeBatch> pendingPrebakeBatches;
    bool collectingSubSplit = false;
    std::vector<Nv::Blast::TkActor*> subSplitChildren;

    Impl() {
        static std::mutex sFwMutex;
        std::lock_guard<std::mutex> lock(sFwMutex);
        tkFramework = NvBlastTkFrameworkGet();
        if (!tkFramework) {
            tkFramework = NvBlastTkFrameworkCreate();
        }
        if (tkFramework) {
            Nv::Blast::TkGroupDesc gDesc{};
            gDesc.workerCount = 1;
            tkGroup = tkFramework->createGroup(gDesc);
        }
    }

    ~Impl() {
        ClearRuntime(nullptr);
        assetCache.clear();
        if (tkGroup) {
            tkGroup->release();
            tkGroup = nullptr;
        }
        // Keep singleton Nv::Blast::TkFramework alive for subsequent/concurrent BogeBlastWorld instances
        tkFramework = nullptr;
    }

    void SyncRenderChunks(SceneObject& obj, const BogeRuntimeObject& rt) {
        obj.boge.renderChunks.clear();
        obj.boge.aliveChunkCount = 0;
        obj.boge.fracturedChunkCount = 0;
        if (!rt.prepared) return;

        if (!rt.hasFractured) {
            obj.boge.runtimeFractured = false;
            obj.boge.aliveChunkCount = static_cast<int>(rt.prepared->chunkCount);
            obj.boge.fracturedChunkCount = 0;
            obj.boge.detectedPartIslands = rt.prepared->detectedPartIslands;
            if (rt.actors.size() == 1 && activePhysics && rt.actors[0].bodyRaw != 0xFFFFFFFFu) {
                obj.physicsBodyId = rt.actors[0].bodyRaw;
                if (rt.actors[0].isDynamic) {
                    glm::vec3 aPos = obj.position;
                    glm::quat aRot = obj.rotation;
                    activePhysics->GetManagedRigidBodyTransform(rt.actors[0].bodyRaw, aPos, aRot);
                    obj.position = aPos;
                    obj.rotation = aRot;
                }
            }
            return;
        }

        if (rt.actors.size() > 1) {
            obj.physicsBodyId = 0xFFFFFFFFu;
        } else if (rt.actors.size() == 1 && rt.actors[0].bodyRaw != 0xFFFFFFFFu) {
            obj.physicsBodyId = rt.actors[0].bodyRaw;
        } else if (rt.actors.empty()) {
            obj.physicsBodyId = 0xFFFFFFFFu;
        }

        glm::vec3 worldPos = obj.position;
        glm::quat worldRot = obj.rotation;
        for (const auto& actState : rt.actors) {
            glm::vec3 aPos = obj.position;
            glm::quat aRot = obj.rotation;
            if (activePhysics && actState.bodyRaw != 0xFFFFFFFFu) {
                activePhysics->GetManagedRigidBodyTransform(actState.bodyRaw, aPos, aRot);
            }
            const glm::mat4 aMat = glm::translate(glm::mat4(1.0f), aPos) * glm::mat4_cast(aRot);
            for (uint32_t cIdx : actState.visibleChunkIndices) {
                if (cIdx >= rt.prepared->chunks.size()) continue;
                const auto& chData = rt.prepared->chunks[cIdx];
                if (chData.vertices.empty()) continue;
                BogeRenderChunk rc;
                rc.chunkIndex = cIdx;
                rc.worldTransform = aMat;
                rc.vertices = chData.vertices;
                rc.isInteriorTri = chData.isInteriorTri;
                rc.centroid = chData.centroid;
                rc.boundRadius = std::max(glm::length(chData.halfExtents) + 0.35f, 0.8f);
                rc.opacity = 1.0f;
                obj.boge.renderChunks.push_back(std::move(rc));
                ++obj.boge.aliveChunkCount;
                if (actState.isDynamic) {
                    ++obj.boge.fracturedChunkCount;
                }
            }
            if (rt.actors.size() == 1) {
                worldPos = aPos;
                worldRot = aRot;
            }
        }

        // Emit collisionless debris pieces along their precomputed Jolt trajectories + smooth alpha fade-out
        for (const auto& dc : rt.debrisChunks) {
            if (dc.finished || dc.vertices.empty() || dc.trajectory.empty()) continue;
            if (dc.elapsedSec < dc.spawnTimeSec || dc.elapsedSec >= dc.endTimeSec) continue;

            const float trajT = std::clamp(dc.elapsedSec, dc.spawnTimeSec, dc.restStartTimeSec);
            glm::vec3 samplePos = dc.trajectory.back().pos;
            glm::quat sampleRot = dc.trajectory.back().rot;
            if (trajT <= dc.trajectory.front().timeSec || dc.trajectory.size() == 1) {
                samplePos = dc.trajectory.front().pos;
                sampleRot = dc.trajectory.front().rot;
            } else {
                const auto upper = std::lower_bound(
                    dc.trajectory.begin(),
                    dc.trajectory.end(),
                    trajT,
                    [](const BakedDebrisKeyframe& kf, float t) { return kf.timeSec < t; }
                );
                if (upper == dc.trajectory.end()) {
                    samplePos = dc.trajectory.back().pos;
                    sampleRot = dc.trajectory.back().rot;
                } else if (upper == dc.trajectory.begin()) {
                    samplePos = upper->pos;
                    sampleRot = upper->rot;
                } else {
                    const BakedDebrisKeyframe& k0 = *(upper - 1);
                    const BakedDebrisKeyframe& k1 = *upper;
                    const float span = std::max(k1.timeSec - k0.timeSec, 1e-5f);
                    const float alpha = std::clamp((trajT - k0.timeSec) / span, 0.0f, 1.0f);
                    samplePos = glm::mix(k0.pos, k1.pos, alpha);
                    sampleRot = glm::normalize(glm::slerp(k0.rot, k1.rot, alpha));
                }
            }

            float opacity = 1.0f;
            if (!dc.didSplit) {
                const float fadeStart = dc.restStartTimeSec + dc.restDwellSec;
                if (dc.elapsedSec > fadeStart) {
                    const float u = std::clamp((dc.elapsedSec - fadeStart) / std::max(dc.fadeDurationSec, 0.05f), 0.0f, 1.0f);
                    const float smooth = u * u * (3.0f - 2.0f * u);
                    opacity = 1.0f - smooth;
                }
            }
            if (opacity <= 0.005f) continue;

            const glm::mat4 dMat =
                glm::translate(glm::mat4(1.0f), samplePos) *
                glm::mat4_cast(sampleRot);

            BogeRenderChunk rc;
            rc.chunkIndex = dc.chunkIndex;
            rc.worldTransform = dMat;
            rc.vertices = dc.vertices;
            rc.isInteriorTri = dc.isInteriorTri;
            rc.centroid = dc.centroidLocal;
            rc.boundRadius = std::max(glm::length(dc.boundsHalfExtents) + 0.35f, 0.8f);
            rc.opacity = opacity;
            obj.boge.renderChunks.push_back(std::move(rc));
            ++obj.boge.aliveChunkCount;
            ++obj.boge.fracturedChunkCount;
        }

        if (rt.actors.size() == 1 && rt.actors[0].isDynamic) {
            obj.position = worldPos;
            obj.rotation = worldRot;
        }
        obj.boge.runtimeFractured = rt.hasFractured;
        obj.boge.detectedPartIslands = rt.prepared->detectedPartIslands;
    }

    struct ActorChunkMetrics {
        std::vector<uint32_t> vis;
        std::vector<glm::vec3> hullPts;
        std::vector<MeshVertex> staticTris;
        std::vector<MeshVertex> renderVerts;
        std::vector<uint8_t> isInteriorTri;
        glm::vec3 centroid{0.0f};
        glm::vec3 halfExtents{0.15f};
        float massKg = 5.0f;
        float wholeVol = 0.0f;
        uint32_t firstChunkIdx = 0;
    };

    ActorChunkMetrics ExtractActorChunkMetrics(
        const SceneObject& obj,
        const BogeRuntimeObject& rt,
        Nv::Blast::TkActor* actor,
        bool applyClearanceInset,
        bool collectStaticTris,
        bool collectRenderVerts
    ) const {
        ActorChunkMetrics m;
        const uint32_t visCount = actor->getVisibleChunkCount();
        m.vis.resize(visCount);
        if (visCount > 0) {
            actor->getVisibleChunkIndices(m.vis.data(), visCount);
        }

        glm::vec3 bMin(1e9f), bMax(-1e9f);
        float totalVol = 0.0f;
        glm::vec3 weightedCentroid(0.0f);
        for (uint32_t cIdx : m.vis) {
            if (cIdx >= rt.prepared->chunks.size()) continue;
            if (m.firstChunkIdx == 0) m.firstChunkIdx = cIdx;
            const auto& chData = rt.prepared->chunks[cIdx];
            const float v = std::max(chData.volume, 0.002f);
            totalVol += v;
            weightedCentroid += chData.centroid * v;
            if (collectStaticTris && !chData.vertices.empty()) {
                m.staticTris.insert(m.staticTris.end(), chData.vertices.begin(), chData.vertices.end());
            }
            if (collectRenderVerts && !chData.vertices.empty()) {
                m.renderVerts.insert(m.renderVerts.end(), chData.vertices.begin(), chData.vertices.end());
                m.isInteriorTri.insert(m.isInteriorTri.end(), chData.isInteriorTri.begin(), chData.isInteriorTri.end());
            }
            for (const glm::vec3& hp : chData.hullPoints) {
                m.hullPts.push_back(hp);
                bMin = glm::min(bMin, hp);
                bMax = glm::max(bMax, hp);
            }
        }
        m.centroid = (totalVol > 1e-6f) ? (weightedCentroid / totalVol) : glm::vec3(0.0f);
        m.halfExtents = (bMin.x <= bMax.x)
            ? glm::max((bMax - bMin) * 0.5f, glm::vec3(0.03f))
            : glm::max(obj.halfExtents * glm::abs(obj.scale), glm::vec3(0.1f));

        // Deduplicate & preserve extremal corners so Jolt ConvexHull matches shard silhouette without slicing off tips
        {
            std::vector<glm::vec3> uniquePts;
            uniquePts.reserve(m.hullPts.size());
            std::unordered_set<uint64_t> seen;
            seen.reserve(m.hullPts.size());
            for (const glm::vec3& p : m.hullPts) {
                const int64_t ix = static_cast<int64_t>(std::llround(p.x * 120.0));
                const int64_t iy = static_cast<int64_t>(std::llround(p.y * 120.0));
                const int64_t iz = static_cast<int64_t>(std::llround(p.z * 120.0));
                const uint64_t k = (static_cast<uint64_t>(ix & 0x1FFFFF) << 42) |
                                   (static_cast<uint64_t>(iy & 0x1FFFFF) << 21) |
                                   static_cast<uint64_t>(iz & 0x1FFFFF);
                if (seen.insert(k).second) {
                    uniquePts.push_back(p);
                }
            }
            if (uniquePts.size() > 64) {
                static constexpr glm::vec3 kDirs[14] = {
                    {1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1},
                    {1,1,1},{-1,1,1},{1,-1,1},{-1,-1,1},{1,1,-1},{-1,1,-1},{1,-1,-1},{-1,-1,-1}
                };
                std::vector<glm::vec3> compact;
                compact.reserve(64);
                std::vector<uint8_t> used(uniquePts.size(), 0);
                for (const glm::vec3& d : kDirs) {
                    size_t bestI = 0;
                    float bestDot = -1e9f;
                    for (size_t i = 0; i < uniquePts.size(); ++i) {
                        const float dp = glm::dot(uniquePts[i], d);
                        if (dp > bestDot) { bestDot = dp; bestI = i; }
                    }
                    if (!used[bestI]) { used[bestI] = 1; compact.push_back(uniquePts[bestI]); }
                }
                const size_t step = std::max<size_t>(1, uniquePts.size() / 48);
                for (size_t i = 0; i < uniquePts.size() && compact.size() < 64; i += step) {
                    if (!used[i]) { used[i] = 1; compact.push_back(uniquePts[i]); }
                }
                uniquePts.swap(compact);
            }
            // Subtle clearance inset on detached shards prevents adjacent Voronoi planes from depenetration-exploding
            if (applyClearanceInset && m.vis.size() <= 4 && !uniquePts.empty()) {
                const float minDim = std::min({m.halfExtents.x, m.halfExtents.y, m.halfExtents.z});
                const float insetMeters = std::clamp(minDim * 0.08f, 0.004f, 0.016f);
                const float approxR = std::max(glm::length(m.halfExtents) * 0.5f, 0.05f);
                const float shrinkScale = std::clamp(1.0f - (insetMeters / approxR), 0.92f, 0.99f);
                for (glm::vec3& p : uniquePts) {
                    p = m.centroid + (p - m.centroid) * shrinkScale;
                }
            }
            m.hullPts.swap(uniquePts);
        }

        for (const auto& ch : rt.prepared->chunks) {
            m.wholeVol += std::max(ch.volume, 0.002f);
        }
        const float nominalTotalMass = (obj.pegoType == PegoPhysicsType::Dynamic)
            ? std::max(obj.material.massKg, 1.0f)
            : std::clamp(m.wholeVol * 45.0f, 8.0f, 120.0f);
        const float baseDensity = nominalTotalMass / std::max(m.wholeVol, 0.05f);
        m.massKg = std::clamp(totalVol * baseDensity * std::max(obj.boge.fragmentMassScale, 0.1f), 0.35f, 45.0f);
        return m;
    }

    void ComputeFragmentImpulseAndPoint(
        const glm::vec3& worldCentroid,
        float massKg,
        float totalBatchMass,
        glm::vec3& outImpulse,
        glm::vec3& outWorldPoint
    ) const {
        const glm::vec3 dmgDirN = (glm::length(pendingDamageDir) > 1e-4f)
            ? glm::normalize(pendingDamageDir)
            : glm::vec3(0.0f, 0.0f, 1.0f);
        const float strikerSpd = glm::length(pendingStrikerVel);
        const glm::vec3 strikerDirN = (strikerSpd > 0.25f) ? (pendingStrikerVel / strikerSpd) : dmgDirN;

        const glm::vec3 radial = worldCentroid - pendingDamageWorldPoint;
        const float rLen = glm::length(radial);
        const float atten = std::clamp(1.0f - rLen / 2.60f, 0.14f, 1.0f);
        const glm::vec3 radialN = (rLen > 0.02f) ? (radial / rLen) : dmgDirN;

        glm::vec3 totalImpulse(0.0f);
        const bool isGroundCrush = (worldCentroid.z < pendingDamageWorldPoint.z - 0.05f) &&
                                   (dmgDirN.z < -0.40f || strikerDirN.z < -0.40f);
        const glm::vec3 xyRadial = (glm::length(glm::vec2(radial.x, radial.y)) > 0.02f)
            ? glm::normalize(glm::vec3(radial.x, radial.y, 0.0f))
            : radialN;
        if (pendingScatterImpulse > 0.01f) {
            glm::vec3 blastDir = isGroundCrush
                ? glm::normalize(xyRadial * 0.85f + glm::vec3(0.0f, 0.0f, 0.22f))
                : glm::normalize(radialN * 0.52f + dmgDirN * 0.56f + glm::vec3(0.0f, 0.0f, 0.18f));
            const float blastDv = std::clamp(pendingScatterImpulse * atten, 0.30f, 3.6f);
            totalImpulse += blastDir * (massKg * blastDv);
        }

        // Authentic momentum transfer from moving PEGO striker so high-speed impacts shatter & propel fragments realistically
        if (strikerSpd > 0.25f) {
            const float massShare = (pendingStrikerMassKg > 0.1f)
                ? std::clamp(pendingStrikerMassKg / std::max(totalBatchMass, 1.0f), 0.18f, 1.45f)
                : 0.55f;
            const float coneAlign = std::clamp(glm::dot(radialN, strikerDirN), 0.0f, 1.0f);
            glm::vec3 punchDir = isGroundCrush
                ? glm::normalize(xyRadial * 0.88f + glm::vec3(strikerDirN.x, strikerDirN.y, 0.0f) * 0.25f + glm::vec3(0.0f, 0.0f, 0.14f))
                : glm::normalize(strikerDirN * 0.72f + radialN * 0.28f + glm::vec3(0.0f, 0.0f, 0.08f));
            const float transferDv = std::clamp(strikerSpd * massShare * atten * (0.42f + 0.58f * coneAlign), 0.25f, strikerSpd * 0.92f);
            totalImpulse += punchDir * (massKg * transferDv);
        }

        outImpulse = totalImpulse;
        // Apply impulse off-center toward impact contact so Jolt's real inertia tensor produces authentic tumble/torque
        outWorldPoint = glm::mix(worldCentroid, pendingDamageWorldPoint, 0.35f);
    }

    void FlushPendingPrebakeBatches() {
        if (pendingPrebakeBatches.empty() || !activeScene) {
            pendingPrebakeBatches.clear();
            return;
        }
        auto batches = std::move(pendingPrebakeBatches);
        pendingPrebakeBatches.clear();

        for (auto& batch : batches) {
            if (batch.items.empty()) continue;
            const SceneObject* obj = activeScene->FindById(batch.objId);
            auto rtit = runtimeObjects.find(batch.objId);
            if (!obj || rtit == runtimeObjects.end()) continue;
            BogeRuntimeObject& rt = rtit->second;

            // Restore impact context for ComputeFragmentImpulseAndPoint cleanly
            const glm::vec3 savedDmgPt = pendingDamageWorldPoint;
            const glm::vec3 savedDmgDir = pendingDamageDir;
            const float savedScatter = pendingScatterImpulse;
            const glm::vec3 savedSVel = pendingStrikerVel;
            const float savedSMass = pendingStrikerMassKg;
            pendingDamageWorldPoint = batch.dmgWorldPoint;
            pendingDamageDir = batch.dmgDir;
            pendingScatterImpulse = batch.scatterImpulse;
            pendingStrikerVel = batch.strikerVel;
            pendingStrikerMassKg = batch.strikerMassKg;

            std::vector<Nv::Blast::TkActor*> trackedActors;
            std::vector<ActorChunkMetrics> allMetrics;
            std::vector<PhysicsWorld::BakedDebrisSpec> specs;
            trackedActors.reserve(batch.items.size() * 2u);
            allMetrics.reserve(batch.items.size() * 2u);
            specs.reserve(batch.items.size() * 2u);

            float totalBatchMass = 0.0f;
            for (const auto& it : batch.items) {
                ActorChunkMetrics m = ExtractActorChunkMetrics(*obj, rt, it.actor, true, false, true);
                totalBatchMass += m.massKg;
                trackedActors.push_back(it.actor);
                allMetrics.push_back(std::move(m));
            }

            for (size_t i = 0; i < batch.items.size(); ++i) {
                const auto& it = batch.items[i];
                const ActorChunkMetrics& m = allMetrics[i];
                const glm::quat pNormRot = glm::normalize(it.parentRot);
                const glm::vec3 worldCentroid = it.parentPos + pNormRot * m.centroid;
                const glm::vec3 rArm = worldCentroid - it.parentPos;

                PhysicsWorld::BakedDebrisSpec sp;
                sp.chunkIndex = m.firstChunkIdx;
                sp.userToken = static_cast<uint64_t>(i);
                sp.hullPointsLocal = m.hullPts;
                sp.fallbackHalfExtents = m.halfExtents;
                sp.worldPos = it.parentPos;
                sp.worldRot = pNormRot;
                sp.massKg = m.massKg;
                sp.friction = std::clamp(obj->material.friction, 0.25f, 0.95f);
                sp.restitution = std::clamp(obj->material.restitution, 0.05f, 0.45f);
                sp.initialVel = it.parentVel + glm::cross(it.parentAngVel, rArm);
                sp.initialAngVel = it.parentAngVel;
                ComputeFragmentImpulseAndPoint(worldCentroid, m.massKg, totalBatchMass, sp.impulseWorld, sp.impulseWorldPoint);
                sp.canSecondaryFracture = (m.vis.size() > 1);
                sp.secondaryThresholdNs = std::max(obj->boge.impactThreshold * 0.50f, 2.5f);
                specs.push_back(std::move(sp));
            }

            auto fractureCb = [&](
                size_t /*entryIdx*/,
                uint64_t tok,
                const glm::vec3& impPt,
                const glm::vec3& impNorm,
                float impNs,
                const glm::vec3& otherVel,
                bool hitByStriker,
                const glm::vec3& curPos,
                const glm::quat& curRot,
                const glm::vec3& curLinVel,
                const glm::vec3& curAngVel,
                float /*timeSec*/,
                std::vector<PhysicsWorld::BakedDebrisSpec>& outChildSpecs
            ) -> bool {
                if (tok >= trackedActors.size() || !trackedActors[tok] || !tkGroup) return false;
                Nv::Blast::TkActor* pActor = trackedActors[tok];
                if (pActor->getVisibleChunkCount() <= 1) return false;

                const glm::vec3 localPt = glm::inverse(glm::normalize(curRot)) * (impPt - curPos);
                const float excess = impNs / std::max(obj->boge.impactThreshold, 0.5f);
                NvBlastDamageProgram prog{NvBlastExtFalloffGraphShader, NvBlastExtFalloffSubgraphShader};
                NvBlastExtRadialDamageDesc desc{};
                desc.damage = obj->boge.bondStrength * std::clamp(1.65f * excess, 1.55f, 6.0f);
                desc.position[0] = localPt.x;
                desc.position[1] = localPt.y;
                desc.position[2] = localPt.z;
                desc.maxRadius = std::max(obj->boge.damageRadiusMeters * std::clamp(0.95f + 0.12f * excess, 1.0f, 1.85f), 1.45f);
                desc.minRadius = desc.maxRadius * 0.72f;
                NvBlastExtProgramParams params{&desc, nullptr, rt.accelerator};

                subSplitChildren.clear();
                collectingSubSplit = true;
                activeProcessObj = &rt;
                pActor->damage(prog, &params);
                tkGroup->process();
                collectingSubSplit = false;
                activeProcessObj = nullptr;

                if (subSplitChildren.size() <= 1) {
                    subSplitChildren.clear();
                    return false;
                }
                trackedActors[tok] = nullptr;

                pendingDamageWorldPoint = impPt;
                if (hitByStriker) {
                    pendingDamageDir = (glm::length(impNorm) > 1e-4f) ? glm::normalize(impNorm) : glm::vec3(0.0f, 0.0f, 1.0f);
                    pendingScatterImpulse = obj->boge.scatterImpulse * 0.70f;
                    pendingStrikerVel = otherVel;
                } else {
                    pendingDamageDir = (glm::length(impNorm) > 1e-4f) ? glm::normalize(glm::vec3(impNorm.x, impNorm.y, std::min(impNorm.z, 0.25f))) : glm::vec3(0.0f, 0.0f, 0.25f);
                    pendingScatterImpulse = std::min(obj->boge.scatterImpulse * 0.45f, 1.6f);
                    pendingStrikerVel = glm::vec3(0.0f);
                }

                const glm::quat cNormRot = glm::normalize(curRot);
                float childMassSum = 0.0f;
                std::vector<ActorChunkMetrics> cMetrics;
                cMetrics.reserve(subSplitChildren.size());
                for (Nv::Blast::TkActor* ca : subSplitChildren) {
                    ActorChunkMetrics cm = ExtractActorChunkMetrics(*obj, rt, ca, true, false, true);
                    childMassSum += cm.massKg;
                    cMetrics.push_back(std::move(cm));
                }

                outChildSpecs.reserve(subSplitChildren.size());
                for (size_t ci = 0; ci < subSplitChildren.size(); ++ci) {
                    const size_t newTok = trackedActors.size();
                    trackedActors.push_back(subSplitChildren[ci]);
                    ActorChunkMetrics& cm = cMetrics[ci];
                    const glm::vec3 wCent = curPos + cNormRot * cm.centroid;
                    const glm::vec3 rArm = wCent - curPos;

                    PhysicsWorld::BakedDebrisSpec csp;
                    csp.chunkIndex = cm.firstChunkIdx;
                    csp.userToken = static_cast<uint64_t>(newTok);
                    csp.hullPointsLocal = cm.hullPts;
                    csp.fallbackHalfExtents = cm.halfExtents;
                    csp.worldPos = curPos;
                    csp.worldRot = cNormRot;
                    csp.massKg = cm.massKg;
                    csp.friction = std::clamp(obj->material.friction, 0.25f, 0.95f);
                    csp.restitution = std::clamp(obj->material.restitution, 0.05f, 0.45f);
                    csp.initialVel = curLinVel + glm::cross(curAngVel, rArm);
                    csp.initialAngVel = curAngVel;
                    ComputeFragmentImpulseAndPoint(wCent, cm.massKg, childMassSum, csp.impulseWorld, csp.impulseWorldPoint);
                    csp.canSecondaryFracture = (cm.vis.size() > 1);
                    csp.secondaryThresholdNs = std::max(obj->boge.impactThreshold * 0.50f, 2.5f);
                    outChildSpecs.push_back(std::move(csp));
                    allMetrics.push_back(std::move(cm));
                }
                subSplitChildren.clear();
                return true;
            };

            std::vector<PhysicsWorld::BakedDebrisTrajectoryResult> results;
            const bool bakedOk = activePhysics &&
                activePhysics->BakeRigidDebrisTrajectories(
                    *activeScene,
                    0u,
                    batch.strikerBodyRaw,
                    batch.strikerProxy,
                    specs,
                    results,
                    fractureCb,
                    4.2f
                );

            const size_t nOut = allMetrics.size();
            for (size_t i = 0; i < nOut; ++i) {
                ActorChunkMetrics& m = allMetrics[i];
                BakedDebrisChunk dc;
                dc.chunkIndex = m.firstChunkIdx;
                dc.vertices = std::move(m.renderVerts);
                dc.isInteriorTri = std::move(m.isInteriorTri);
                dc.centroidLocal = m.centroid;
                dc.boundsHalfExtents = m.halfExtents;
                const float minDim = std::min({m.halfExtents.x, m.halfExtents.y, m.halfExtents.z});
                dc.supportRadius = std::clamp(minDim, 0.03f, 0.45f);
                dc.restDwellSec = 2.0f + static_cast<float>(dc.chunkIndex % 7u) * 0.10f;
                dc.fadeDurationSec = 1.25f;

                if (bakedOk && i < results.size() && !results[i].frames.empty()) {
                    const auto& res = results[i];
                    dc.spawnTimeSec = res.startTimeSec;
                    dc.restStartTimeSec = res.restTimeSec;
                    dc.didSplit = res.didSplit;
                    dc.trajectory.reserve(res.frames.size());
                    for (const auto& f : res.frames) {
                        dc.trajectory.push_back({f.timeSec, f.pos, f.rot});
                    }
                    dc.endTimeSec = res.didSplit
                        ? res.endTimeSec
                        : (dc.restStartTimeSec + dc.restDwellSec + dc.fadeDurationSec);
                } else {
                    const glm::vec3 fallbackP = (i < specs.size()) ? specs[i].worldPos : obj->position;
                    const glm::quat fallbackR = (i < specs.size()) ? specs[i].worldRot : glm::normalize(obj->rotation);
                    dc.trajectory.push_back({0.0f, fallbackP, fallbackR});
                    dc.spawnTimeSec = 0.0f;
                    dc.restStartTimeSec = 0.0f;
                    dc.endTimeSec = dc.restDwellSec + dc.fadeDurationSec;
                }
                rt.debrisChunks.push_back(std::move(dc));
            }

            pendingDamageWorldPoint = savedDmgPt;
            pendingDamageDir = savedDmgDir;
            pendingScatterImpulse = savedScatter;
            pendingStrikerVel = savedSVel;
            pendingStrikerMassKg = savedSMass;
        }
    }

    uint32_t SpawnJoltBodyForActor(
        const SceneObject& obj,
        const BogeRuntimeObject& rt,
        Nv::Blast::TkActor* actor,
        bool forceDynamic,
        const glm::vec3& pos,
        const glm::quat& rot,
        const glm::vec3& linVel,
        const glm::vec3& angVel,
        std::vector<uint32_t>& outVisibleChunks,
        float& outMassKg,
        glm::vec3& outCentroid,
        glm::vec3& outHalfExtents
    ) {
        ActorChunkMetrics m = ExtractActorChunkMetrics(obj, rt, actor, forceDynamic, !forceDynamic, false);
        outVisibleChunks = std::move(m.vis);
        outMassKg = m.massKg;
        outCentroid = m.centroid;
        outHalfExtents = m.halfExtents;

        if (!activePhysics) return 0xFFFFFFFFu;
        return activePhysics->CreateManagedRigidBody(
            obj.id,
            true,
            m.hullPts,
            outHalfExtents,
            pos,
            rot,
            forceDynamic,
            outMassKg,
            obj.material.friction,
            obj.material.restitution,
            linVel,
            angVel,
            (!forceDynamic && m.staticTris.size() >= 3) ? &m.staticTris : nullptr
        );
    }

    void receive(const Nv::Blast::TkEvent* events, uint32_t eventCount) override {
        if (collectingSubSplit) {
            for (uint32_t ei = 0; ei < eventCount; ++ei) {
                if (events[ei].type != Nv::Blast::TkEvent::Split) continue;
                const auto* sp = events[ei].getPayload<Nv::Blast::TkSplitEvent>();
                if (!sp) continue;
                for (uint32_t ci = 0; ci < sp->numChildren; ++ci) {
                    if (sp->children[ci]) {
                        sp->children[ci]->userData = nullptr;
                        subSplitChildren.push_back(sp->children[ci]);
                    }
                }
            }
            return;
        }

        if (!activeProcessObj || !activeScene) return;
        const SceneObject* obj = activeScene->FindById(activeProcessObj->objId);
        if (!obj) return;

        for (uint32_t ei = 0; ei < eventCount; ++ei) {
            const Nv::Blast::TkEvent& ev = events[ei];
            if (ev.type != Nv::Blast::TkEvent::Split) continue;
            const auto* split = ev.getPayload<Nv::Blast::TkSplitEvent>();
            if (!split || !split->parentData.userData) continue;
            splitOccurredInProcess = true;

            // Find parent actor state by stable token & snapshot transform/velocity before removal
            glm::vec3 parentPos = obj->position;
            glm::quat parentRot = obj->rotation;
            glm::vec3 parentVel(0.0f);
            glm::vec3 parentAngVel(0.0f);

            const uint64_t parentTok = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(split->parentData.userData));
            for (auto& pState : activeProcessObj->actors) {
                if (pState.token == parentTok) {
                    if (activePhysics && pState.bodyRaw != 0xFFFFFFFFu) {
                        activePhysics->GetManagedRigidBodyTransform(pState.bodyRaw, parentPos, parentRot, &parentVel, &parentAngVel);
                        activePhysics->DestroyManagedRigidBody(pState.bodyRaw);
                        pState.bodyRaw = 0xFFFFFFFFu;
                    }
                    pState.actor = nullptr;
                    break;
                }
            }

            activeProcessObj->hasFractured = true;
            const bool largeStaticStructure = (obj->pegoType == PegoPhysicsType::Static) &&
                activeProcessObj->prepared &&
                glm::length(activeProcessObj->prepared->boundsMax - activeProcessObj->prepared->boundsMin) > 24.0f;

            const bool usePrebakedFade = obj->boge.prebakedDebrisFadeOut;
            std::vector<Nv::Blast::TkActor*> looseChildren;
            for (uint32_t ci = 0; ci < split->numChildren; ++ci) {
                Nv::Blast::TkActor* child = split->children[ci];
                if (!child) continue;
                const bool anchoredWorld = obj->boge.supportAnchoredBase && child->hasExternalBonds();
                const bool keepLargeStaticBase = largeStaticStructure &&
                    child->getVisibleChunkCount() > std::max(2u, activeProcessObj->prepared->chunkCount / 2);
                const bool boundToWorld = anchoredWorld || keepLargeStaticBase;
                if (!boundToWorld) {
                    if (usePrebakedFade) {
                        child->userData = nullptr;
                    }
                    looseChildren.push_back(child);
                    continue;
                }

                std::vector<uint32_t> vis;
                float childMass = 10.0f;
                glm::vec3 centroidLocal(0.0f);
                glm::vec3 childHx(0.2f);
                const uint32_t bodyRaw = SpawnJoltBodyForActor(
                    *obj,
                    *activeProcessObj,
                    child,
                    false,
                    parentPos,
                    parentRot,
                    parentVel,
                    parentAngVel,
                    vis,
                    childMass,
                    centroidLocal,
                    childHx
                );

                if (activeProcessObj->stressSolver && child->getActorLL()) {
                    activeProcessObj->stressSolver->notifyActorCreated(*child->getActorLL());
                }

                RuntimeActorState st;
                st.token = nextActorToken++;
                st.actor = child;
                st.bodyRaw = bodyRaw;
                st.isDynamic = false;
                st.isBoundToWorld = true;
                st.massKg = childMass;
                st.visibleChunkIndices = std::move(vis);
                st.boundsHalfExtents = childHx;
                st.centroidLocal = centroidLocal;
                child->userData = reinterpret_cast<void*>(static_cast<uintptr_t>(st.token));
                activeProcessObj->actors.push_back(std::move(st));
            }

            if (!looseChildren.empty()) {
                if (usePrebakedFade) {
                    // Defer offline Jolt bake until after tkGroup->process() returns so secondary recursive splits are safe
                    PendingPrebakeBatch batch;
                    batch.objId = obj->id;
                    batch.dmgWorldPoint = pendingDamageWorldPoint;
                    batch.dmgDir = pendingDamageDir;
                    batch.scatterImpulse = pendingScatterImpulse;
                    batch.strikerBodyRaw = pendingStrikerBodyRaw;
                    batch.strikerVel = pendingStrikerVel;
                    batch.strikerMassKg = pendingStrikerMassKg;
                    batch.strikerProxy = pendingStrikerProxy;
                    batch.items.reserve(looseChildren.size());
                    for (Nv::Blast::TkActor* child : looseChildren) {
                        batch.items.push_back({child, parentPos, parentRot, parentVel, parentAngVel});
                    }
                    pendingPrebakeBatches.push_back(std::move(batch));
                } else {
                    // Standard mode: preserve active dynamic Jolt rigid bodies and collisions permanently
                    const glm::quat pNormRot = glm::normalize(parentRot);
                    struct SpawnedLoose {
                        Nv::Blast::TkActor* child = nullptr;
                        uint32_t bodyRaw = 0xFFFFFFFFu;
                        float massKg = 5.0f;
                        glm::vec3 centroidLocal{0.0f};
                        glm::vec3 hx{0.2f};
                        std::vector<uint32_t> vis;
                    };
                    std::vector<SpawnedLoose> spawned;
                    spawned.reserve(looseChildren.size());
                    float totalLooseMass = 0.0f;

                    for (Nv::Blast::TkActor* child : looseChildren) {
                        SpawnedLoose sl;
                        sl.child = child;
                        sl.bodyRaw = SpawnJoltBodyForActor(
                            *obj,
                            *activeProcessObj,
                            child,
                            true,
                            parentPos,
                            parentRot,
                            parentVel,
                            parentAngVel,
                            sl.vis,
                            sl.massKg,
                            sl.centroidLocal,
                            sl.hx
                        );
                        totalLooseMass += sl.massKg;
                        spawned.push_back(std::move(sl));
                    }

                    for (auto& sl : spawned) {
                        if (activePhysics && sl.bodyRaw != 0xFFFFFFFFu) {
                            const glm::vec3 worldCentroid = parentPos + pNormRot * sl.centroidLocal;
                            glm::vec3 impWorld(0.0f), impPoint(worldCentroid);
                            ComputeFragmentImpulseAndPoint(worldCentroid, sl.massKg, totalLooseMass, impWorld, impPoint);
                            if (glm::length(impWorld) > 1e-4f) {
                                activePhysics->ApplyManagedRigidBodyImpulse(sl.bodyRaw, impWorld, impPoint);
                            }
                        }

                        RuntimeActorState st;
                        st.token = nextActorToken++;
                        st.actor = sl.child;
                        st.bodyRaw = sl.bodyRaw;
                        st.isDynamic = true;
                        st.isBoundToWorld = false;
                        st.massKg = sl.massKg;
                        st.visibleChunkIndices = std::move(sl.vis);
                        st.boundsHalfExtents = sl.hx;
                        st.centroidLocal = sl.centroidLocal;
                        sl.child->userData = reinterpret_cast<void*>(static_cast<uintptr_t>(st.token));
                        activeProcessObj->actors.push_back(std::move(st));
                    }
                }
            }

            activeProcessObj->actors.erase(
                std::remove_if(activeProcessObj->actors.begin(), activeProcessObj->actors.end(),
                    [](const RuntimeActorState& a) { return a.actor == nullptr; }),
                activeProcessObj->actors.end()
            );
        }
    }

    void ClearRuntime(PhysicsWorld* physics) {
        for (auto& [objId, rt] : runtimeObjects) {
            (void)objId;
            if (physics) {
                for (const auto& a : rt.actors) {
                    if (a.bodyRaw != 0xFFFFFFFFu) {
                        physics->DestroyManagedRigidBody(a.bodyRaw);
                    }
                }
            }
            if (rt.stressSolver) {
                rt.stressSolver->release();
                rt.stressSolver = nullptr;
            }
            if (rt.accelerator) {
                rt.accelerator->release();
                rt.accelerator = nullptr;
            }
            if (rt.tkFamily) {
                rt.tkFamily->release();
                rt.tkFamily = nullptr;
            }
            if (rt.tkAsset) {
                rt.tkAsset->release();
                rt.tkAsset = nullptr;
            }
        }
        runtimeObjects.clear();
    }

    std::shared_ptr<PreparedBlastAsset> BuildOrGetPreparedAsset(const Scene& scene, const SceneObject& obj) {
        const uint64_t sig = ComputeBogeAssetSignature(scene, obj);
        auto cit = assetCache.find(sig);
        if (cit != assetCache.end()) {
            return cit->second;
        }

        std::vector<std::vector<Nv::Blast::Triangle>> islands;
        ExtractIslandsForMesh(scene, obj, islands);
        if (islands.empty()) return nullptr;

        Nv::Blast::FractureTool* fTool = NvBlastExtAuthoringCreateFractureTool();
        Nv::Blast::BlastBondGenerator* bondGen = NvBlastExtAuthoringCreateBondGenerator(nullptr);
        if (!fTool || !bondGen) {
            if (fTool) fTool->release();
            if (bondGen) bondGen->release();
            return nullptr;
        }

        fTool->setInteriorMaterialId(Nv::Blast::kMaterialInteriorId);
        std::vector<Nv::Blast::Mesh*> sourceMeshes;
        sourceMeshes.reserve(islands.size());
        for (const auto& isl : islands) {
            std::vector<NvcVec3> pos;
            std::vector<NvcVec3> nrm;
            std::vector<NvcVec2> uvs;
            std::vector<uint32_t> idx;
            pos.reserve(isl.size() * 3);
            nrm.reserve(isl.size() * 3);
            uvs.reserve(isl.size() * 3);
            idx.reserve(isl.size() * 3);
            for (const auto& tr : isl) {
                pos.push_back(tr.a.p); pos.push_back(tr.b.p); pos.push_back(tr.c.p);
                nrm.push_back(tr.a.n); nrm.push_back(tr.b.n); nrm.push_back(tr.c.n);
                uvs.push_back(tr.a.uv[0]); uvs.push_back(tr.b.uv[0]); uvs.push_back(tr.c.uv[0]);
                const uint32_t base = static_cast<uint32_t>(idx.size());
                idx.push_back(base + 0); idx.push_back(base + 1); idx.push_back(base + 2);
            }
            if (auto* bm = NvBlastExtAuthoringCreateMesh(
                    pos.data(), nrm.data(), uvs.data(),
                    static_cast<uint32_t>(pos.size()), idx.data(), static_cast<uint32_t>(idx.size()))) {
                sourceMeshes.push_back(bm);
            }
        }

        if (sourceMeshes.empty()) {
            fTool->release();
            bondGen->release();
            return nullptr;
        }

        fTool->setSourceMeshes(sourceMeshes.data(), static_cast<uint32_t>(sourceMeshes.size()));

        const int totalDesired = std::clamp(obj.boge.fragmentCount, 4, 64);
        const int partCount = static_cast<int>(sourceMeshes.size());
        const int perPartSites = std::max(2, (totalDesired + partCount - 1) / partCount);

        OgeBlastRng rng(obj.boge.randomSeed);
        for (uint32_t mi = 0; mi < static_cast<uint32_t>(sourceMeshes.size()); ++mi) {
            if (auto* vGen = NvBlastExtAuthoringCreateVoronoiSitesGenerator(sourceMeshes[mi], &rng)) {
                vGen->uniformlyGenerateSitesInMesh(static_cast<uint32_t>(perPartSites));
                const NvcVec3* sites = nullptr;
                const uint32_t siteCount = vGen->getVoronoiSites(sites);
                if (siteCount > 0 && sites) {
                    const int32_t cid = fTool->getChunkId(static_cast<int32_t>(mi));
                    if (cid >= 0) {
                        fTool->voronoiFracturing(static_cast<uint32_t>(cid), siteCount, sites, false);
                    }
                }
                vGen->release();
            }
        }

        OgeConvexMeshBuilder convexBuilder;
        Nv::Blast::ConvexDecompositionParams colParams{};
        colParams.maximumNumberOfHulls = 1;
        Nv::Blast::AuthoringResult* ares = NvBlastExtAuthoringProcessFracture(*fTool, *bondGen, convexBuilder, colParams, -1);

        std::shared_ptr<PreparedBlastAsset> prep;
        if (ares && ares->chunkCount > 0 && ares->chunkDescs) {
            prep = std::make_shared<PreparedBlastAsset>();
            prep->signature = sig;
            prep->detectedPartIslands = partCount;
            prep->chunkCount = ares->chunkCount;
            prep->chunkDescs.assign(ares->chunkDescs, ares->chunkDescs + ares->chunkCount);
            if (ares->bondCount > 0 && ares->bondDescs) {
                prep->bondDescs.assign(ares->bondDescs, ares->bondDescs + ares->bondCount);
            }
            prep->chunks.resize(ares->chunkCount);

            glm::vec3 wholeMin(1e9f), wholeMax(-1e9f);
            for (uint32_t ci = 0; ci < ares->chunkCount; ++ci) {
                auto& outC = prep->chunks[ci];
                const uint32_t tStart = ares->geometryOffset[ci];
                const uint32_t tEnd = ares->geometryOffset[ci + 1];
                outC.vertices.reserve(static_cast<size_t>(tEnd - tStart) * 3);
                outC.isInteriorTri.reserve(static_cast<size_t>(tEnd - tStart));
                glm::vec3 cMin(1e9f), cMax(-1e9f);
                for (uint32_t ti = tStart; ti < tEnd; ++ti) {
                    const Nv::Blast::Triangle& tr = ares->geometry[ti];
                    const glm::vec3 pa(tr.a.p.x, tr.a.p.y, tr.a.p.z);
                    const glm::vec3 pb(tr.b.p.x, tr.b.p.y, tr.b.p.z);
                    const glm::vec3 pc(tr.c.p.x, tr.c.p.y, tr.c.p.z);
                    glm::vec3 na(tr.a.n.x, tr.a.n.y, tr.a.n.z);
                    glm::vec3 nb(tr.b.n.x, tr.b.n.y, tr.b.n.z);
                    glm::vec3 nc(tr.c.n.x, tr.c.n.y, tr.c.n.z);
                    if (glm::length(na) < 1e-4f) na = glm::vec3(0, 0, 1);
                    if (glm::length(nb) < 1e-4f) nb = glm::vec3(0, 0, 1);
                    if (glm::length(nc) < 1e-4f) nc = glm::vec3(0, 0, 1);
                    outC.vertices.push_back({pa, glm::normalize(na)});
                    outC.vertices.push_back({pb, glm::normalize(nb)});
                    outC.vertices.push_back({pc, glm::normalize(nc)});
                    outC.isInteriorTri.push_back(static_cast<uint8_t>(tr.materialId == static_cast<int32_t>(Nv::Blast::kMaterialInteriorId) ? 1 : 0));
                    cMin = glm::min(cMin, glm::min(pa, glm::min(pb, pc)));
                    cMax = glm::max(cMax, glm::max(pa, glm::max(pb, pc)));
                }
                wholeMin = glm::min(wholeMin, cMin);
                wholeMax = glm::max(wholeMax, cMax);

                if (ares->collisionHullOffset && ares->collisionHull) {
                    const uint32_t hStart = ares->collisionHullOffset[ci];
                    const uint32_t hEnd = ares->collisionHullOffset[ci + 1];
                    for (uint32_t hi = hStart; hi < hEnd; ++hi) {
                        const auto* hull = ares->collisionHull[hi];
                        if (!hull || !hull->points) continue;
                        for (uint32_t pi = 0; pi < hull->pointsCount; ++pi) {
                            outC.hullPoints.emplace_back(hull->points[pi].x, hull->points[pi].y, hull->points[pi].z);
                        }
                    }
                }
                outC.centroid = glm::vec3(
                    prep->chunkDescs[ci].centroid[0],
                    prep->chunkDescs[ci].centroid[1],
                    prep->chunkDescs[ci].centroid[2]
                );
                outC.volume = std::max(prep->chunkDescs[ci].volume, 0.002f);
                outC.halfExtents = (cMin.x <= cMax.x) ? glm::max((cMax - cMin) * 0.5f, glm::vec3(0.02f)) : glm::vec3(0.1f);
                outC.isSupport = (prep->chunkDescs[ci].flags & NvBlastChunkDesc::SupportFlag) != 0;
            }
            prep->boundsMin = (wholeMin.x <= wholeMax.x) ? wholeMin : glm::vec3(-0.5f);
            prep->boundsMax = (wholeMin.x <= wholeMax.x) ? wholeMax : glm::vec3(0.5f);

            // Guarantee destructible neighbor bonds when authoring yielded separated/unbonded support chunks
            if (prep->bondDescs.empty() && prep->chunkCount > 1) {
                std::vector<uint32_t> supIdx;
                for (uint32_t ci = 0; ci < prep->chunkCount; ++ci) {
                    if (prep->chunks[ci].isSupport) supIdx.push_back(ci);
                }
                for (size_t a = 0; a < supIdx.size(); ++a) {
                    uint32_t bestB = UINT32_MAX;
                    float bestD = 1e9f;
                    for (size_t b = a + 1; b < supIdx.size(); ++b) {
                        const float d = glm::length(prep->chunks[supIdx[a]].centroid - prep->chunks[supIdx[b]].centroid);
                        if (d < bestD) {
                            bestD = d;
                            bestB = supIdx[b];
                        }
                    }
                    if (bestB != UINT32_MAX) {
                        NvBlastBondDesc fb{};
                        fb.chunkIndices[0] = supIdx[a];
                        fb.chunkIndices[1] = bestB;
                        fb.bond.area = 1.0f;
                        const glm::vec3 mid = (prep->chunks[supIdx[a]].centroid + prep->chunks[bestB].centroid) * 0.5f;
                        fb.bond.centroid[0] = mid.x;
                        fb.bond.centroid[1] = mid.y;
                        fb.bond.centroid[2] = mid.z;
                        fb.bond.normal[0] = 0.0f;
                        fb.bond.normal[1] = 0.0f;
                        fb.bond.normal[2] = 1.0f;
                        prep->bondDescs.push_back(fb);
                    }
                }
            }

            // If anchored base is requested, bond bottom support chunks to the world node (UINT32_MAX)
            if (obj.boge.supportAnchoredBase && prep->boundsMax.z > prep->boundsMin.z) {
                const float zCutoff = prep->boundsMin.z + (prep->boundsMax.z - prep->boundsMin.z) * 0.22f;
                uint32_t addedWorldBonds = 0;
                uint32_t lowestSupportIdx = UINT32_MAX;
                float lowestZ = 1e9f;
                for (uint32_t ci = 0; ci < prep->chunkCount; ++ci) {
                    if (!prep->chunks[ci].isSupport) continue;
                    const float cz = prep->chunks[ci].centroid.z;
                    if (cz < lowestZ) {
                        lowestZ = cz;
                        lowestSupportIdx = ci;
                    }
                    if (cz <= zCutoff) {
                        NvBlastBondDesc wb{};
                        wb.chunkIndices[0] = ci;
                        wb.chunkIndices[1] = UINT32_MAX;
                        wb.bond.area = 1.0f;
                        wb.bond.centroid[0] = prep->chunks[ci].centroid.x;
                        wb.bond.centroid[1] = prep->chunks[ci].centroid.y;
                        wb.bond.centroid[2] = prep->chunks[ci].centroid.z;
                        wb.bond.normal[0] = 0.0f;
                        wb.bond.normal[1] = 0.0f;
                        wb.bond.normal[2] = -1.0f;
                        prep->bondDescs.push_back(wb);
                        ++addedWorldBonds;
                    }
                }
                if (addedWorldBonds == 0 && lowestSupportIdx != UINT32_MAX) {
                    NvBlastBondDesc wb{};
                    wb.chunkIndices[0] = lowestSupportIdx;
                    wb.chunkIndices[1] = UINT32_MAX;
                    wb.bond.area = 1.0f;
                    wb.bond.normal[2] = -1.0f;
                    prep->bondDescs.push_back(wb);
                }
            }
            prep->bondCount = static_cast<uint32_t>(prep->bondDescs.size());
            assetCache[sig] = prep;
        }

        if (ares) {
            NvBlastExtAuthoringReleaseAuthoringResult(convexBuilder, ares);
        }
        for (auto* m : sourceMeshes) {
            if (m) m->release();
        }
        bondGen->release();
        fTool->release();
        return prep;
    }
};

BogeBlastWorld::BogeBlastWorld() : impl_(std::make_unique<Impl>()) {}

BogeBlastWorld::~BogeBlastWorld() = default;

bool BogeBlastWorld::PrepareObjectAsset(const Scene& scene, SceneObject& obj) {
    if (!impl_ || !obj.boge.enabled || !IsEligibleForBoge(obj.shape)) return false;
    const auto prep = impl_->BuildOrGetPreparedAsset(scene, obj);
    if (!prep) return false;
    obj.boge.detectedPartIslands = prep->detectedPartIslands;
    return true;
}

void BogeBlastWorld::Clear(PhysicsWorld* physics) {
    if (impl_) {
        impl_->ClearRuntime(physics);
    }
}

void BogeBlastWorld::BuildFromScene(Scene& scene, PhysicsWorld& physics) {
    if (!impl_ || !impl_->tkFramework || !impl_->tkGroup) return;
    impl_->ClearRuntime(&physics);
    impl_->activePhysics = &physics;
    impl_->activeScene = &scene;

    for (auto& obj : scene.objects) {
        obj.boge.renderChunks.clear();
        obj.boge.runtimeFractured = false;
        obj.boge.aliveChunkCount = 0;
        obj.boge.fracturedChunkCount = 0;

        if (!obj.boge.enabled || !IsEligibleForBoge(obj.shape)) {
            continue;
        }

        const auto prep = impl_->BuildOrGetPreparedAsset(scene, obj);
        if (!prep || prep->chunkDescs.empty()) continue;

        obj.position = obj.initialPosition;
        obj.rotation = glm::normalize(obj.initialRotation);

        Nv::Blast::TkAssetDesc tDesc;
        tDesc.chunkCount = prep->chunkCount;
        tDesc.chunkDescs = prep->chunkDescs.data();
        tDesc.bondCount = prep->bondCount;
        tDesc.bondDescs = prep->bondCount > 0 ? prep->bondDescs.data() : nullptr;
        tDesc.bondFlags = nullptr;

        Nv::Blast::TkAsset* tkAsset = impl_->tkFramework->createAsset(tDesc);
        if (!tkAsset) continue;

        Nv::Blast::TkActorDesc aDesc(tkAsset);
        const float bondH = std::max(obj.boge.bondStrength, 1.0f);
        std::vector<float> bondHealths(prep->bondCount, bondH);
        if (obj.boge.supportAnchoredBase && prep->bondCount > 0) {
            for (uint32_t bi = 0; bi < prep->bondCount; ++bi) {
                if (prep->bondDescs[bi].chunkIndices[0] == UINT32_MAX ||
                    prep->bondDescs[bi].chunkIndices[1] == UINT32_MAX) {
                    bondHealths[bi] = bondH * 3.5f;
                }
            }
            aDesc.initialBondHealths = bondHealths.data();
        } else {
            aDesc.uniformInitialBondHealth = bondH;
        }
        aDesc.uniformInitialLowerSupportChunkHealth = bondH;
        Nv::Blast::TkActor* rootActor = impl_->tkFramework->createActor(aDesc);
        if (!rootActor) {
            tkAsset->release();
            continue;
        }

        Nv::Blast::TkFamily& family = rootActor->getFamily();
        family.addListener(*impl_);
        impl_->tkGroup->addActor(*rootActor);

        BogeRuntimeObject rt;
        rt.objId = obj.id;
        rt.prepared = prep;
        rt.tkAsset = tkAsset;
        rt.tkFamily = &family;

        if (const NvBlastAsset* llAsset = tkAsset->getAssetLL()) {
            rt.accelerator = NvBlastExtDamageAcceleratorCreate(llAsset, 0);
        }
        if (obj.boge.complexity == BogeComplexityLevel::UltraVoronoi ||
            obj.boge.complexity == BogeComplexityLevel::Balanced) {
            if (const NvBlastFamily* llFam = family.getFamilyLL()) {
                Nv::Blast::ExtStressSolverSettings sSet{};
                sSet.compressionElasticLimit = bondH * 2.5f;
                sSet.compressionFatalLimit = bondH * 8.0f;
                rt.stressSolver = Nv::Blast::ExtStressSolver::create(*llFam, sSet);
                if (rt.stressSolver) {
                    rt.stressSolver->setAllNodesInfoFromLL(500.0f);
                    if (rootActor->getActorLL()) {
                        rt.stressSolver->notifyActorCreated(*rootActor->getActorLL());
                    }
                }
            }
        }

        const bool intactDynamic = (obj.pegoType == PegoPhysicsType::Dynamic);
        std::vector<uint32_t> vis;
        const uint32_t visCount = rootActor->getVisibleChunkCount();
        vis.resize(visCount);
        if (visCount > 0) {
            rootActor->getVisibleChunkIndices(vis.data(), visCount);
        }
        glm::vec3 centroidLocal(0.0f);
        float totalVol = 0.0f;
        glm::vec3 weightedCentroid(0.0f);
        for (uint32_t cIdx : vis) {
            if (cIdx >= prep->chunks.size()) continue;
            const float vol = std::max(prep->chunks[cIdx].volume, 0.002f);
            totalVol += vol;
            weightedCentroid += prep->chunks[cIdx].centroid * vol;
        }
        if (totalVol > 1e-6f) centroidLocal = weightedCentroid / totalVol;
        const glm::vec3 hx = glm::max((prep->boundsMax - prep->boundsMin) * 0.5f, glm::vec3(0.1f));
        const float massKg = std::clamp(obj.material.massKg, 0.6f, 600.0f);
        const uint32_t bodyRaw = physics.CreateManagedBodyForObject(scene, obj, true);
        obj.physicsBodyId = bodyRaw;

        RuntimeActorState st;
        st.token = impl_->nextActorToken++;
        st.actor = rootActor;
        st.bodyRaw = bodyRaw;
        st.isDynamic = intactDynamic;
        st.isBoundToWorld = obj.boge.supportAnchoredBase && rootActor->hasExternalBonds();
        st.massKg = massKg;
        st.visibleChunkIndices = std::move(vis);
        st.boundsHalfExtents = hx;
        st.centroidLocal = centroidLocal;
        rootActor->userData = reinterpret_cast<void*>(static_cast<uintptr_t>(st.token));
        rt.actors.push_back(std::move(st));

        impl_->SyncRenderChunks(obj, rt);
        impl_->runtimeObjects[obj.id] = std::move(rt);
    }
}

void BogeBlastWorld::Step(Scene& scene, PhysicsWorld& physics, float dt) {
    if (!impl_ || !impl_->tkGroup || !scene.pegoGlobal.simulationActive) return;
    impl_->activeScene = &scene;
    impl_->activePhysics = &physics;

    // 1. Drain JoltPhysics PEGO -> BOGE collisions and convert forceful hits into Blast damage
    const auto impacts = physics.ConsumeBogeCollisionImpacts();
    for (const auto& imp : impacts) {
        SceneObject* obj = scene.FindById(imp.bogeObjId);
        if (!obj || !obj->boge.enabled) continue;
        if (imp.impactImpulse < obj->boge.impactThreshold) continue;

        auto rtit = impl_->runtimeObjects.find(obj->id);
        if (rtit != impl_->runtimeObjects.end() && rtit->second.hasFractured && imp.bogeBodyRaw != 0xFFFFFFFFu) {
            // Once fractured, skip floor/wall taps on already-loose single-chunk dynamic debris shards (prevents self-catapult pops)
            bool isLooseLeafShard = false;
            for (const auto& act : rtit->second.actors) {
                if (act.bodyRaw == imp.bogeBodyRaw) {
                    isLooseLeafShard = act.isDynamic && (act.visibleChunkIndices.size() <= 1);
                    break;
                }
            }
            if (isLooseLeafShard) continue;
        }

        const float excess = imp.impactImpulse / std::max(obj->boge.impactThreshold, 0.5f);
        const float dmgHealth = obj->boge.bondStrength * std::clamp(1.65f * excess, 1.55f, 6.0f);
        const float effRadius = obj->boge.damageRadiusMeters * std::clamp(0.95f + 0.12f * excess, 1.0f, 1.85f);
        const float keepFrac = std::clamp(
            0.88f - (obj->boge.bondStrength / (imp.impactImpulse * 12.0f + 1.0f)),
            0.30f,
            0.88f
        );

        impl_->pendingStrikerBodyRaw = imp.otherBodyRaw;
        impl_->pendingStrikerVel = imp.strikerRelativeVel;
        impl_->pendingStrikerMassKg = imp.otherMassKg;
        impl_->pendingStrikerProxy = PhysicsWorld::BakedStrikerProxySpec{};
        if (imp.otherBodyRaw != 0xFFFFFFFFu && glm::length(imp.strikerRelativeVel) > 0.35f) {
            impl_->pendingStrikerProxy.active = true;
            impl_->pendingStrikerProxy.isCapsule = false;
            impl_->pendingStrikerProxy.isKinematic = (imp.otherMassKg >= 79.9f);
            impl_->pendingStrikerProxy.sourceBodyRaw = imp.otherBodyRaw;
            impl_->pendingStrikerProxy.velocity = imp.strikerRelativeVel * keepFrac;
            impl_->pendingStrikerProxy.massKg = std::max(imp.otherMassKg, 1.0f);
            impl_->pendingStrikerProxy.activeDurationSec = 0.25f;
        }
        const bool fractured = ApplyDamageAtWorldPoint(
            scene,
            physics,
            obj->id,
            imp.worldPoint,
            imp.worldNormal,
            dmgHealth,
            effRadius,
            obj->boge.scatterImpulse
        );
        impl_->pendingStrikerBodyRaw = 0xFFFFFFFFu;
        impl_->pendingStrikerVel = glm::vec3(0.0f);
        impl_->pendingStrikerMassKg = 0.0f;
        impl_->pendingStrikerProxy = PhysicsWorld::BakedStrikerProxySpec{};

        if (fractured && imp.otherBodyRaw != 0xFFFFFFFFu) {
            physics.ApplyStrikerBreakthroughVelocity(imp.otherBodyRaw, imp.strikerRelativeVel, keepFrac);
        }
    }

    // 2. Step Stress Solver on anchored structures & advance collisionless baked debris + fade-out
    const float clampedDt = std::clamp(dt, 0.0f, 0.1f);
    for (auto& obj : scene.objects) {
        if (!obj.boge.enabled) continue;
        auto it = impl_->runtimeObjects.find(obj.id);
        if (it == impl_->runtimeObjects.end()) continue;
        BogeRuntimeObject& rt = it->second;
        rt.nudgeCooldownSec = std::max(0.0f, rt.nudgeCooldownSec - clampedDt);

        if (!rt.debrisChunks.empty() && clampedDt > 0.0f) {
            for (auto& dc : rt.debrisChunks) {
                dc.elapsedSec += clampedDt;
                if (dc.elapsedSec >= dc.endTimeSec) {
                    dc.finished = true;
                }
            }
            rt.debrisChunks.erase(
                std::remove_if(rt.debrisChunks.begin(), rt.debrisChunks.end(),
                    [](const BakedDebrisChunk& d) { return d.finished; }),
                rt.debrisChunks.end()
            );
        }

        if (rt.stressSolver && rt.hasFractured && obj.boge.supportAnchoredBase && !rt.actors.empty()) {
            bool anyBrokenByStress = false;
            for (const auto& actState : rt.actors) {
                if (!actState.actor || !actState.isBoundToWorld || !actState.actor->getActorLL()) continue;
                const NvcVec3 grav{0.0f, 0.0f, scene.pegoGlobal.gravityZ};
                rt.stressSolver->addGravity(*actState.actor->getActorLL(), grav);
            }
            rt.stressSolver->update();
            if (rt.stressSolver->getOverstressedBondCount() > 0) {
                for (size_t ai = 0; ai < rt.actors.size(); ++ai) {
                    auto* tkA = rt.actors[ai].actor;
                    if (!tkA || !tkA->getActorLL()) continue;
                    NvBlastFractureBuffers cmds{};
                    rt.stressSolver->generateFractureCommands(*tkA->getActorLL(), cmds);
                    if (cmds.bondFractureCount > 0 || cmds.chunkFractureCount > 0) {
                        tkA->applyFracture(nullptr, &cmds);
                        anyBrokenByStress = true;
                    }
                }
            }
            if (anyBrokenByStress) {
                impl_->activeProcessObj = &rt;
                impl_->pendingDamageWorldPoint = obj.position;
                impl_->pendingDamageDir = glm::vec3(0.0f, 0.0f, -1.0f);
                impl_->pendingScatterImpulse = obj.boge.scatterImpulse * 0.45f;
                impl_->tkGroup->process();
                impl_->activeProcessObj = nullptr;
                impl_->FlushPendingPrebakeBatches();
            }
        }

        impl_->SyncRenderChunks(obj, rt);
    }
}

bool BogeBlastWorld::ApplyDamageAtWorldPoint(
    Scene& scene,
    PhysicsWorld& physics,
    uint32_t targetObjId,
    const glm::vec3& worldPoint,
    const glm::vec3& impulseDir,
    float damageHealth,
    float radiusMeters,
    float scatterImpulse
) {
    if (!impl_ || !impl_->tkGroup) return false;
    SceneObject* obj = scene.FindById(targetObjId);
    auto rtit = impl_->runtimeObjects.find(targetObjId);
    if (!obj || !obj->boge.enabled || rtit == impl_->runtimeObjects.end()) return false;

    BogeRuntimeObject& rt = rtit->second;
    if (rt.actors.empty()) return false;

    const float rawDmg = std::max(damageHealth, 0.0f);
    if (rawDmg <= 1e-4f) return false;

    impl_->activeScene = &scene;
    impl_->activePhysics = &physics;
    impl_->activeProcessObj = &rt;
    impl_->pendingDamageWorldPoint = worldPoint;
    impl_->pendingDamageDir = (glm::length(impulseDir) > 1e-4f) ? glm::normalize(impulseDir) : glm::vec3(0.0f, 0.0f, 1.0f);
    impl_->pendingScatterImpulse = scatterImpulse;

    NvBlastDamageProgram program{
        NvBlastExtFalloffGraphShader,
        NvBlastExtFalloffSubgraphShader
    };

    struct QueuedDmgStorage {
        NvBlastExtRadialDamageDesc desc{};
        NvBlastExtProgramParams params{&desc, nullptr, nullptr};
    };
    std::vector<QueuedDmgStorage> dmgQueue;
    dmgQueue.reserve(rt.actors.size());

    bool queuedAny = false;
    for (const auto& actState : rt.actors) {
        if (!actState.actor) continue;
        glm::vec3 aPos = obj->position;
        glm::quat aRot = obj->rotation;
        if (actState.bodyRaw != 0xFFFFFFFFu) {
            physics.GetManagedRigidBodyTransform(actState.bodyRaw, aPos, aRot);
        }
        const glm::vec3 localPt = glm::inverse(glm::normalize(aRot)) * (worldPoint - aPos);
        const float distToCentroid = glm::length(localPt - actState.centroidLocal);
        const float actorRadius = glm::length(actState.boundsHalfExtents) + std::max(radiusMeters, 0.25f);
        if (rt.actors.size() > 1 && distToCentroid > actorRadius) {
            continue;
        }

        dmgQueue.emplace_back();
        QueuedDmgStorage& qs = dmgQueue.back();
        qs.desc.damage = rawDmg;
        qs.desc.position[0] = localPt.x;
        qs.desc.position[1] = localPt.y;
        qs.desc.position[2] = localPt.z;
        qs.desc.maxRadius = std::max(radiusMeters, 0.25f);
        qs.desc.minRadius = qs.desc.maxRadius * 0.72f;
        qs.params.damageDesc = &qs.desc;
        qs.params.material = nullptr;
        qs.params.accelerator = rt.accelerator;
        actState.actor->damage(program, &qs.params);
        queuedAny = true;

        if (!actState.isDynamic && actState.bodyRaw != 0xFFFFFFFFu) {
            // Even before full split, notify stress solver if active
            if (rt.stressSolver && actState.actor->getActorLL()) {
                const glm::vec3 lDir = glm::inverse(glm::normalize(aRot)) * impl_->pendingDamageDir * (damageHealth * 25.0f);
                rt.stressSolver->addForce(*actState.actor->getActorLL(), {localPt.x, localPt.y, localPt.z}, {lDir.x, lDir.y, lDir.z});
            }
        }
    }

    if (queuedAny) {
        const bool hadSplitBefore = rt.hasFractured;
        impl_->splitOccurredInProcess = false;
        impl_->tkGroup->process();
        impl_->activeProcessObj = nullptr;
        impl_->FlushPendingPrebakeBatches();
        // Throttle gentle secondary push on already-loose shards so sustained actions (e.g. Run) never stack 60Hz boosts
        if (hadSplitBefore && !impl_->splitOccurredInProcess && scatterImpulse > 0.01f && rt.nudgeCooldownSec <= 0.0f) {
            rt.nudgeCooldownSec = 0.45f;
            for (const auto& actState : rt.actors) {
                if (!actState.isDynamic || actState.bodyRaw == 0xFFFFFFFFu) continue;
                glm::vec3 aPos(0.0f);
                glm::quat aRot(1, 0, 0, 0);
                physics.GetManagedRigidBodyTransform(actState.bodyRaw, aPos, aRot);
                const float d = glm::length(aPos - worldPoint);
                if (d <= std::max(radiusMeters, 0.4f)) {
                    const float dv = std::clamp(scatterImpulse * 0.45f, 0.15f, 1.6f);
                    const glm::vec3 push = glm::normalize(impl_->pendingDamageDir + glm::vec3(0, 0, 0.15f)) * (actState.massKg * dv);
                    physics.ApplyManagedRigidBodyImpulse(actState.bodyRaw, push, worldPoint);
                }
            }
        }
    }

    impl_->activeProcessObj = nullptr;
    impl_->SyncRenderChunks(*obj, rt);
    return queuedAny && rt.hasFractured;
}

int BogeBlastWorld::TriggerCharacterActionDamage(
    Scene& scene,
    PhysicsWorld& physics,
    uint32_t characterObjId,
    const glm::vec3& charPos,
    const glm::vec3& rayOrigin,
    const glm::vec3& forwardDir,
    CharacterAnimRole role,
    uint32_t clipId,
    float powerMultiplier,
    const glm::vec3& strikerVelocity,
    float strikerMassKg
) {
    if (!impl_) return 0;

    auto objectAcceptsAction = [role, clipId](const SceneObject& o) -> bool {
        if (!o.boge.enabled || o.boge.destroyActions.empty()) return false;
        for (const auto& act : o.boge.destroyActions) {
            if (clipId != 0 && act.clipId != 0 && act.clipId == clipId) return true;
            if (act.clipId == 0 && act.role == role) return true;
        }
        return false;
    };

    const glm::vec3 dirN = (glm::length(forwardDir) > 1e-4f) ? glm::normalize(forwardDir) : glm::vec3(0.0f, -1.0f, 0.0f);
    int hitCount = 0;

    auto applyCharDamage = [&](const SceneObject* tgt, const glm::vec3& hitPt, float dmgMult, bool useCapsuleProxy) -> bool {
        if (!tgt) return false;
        auto rtit = impl_->runtimeObjects.find(tgt->id);
        if (rtit != impl_->runtimeObjects.end()) {
            const BogeRuntimeObject& rt = rtit->second;
            bool hasMultiChunkUnsplit = false;
            for (const auto& a : rt.actors) {
                if (!a.isDynamic || a.visibleChunkIndices.size() > 1) {
                    hasMultiChunkUnsplit = true;
                    break;
                }
            }
            if (!hasMultiChunkUnsplit && rt.nudgeCooldownSec > 0.0f) {
                return false;
            }
        }
        impl_->pendingStrikerBodyRaw = 0xFFFFFFFFu;
        impl_->pendingStrikerVel = strikerVelocity;
        impl_->pendingStrikerMassKg = strikerMassKg;
        impl_->pendingStrikerProxy = PhysicsWorld::BakedStrikerProxySpec{};
        if (useCapsuleProxy && glm::length(strikerVelocity) > 0.25f) {
            const float sSpd = glm::length(strikerVelocity);
            const float distToHit = glm::length(glm::vec2(hitPt.x - charPos.x, hitPt.y - charPos.y));
            const float reachTime = (role == CharacterAnimRole::Run) ? (distToHit / std::max(sSpd, 1.0f)) : 0.0f;
            impl_->pendingStrikerProxy.active = true;
            impl_->pendingStrikerProxy.isCapsule = true;
            impl_->pendingStrikerProxy.isKinematic = true;
            impl_->pendingStrikerProxy.worldPos = charPos;
            impl_->pendingStrikerProxy.velocity = strikerVelocity;
            impl_->pendingStrikerProxy.capsuleRadius = 0.38f;
            impl_->pendingStrikerProxy.capsuleHalfHeight = 0.54f;
            impl_->pendingStrikerProxy.massKg = strikerMassKg;
            impl_->pendingStrikerProxy.activeDurationSec = (role == CharacterAnimRole::Run)
                ? std::clamp(reachTime + 0.36f, 0.30f, 0.78f)
                : 0.18f;
        }
        const float dmg = tgt->boge.bondStrength * dmgMult * std::max(powerMultiplier, 0.5f);
        const bool ok = ApplyDamageAtWorldPoint(scene, physics, tgt->id, hitPt, dirN, dmg, tgt->boge.damageRadiusMeters, tgt->boge.scatterImpulse);
        impl_->pendingStrikerVel = glm::vec3(0.0f);
        impl_->pendingStrikerMassKg = 0.0f;
        impl_->pendingStrikerProxy = PhysicsWorld::BakedStrikerProxySpec{};
        return ok;
    };

    if (role == CharacterAnimRole::AimShoot) {
        const RaycastHit rh = physics.RaycastScene(scene, rayOrigin, dirN, 48.0f, characterObjId);
        if (rh.hit && rh.objectId != 0) {
            if (const SceneObject* tgt = scene.FindById(rh.objectId)) {
                if (objectAcceptsAction(*tgt) && applyCharDamage(tgt, rh.position, 2.4f, false)) {
                    ++hitCount;
                }
            }
        }
        return hitCount;
    }

    // Melee / dash / jump / interact strike: target ONLY the struck object in front of the character
    const glm::vec3 strikeCenter = charPos + glm::vec3(dirN.x, dirN.y, 0.0f) * 0.95f + glm::vec3(0.0f, 0.0f, 0.95f);
    uint32_t chosenId = 0;
    glm::vec3 chosenHitPt = strikeCenter;

    const RaycastHit forwardHit = physics.RaycastScene(scene, charPos + glm::vec3(0.0f, 0.0f, 1.0f), dirN, 2.5f, characterObjId);
    if (forwardHit.hit && forwardHit.objectId != 0) {
        if (const SceneObject* tgt = scene.FindById(forwardHit.objectId)) {
            if (objectAcceptsAction(*tgt)) {
                chosenId = tgt->id;
                chosenHitPt = forwardHit.position;
            }
        }
    }
    if (chosenId == 0) {
        const RaycastHit lowHit = physics.RaycastScene(scene, charPos + glm::vec3(0.0f, 0.0f, 0.45f), dirN, 2.3f, characterObjId);
        if (lowHit.hit && lowHit.objectId != 0) {
            if (const SceneObject* tgt = scene.FindById(lowHit.objectId)) {
                if (objectAcceptsAction(*tgt)) {
                    chosenId = tgt->id;
                    chosenHitPt = lowHit.position;
                }
            }
        }
    }
    if (chosenId == 0 && role == CharacterAnimRole::Jump) {
        const RaycastHit downHit = physics.RaycastScene(scene, charPos + glm::vec3(0.0f, 0.0f, 0.35f), glm::vec3(0.0f, 0.0f, -1.0f), 1.25f, characterObjId);
        if (downHit.hit && downHit.objectId != 0) {
            if (const SceneObject* tgt = scene.FindById(downHit.objectId)) {
                if (objectAcceptsAction(*tgt)) {
                    chosenId = tgt->id;
                    chosenHitPt = downHit.position;
                }
            }
        }
    }

    auto closestPointInWorldBox = [](const glm::vec3& p, const SceneObject& o, const glm::vec3& localMin, const glm::vec3& localMax) {
        const glm::quat invQ = glm::inverse(glm::normalize(o.rotation));
        const glm::vec3 lp = invQ * (p - o.position);
        const glm::vec3 clamped = glm::clamp(lp, localMin, localMax);
        return o.position + glm::normalize(o.rotation) * clamped;
    };

    if (chosenId == 0) {
        float bestDist = 1.45f;
        for (const auto& obj : scene.objects) {
            if (!objectAcceptsAction(obj)) continue;
            glm::vec3 localMin = -glm::abs(obj.halfExtents * obj.scale);
            glm::vec3 localMax = glm::abs(obj.halfExtents * obj.scale);
            if (obj.shape == ShapeType::Mesh) {
                if (const MeshAsset* ma = scene.FindMeshAsset(obj.meshAssetId)) {
                    const glm::vec3 s = glm::abs(obj.scale);
                    const glm::vec3 p0 = ma->boundsMin * s;
                    const glm::vec3 p1 = ma->boundsMax * s;
                    localMin = glm::min(p0, p1);
                    localMax = glm::max(p0, p1);
                }
            }
            const glm::vec3 surfacePt = closestPointInWorldBox(strikeCenter, obj, localMin, localMax);
            const float d = glm::length(surfacePt - strikeCenter);
            const glm::vec3 toSurf = surfacePt - (charPos + glm::vec3(0.0f, 0.0f, 0.90f));
            const float tLen = glm::length(toSurf);
            const float forwardDot = (tLen > 1e-4f) ? glm::dot(toSurf / tLen, dirN) : 1.0f;
            if (d <= bestDist && forwardDot > 0.35f) {
                bestDist = d;
                chosenId = obj.id;
                chosenHitPt = surfacePt;
            }
        }
    }

    if (chosenId != 0) {
        if (const SceneObject* tgt = scene.FindById(chosenId)) {
            if (applyCharDamage(tgt, chosenHitPt, 1.45f, true)) {
                ++hitCount;
            }
        }
    }
    return hitCount;
}

} // namespace oge
