// ZEGO Vivo: real-time cloth <-> character interaction (see zego_live.hpp).
#include "physics/zego_live.hpp"
#include "procgen/terrain_world.hpp"
#include "physics/zego_cloth.hpp"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <numeric>
#include <unordered_map>
#include <unordered_set>

namespace oge {

const char* ZegoLiveQualityLabel(int quality) {
    switch (quality) {
    case 0: return "Ligera (muchas telas, menos detalle)";
    case 2: return "Alta (más detalle, más CPU)";
    default: return "Equilibrada (recomendada)";
    }
}

// ---------------------------------------------------------------------------------------------
// Body proxy of skinned characters
// ---------------------------------------------------------------------------------------------
namespace {

constexpr size_t kMaxSamplesPerEnd = 16;

void PickEvenly(const std::vector<uint32_t>& src, size_t maxCount, std::vector<uint32_t>& out) {
    out.clear();
    if (src.empty()) return;
    if (src.size() <= maxCount) {
        out = src;
        return;
    }
    for (size_t i = 0; i < maxCount; ++i) out.push_back(src[(i * src.size()) / maxCount]);
}

glm::vec3 MeanOf(const std::vector<glm::vec3>& pts, const std::vector<uint32_t>& idx) {
    glm::vec3 m(0.0f);
    size_t n = 0;
    for (uint32_t i : idx) {
        if (i < pts.size()) {
            m += pts[i];
            ++n;
        }
    }
    return n ? m / static_cast<float>(n) : m;
}

} // namespace

ZegoBodyProxy BuildZegoBodyProxy(const std::vector<glm::vec3>& rest, const std::vector<int>& bone) {
    ZegoBodyProxy proxy;
    if (rest.empty() || bone.size() != rest.size()) return proxy;
    std::unordered_map<int, std::vector<uint32_t>> groups;
    for (uint32_t i = 0; i < rest.size(); ++i) groups[bone[i]].push_back(i);
    const size_t minVerts = std::max<size_t>(12, rest.size() / 400); // Skip tiny groups (finger tips...)
    std::vector<int> keys;
    for (const auto& [b, v] : groups) keys.push_back(b);
    std::sort(keys.begin(), keys.end());
    for (int b : keys) {
        const auto& idx = groups[b];
        if (idx.size() < minVerts) continue;
        glm::vec3 c(0.0f);
        for (uint32_t i : idx) c += rest[i];
        c /= static_cast<float>(idx.size());
        // Principal axis (power iteration on the covariance)
        glm::mat3 cov(0.0f);
        for (uint32_t i : idx) {
            const glm::vec3 d = rest[i] - c;
            cov += glm::outerProduct(d, d);
        }
        glm::vec3 axis(0.3f, 0.5f, 0.8f);
        for (int it = 0; it < 24; ++it) {
            const glm::vec3 n = cov * axis;
            const float l = glm::length(n);
            if (l < 1e-12f) break;
            axis = n / l;
        }
        axis = glm::normalize(axis);
        std::vector<std::pair<float, uint32_t>> proj;
        proj.reserve(idx.size());
        for (uint32_t i : idx) proj.push_back({glm::dot(rest[i] - c, axis), i});
        std::sort(proj.begin(), proj.end());
        std::vector<uint32_t> low, high;
        for (size_t k = 0; k < proj.size(); ++k) (k < proj.size() / 2 ? low : high).push_back(proj[k].second);
        ZegoBodyCapsule cap;
        PickEvenly(low, kMaxSamplesPerEnd, cap.lowSamples);
        PickEvenly(high, kMaxSamplesPerEnd, cap.highSamples);
        const glm::vec3 a = MeanOf(rest, cap.lowSamples);
        const glm::vec3 bb = MeanOf(rest, cap.highSamples);
        const float len = glm::length(bb - a);
        const float tA = glm::dot(a - c, axis), tB = glm::dot(bb - c, axis);
        // Perpendicular spread -> radius (robust percentile); length extension from the extremes.
        std::vector<float> perp;
        perp.reserve(idx.size());
        for (uint32_t i : idx) {
            const glm::vec3 d = rest[i] - c;
            perp.push_back(glm::length(d - axis * glm::dot(d, axis)));
        }
        std::nth_element(perp.begin(), perp.begin() + static_cast<long>(perp.size() * 7 / 10), perp.end());
        cap.radius = std::clamp(perp[perp.size() * 7 / 10], 0.025f, 0.22f);
        const float tMin = proj[proj.size() / 20].first;
        const float tMax = proj[proj.size() - 1 - proj.size() / 20].first;
        if (len > 1e-4f) {
            cap.extendA = std::max(0.0f, (tA - tMin - cap.radius) / len);
            cap.extendB = std::max(0.0f, (tMax - tB - cap.radius) / len);
        }
        proxy.capsules.push_back(std::move(cap));
    }
    return proxy;
}

// ---------------------------------------------------------------------------------------------
// World
// ---------------------------------------------------------------------------------------------
namespace {

constexpr float kWakeLookahead = 0.45f; // Seconds of predicted motion used to wake cloth early
constexpr float kWakeMargin = 0.20f;
constexpr float kSleepDelay = 0.6f;

enum class ColKind : uint8_t { Sphere, Capsule, Box };

struct Collider {
    ColKind kind = ColKind::Sphere;
    glm::vec3 a0{0.0f}, b0{0.0f}; // Start of the frame (sphere center / capsule ends / box center)
    glm::vec3 a1{0.0f}, b1{0.0f}; // End of the frame
    glm::quat rot{1, 0, 0, 0};
    glm::vec3 half{0.0f};
    float radius = 0.0f;
    float friction = 0.5f;
    float skin = 0.0f;            // Extra contact distance (bodies get a little more)
    glm::vec3 bmin{0.0f}, bmax{0.0f};
};

struct Interactor {
    glm::vec3 center{0.0f};
    glm::vec3 velocity{0.0f};
    float radius = 0.5f;
};

struct Tri {
    glm::vec3 p0, p1, p2, n;
};

struct TriGrid {
    float cell = 0.35f;
    std::vector<Tri> tris;
    std::unordered_map<uint64_t, std::vector<uint32_t>> cells;

    static uint64_t Key(int x, int y, int z) {
        return (static_cast<uint64_t>(static_cast<uint32_t>(x + 1048576)) << 42) ^
               (static_cast<uint64_t>(static_cast<uint32_t>(y + 1048576)) << 21) ^
               static_cast<uint64_t>(static_cast<uint32_t>(z + 1048576));
    }
    void Insert(uint32_t t, float pad) {
        const Tri& tr = tris[t];
        const glm::vec3 mn = glm::min(glm::min(tr.p0, tr.p1), tr.p2) - glm::vec3(pad);
        const glm::vec3 mx = glm::max(glm::max(tr.p0, tr.p1), tr.p2) + glm::vec3(pad);
        const glm::ivec3 c0 = glm::ivec3(glm::floor(mn / cell));
        const glm::ivec3 c1 = glm::ivec3(glm::floor(mx / cell));
        for (int x = c0.x; x <= c1.x; ++x)
            for (int y = c0.y; y <= c1.y; ++y)
                for (int z = c0.z; z <= c1.z; ++z) cells[Key(x, y, z)].push_back(t);
    }
    const std::vector<uint32_t>* Query(const glm::vec3& p) const {
        const glm::ivec3 c = glm::ivec3(glm::floor(p / cell));
        auto it = cells.find(Key(c.x, c.y, c.z));
        return it == cells.end() ? nullptr : &it->second;
    }
};

struct DistC {
    uint32_t a, b;
    float rest;
};

struct LraC {
    uint32_t p, anchor;
    float maxDist;
};

struct Cloth {
    uint32_t objectId = 0;
    size_t objectIndex = 0;
    // Simulation state (world space)
    std::vector<glm::vec3> x, v;
    std::vector<float> invMass;
    std::vector<glm::vec3> restLocal;     // Welded rest positions (object space) for pinned unbaked vertices
    std::vector<uint32_t> pinned;
    std::vector<uint32_t> weldIndex;      // Asset corner -> particle
    std::vector<glm::uvec3> faces;
    std::vector<DistC> stretch, bend;
    std::vector<LraC> lra;
    std::vector<float> bendDyn;           // Baked: bend rest length from the bake each substep
    // Baked target (bake positions mapped to world)
    std::shared_ptr<const ZegoBakeCache> bake;
    std::vector<glm::vec3> tA, tB, tCur;  // Target at frame start / end / current substep
    glm::vec3 bakeMin{0.0f}, bakeMax{0.0f}; // Bounds of the whole bake (bake space)
    // Params
    float kStretch = 0.8f, kBend = 0.2f;
    float stretchLo = 0.96f, stretchHi = 1.02f;
    float thickness = 0.01f;
    float friction = 0.5f;
    float density = 0.15f;
    float particleMass = 0.001f;
    float follow = 0.6f;
    // Runtime
    bool awake = false;
    bool everWritten = false;
    float quietTime = 0.0f;
    float lastMotion = 0.0f;
    glm::vec3 boundsMin{0.0f}, boundsMax{0.0f}; // Current (world)
    std::vector<uint32_t> colliderIdx;          // Frame colliders touching this cloth
    std::shared_ptr<TriGrid> grid;              // Static mesh triangles near the cloth
    bool hasFloor = false;
    float floorZ = 0.0f;
    float priority = 0.0f;
    bool wantsAwake = false;
    float lodScale = 1.0f;
};

glm::vec3 XformPoint(const SceneObject& o, const glm::vec3& local) {
    return o.position + glm::normalize(o.rotation) * (o.scale * local);
}

bool IsPrimitiveCollider(ShapeType s) {
    return s == ShapeType::Box || s == ShapeType::Sphere || s == ShapeType::Capsule || s == ShapeType::Cylinder ||
           s == ShapeType::Mesh;
}

bool MayAnimate(const SceneObject& o) {
    return !o.animationChannels.empty() || !o.drivers.empty() || !o.constraints.empty() || o.parentId != 0;
}

float StretchStiffness(float stiffness) {
    const float t = std::log10(std::max(stiffness, 1.0f) / 300.0f) / std::log10(25.0f);
    return std::clamp(0.6f + 0.4f * t, 0.5f, 1.0f);
}

float BendStiffness(float bend) {
    return std::clamp(bend / (bend + 15.0f), 0.03f, 0.85f);
}

float IterStiffness(float k, int iterations) {
    return 1.0f - std::pow(1.0f - std::clamp(k, 0.0f, 0.999f), 1.0f / static_cast<float>(std::max(iterations, 1)));
}

void QualityParams(int q, int& substeps, int& iterations) {
    switch (q) {
    case 0: substeps = 1; iterations = 4; break;
    case 2: substeps = 3; iterations = 7; break;
    default: substeps = 2; iterations = 5; break;
    }
}

bool SampleBake(const ZegoBakeCache& bake, float frame, const glm::vec3& offset, std::vector<glm::vec3>& out) {
    if (bake.frameCount == 0 || bake.vertexCount == 0 ||
        bake.positions.size() != static_cast<size_t>(bake.frameCount) * bake.vertexCount) {
        return false;
    }
    const float local = std::clamp(frame - bake.frameStart, 0.0f, static_cast<float>(bake.frameCount - 1));
    const uint32_t f0 = static_cast<uint32_t>(std::floor(local));
    const uint32_t f1 = std::min(f0 + 1, bake.frameCount - 1);
    const float t = local - static_cast<float>(f0);
    const glm::vec3* p0 = bake.positions.data() + static_cast<size_t>(f0) * bake.vertexCount;
    const glm::vec3* p1 = bake.positions.data() + static_cast<size_t>(f1) * bake.vertexCount;
    out.resize(bake.vertexCount);
    for (uint32_t i = 0; i < bake.vertexCount; ++i) out[i] = p0[i] + (p1[i] - p0[i]) * t + offset;
    return true;
}

glm::vec3 ClosestOnSegment(const glm::vec3& p, const glm::vec3& a, const glm::vec3& b) {
    const glm::vec3 ab = b - a;
    const float l2 = glm::dot(ab, ab);
    if (l2 < 1e-12f) return a;
    const float t = std::clamp(glm::dot(p - a, ab) / l2, 0.0f, 1.0f);
    return a + ab * t;
}

glm::vec3 ClosestOnTriangle(const glm::vec3& p, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
    // Ericson, Real-Time Collision Detection 5.1.5
    const glm::vec3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) return a;
    const glm::vec3 bp = p - b;
    const float d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) return a + ab * (d1 / (d1 - d3));
    const glm::vec3 cp = p - c;
    const float d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) return a + ac * (d2 / (d2 - d6));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const float denom = 1.0f / (va + vb + vc);
    return a + ab * (vb * denom) + ac * (vc * denom);
}

// Pushes p out of the collider (interpolated at s in [0,1] of the frame). Returns the collider motion
// at the contact (for friction) through outMove, true on contact.
bool PushOut(const Collider& c, float s, float sPrev, glm::vec3& p, float th, glm::vec3& outNormal, glm::vec3& outMove) {
    const float r = c.radius + th + c.skin;
    switch (c.kind) {
    case ColKind::Sphere: {
        const glm::vec3 ctr = glm::mix(c.a0, c.a1, s);
        const glm::vec3 d = p - ctr;
        const float l2 = glm::dot(d, d);
        if (l2 >= r * r) return false;
        const float l = std::sqrt(l2);
        outNormal = l > 1e-6f ? d / l : glm::vec3(0, 0, 1);
        p = ctr + outNormal * r;
        outMove = ctr - glm::mix(c.a0, c.a1, sPrev);
        return true;
    }
    case ColKind::Capsule: {
        const glm::vec3 a = glm::mix(c.a0, c.a1, s), b = glm::mix(c.b0, c.b1, s);
        const glm::vec3 q = ClosestOnSegment(p, a, b);
        const glm::vec3 d = p - q;
        const float l2 = glm::dot(d, d);
        if (l2 >= r * r) return false;
        const float l = std::sqrt(l2);
        if (l > 1e-6f) {
            outNormal = d / l;
        } else {
            const glm::vec3 ax = b - a;
            outNormal = glm::length(ax) > 1e-6f ? glm::normalize(glm::cross(ax, glm::vec3(0.3f, 0.2f, 0.9f))) : glm::vec3(0, 0, 1);
        }
        p = q + outNormal * r;
        outMove = (glm::mix(c.a0, c.a1, s) - glm::mix(c.a0, c.a1, sPrev) + glm::mix(c.b0, c.b1, s) - glm::mix(c.b0, c.b1, sPrev)) * 0.5f;
        return true;
    }
    case ColKind::Box: {
        const glm::vec3 ctr = glm::mix(c.a0, c.a1, s);
        const glm::quat inv = glm::conjugate(c.rot);
        const glm::vec3 lp = inv * (p - ctr);
        const glm::vec3 h = c.half + glm::vec3(th + c.skin);
        if (std::abs(lp.x) >= h.x || std::abs(lp.y) >= h.y || std::abs(lp.z) >= h.z) return false;
        const glm::vec3 pen = h - glm::abs(lp);
        int axis = 0;
        if (pen.y < pen[axis]) axis = 1;
        if (pen.z < pen[axis]) axis = 2;
        glm::vec3 nl(0.0f);
        nl[axis] = lp[axis] >= 0.0f ? 1.0f : -1.0f;
        glm::vec3 np = lp;
        np[axis] = h[axis] * nl[axis];
        p = ctr + c.rot * np;
        outNormal = c.rot * nl;
        outMove = ctr - glm::mix(c.a0, c.a1, sPrev);
        return true;
    }
    }
    return false;
}

void ApplyFriction(glm::vec3& p, const glm::vec3& pStart, const glm::vec3& n, const glm::vec3& colliderMove, float mu) {
    // Relative tangential motion of the particle against the collider surface is reduced by mu.
    const glm::vec3 rel = (p - pStart) - colliderMove;
    const glm::vec3 tang = rel - n * glm::dot(rel, n);
    p -= tang * std::clamp(mu, 0.0f, 1.0f);
}

bool SweptSphereHitsBox(const glm::vec3& c0, const glm::vec3& c1, float r, const glm::vec3& mn, const glm::vec3& mx) {
    // Sampled: cheap and good enough for wake decisions
    for (int i = 0; i <= 4; ++i) {
        const glm::vec3 c = glm::mix(c0, c1, static_cast<float>(i) / 4.0f);
        const glm::vec3 q = glm::clamp(c, mn, mx);
        if (glm::dot(c - q, c - q) <= r * r) return true;
    }
    return false;
}

// Small persistent worker pool: cloths are independent, so they are stepped in parallel.
class WorkerPool {
public:
    WorkerPool() {
        const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
        const unsigned n = std::clamp(hw > 2 ? hw - 2 : 1u, 1u, 6u);
        for (unsigned i = 0; i < n; ++i) workers_.emplace_back([this] { Loop(); });
    }
    ~WorkerPool() {
        {
            std::lock_guard<std::mutex> lk(m_);
            quit_ = true;
        }
        cv_.notify_all();
        for (auto& t : workers_) t.join();
    }
    // Runs fn(i) for i in [0, count) on the workers and the calling thread; returns when all are done.
    void For(size_t count, const std::function<void(size_t)>& fn) {
        if (count == 0) return;
        if (count == 1 || workers_.empty()) {
            for (size_t i = 0; i < count; ++i) fn(i);
            return;
        }
        {
            std::lock_guard<std::mutex> lk(m_);
            fn_ = &fn;
            count_ = count;
            next_.store(0);
            pending_ = count;
            ++generation_;
        }
        cv_.notify_all();
        Work();
        std::unique_lock<std::mutex> lk(m_);
        done_.wait(lk, [this] { return pending_ == 0; });
        fn_ = nullptr;
    }

private:
    void Work() {
        for (;;) {
            const size_t i = next_.fetch_add(1);
            if (i >= count_) break;
            (*fn_)(i);
            std::lock_guard<std::mutex> lk(m_);
            if (--pending_ == 0) done_.notify_all();
        }
    }
    void Loop() {
        uint64_t seen = 0;
        for (;;) {
            {
                std::unique_lock<std::mutex> lk(m_);
                cv_.wait(lk, [&] { return quit_ || generation_ != seen; });
                if (quit_) return;
                seen = generation_;
                if (!fn_) continue;
            }
            Work();
        }
    }
    std::vector<std::thread> workers_;
    std::mutex m_;
    std::condition_variable cv_, done_;
    const std::function<void(size_t)>* fn_ = nullptr;
    size_t count_ = 0;
    std::atomic<size_t> next_{0};
    size_t pending_ = 0;
    uint64_t generation_ = 0;
    bool quit_ = false;
};

} // namespace

struct ZegoLiveWorld::Impl {
    WorkerPool pool;
    bool built = false;
    uint64_t buildKey = 0;
    std::vector<Cloth> cloths;
    std::unordered_map<uint32_t, size_t> clothById;
    std::unordered_map<uint32_t, ZegoBodyProxy> proxies; // Per character asset
    struct PrevPose {
        glm::vec3 p{0.0f};
        glm::quat r{1, 0, 0, 0};
        std::vector<glm::vec3> capA, capB;
        bool valid = false;
    };
    std::unordered_map<uint32_t, PrevPose> prev;
    std::vector<Collider> colliders;
    std::vector<Interactor> interactors;
    float lastFrame = 0.0f;
    bool hasLastFrame = false;
    float time = 0.0f;
    glm::vec3 wind{0.0f};
    float rhoAir = 1.2f;
    float gravityZ = -9.81f;
    int substeps = 2, iterations = 5;

    static uint64_t ComputeKey(const Scene& scene) {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
        for (const auto& o : scene.objects) {
            if (!o.zego.enabled || !o.zego.liveInteraction) continue;
            mix(o.id);
            mix(o.meshAssetId);
            mix(reinterpret_cast<uintptr_t>(o.zego.bake.get()));
            mix(static_cast<uint64_t>(o.zego.pinMode));
        }
        return h;
    }

    void Build(Scene& scene);
    void GatherFrame(Scene& scene, float dt);
    void SimulateCloth(Cloth& c, const Scene& scene, float dt, float frameA, float frameB, int subs, int iters);
    void ResetToTarget(Cloth& c, const SceneObject& obj, float frame);
    void WriteRender(Cloth& c, SceneObject& obj) const;
    void BuildStaticGrid(const Scene& scene, Cloth& c);
};

namespace {

void ComputeBounds(const std::vector<glm::vec3>& pts, glm::vec3& mn, glm::vec3& mx) {
    mn = glm::vec3(1e30f);
    mx = glm::vec3(-1e30f);
    for (const auto& p : pts) {
        mn = glm::min(mn, p);
        mx = glm::max(mx, p);
    }
}

} // namespace

void ZegoLiveWorld::Impl::BuildStaticGrid(const Scene& scene, Cloth& c) {
    // Static meshes (tables, terrain, walls) near the cloth as triangles in a hash grid.
    glm::vec3 mn = c.boundsMin, mx = c.boundsMax;
    if (c.bake) {
        mn = glm::min(mn, c.bakeMin + scene.objects[c.objectIndex].position - c.bake->origin);
        mx = glm::max(mx, c.bakeMax + scene.objects[c.objectIndex].position - c.bake->origin);
    }
    const float margin = std::max(1.0f, glm::length(mx - mn) * 0.5f);
    mn -= glm::vec3(margin);
    mx += glm::vec3(margin);
    auto grid = std::make_shared<TriGrid>();
    for (const auto& o : scene.objects) {
        if (o.shape != ShapeType::Mesh || o.zego.enabled || MayAnimate(o)) continue;
        if (o.physicsEnabled && o.motion == MotionType::Dynamic) continue;
        if (o.pegoType == PegoPhysicsType::WaterVolume) continue;
        const MeshAsset* asset = scene.FindMeshAsset(o.meshAssetId);
        if (!asset) continue;
        for (size_t i = 0; i + 2 < asset->vertices.size() && grid->tris.size() < 40000; i += 3) {
            Tri t;
            t.p0 = XformPoint(o, asset->vertices[i].position);
            t.p1 = XformPoint(o, asset->vertices[i + 1].position);
            t.p2 = XformPoint(o, asset->vertices[i + 2].position);
            const glm::vec3 tmn = glm::min(glm::min(t.p0, t.p1), t.p2), tmx = glm::max(glm::max(t.p0, t.p1), t.p2);
            if (tmx.x < mn.x || tmn.x > mx.x || tmx.y < mn.y || tmn.y > mx.y || tmx.z < mn.z || tmn.z > mx.z) continue;
            const glm::vec3 n = glm::cross(t.p1 - t.p0, t.p2 - t.p0);
            const float l = glm::length(n);
            if (l < 1e-10f) continue;
            t.n = n / l;
            grid->tris.push_back(t);
        }
    }
    if (scene.terrainWorld) {
        std::vector<glm::vec3> g;
        scene.terrainWorld->CollectTriangles(glm::vec2(mn), glm::vec2(mx), g);
        for (size_t i = 0; i + 2 < g.size() && grid->tris.size() < 40000; i += 3) {
            if (std::max({g[i].z, g[i + 1].z, g[i + 2].z}) < mn.z || std::min({g[i].z, g[i + 1].z, g[i + 2].z}) > mx.z) continue;
            Tri t;
            t.p0 = g[i];
            t.p1 = g[i + 1];
            t.p2 = g[i + 2];
            t.n = glm::normalize(glm::cross(t.p1 - t.p0, t.p2 - t.p0));
            grid->tris.push_back(t);
        }
    }
    if (grid->tris.empty()) return;
    for (uint32_t t = 0; t < grid->tris.size(); ++t) grid->Insert(t, c.thickness + 0.02f);
    c.grid = std::move(grid);
}

void ZegoLiveWorld::Impl::ResetToTarget(Cloth& c, const SceneObject& obj, float frame) {
    if (!c.bake) return;
    if (!SampleBake(*c.bake, frame, obj.position - c.bake->origin, c.tB)) return;
    c.tA = c.tB;
    c.tCur = c.tB;
    c.x = c.tB;
    std::fill(c.v.begin(), c.v.end(), glm::vec3(0.0f));
}

void ZegoLiveWorld::Impl::Build(Scene& scene) {
    cloths.clear();
    clothById.clear();
    prev.clear();
    hasLastFrame = false;
    time = 0.0f;
    const auto& zg = scene.zegoGlobal;
    QualityParams(zg.liveQuality, substeps, iterations);
    gravityZ = scene.pegoGlobal.gravityZ;
    const float windRad = glm::radians(zg.windAngleDeg);
    wind = glm::vec3(std::cos(windRad), std::sin(windRad), 0.0f) * std::max(zg.windSpeed, 0.0f);
    rhoAir = std::max(zg.airDensity, 0.0f) * 240.0f; // ZOZO air-density 0.005 ~ real air (1.2 kg/m^3)

    for (size_t oi = 0; oi < scene.objects.size(); ++oi) {
        SceneObject& obj = scene.objects[oi];
        if (!obj.zego.enabled || !obj.zego.liveInteraction) continue;
        if (!IsZegoClothEligible(scene, obj)) continue;
        const MeshAsset* asset = scene.FindMeshAsset(obj.meshAssetId);
        ZegoWeldedMesh welded;
        if (!asset || !BuildZegoWeldedMesh(*asset, welded)) continue;
        const size_t n = welded.positions.size();
        if (n < 3 || n > 60000) continue; // Very dense cloths stay bake-only
        Cloth c;
        c.objectId = obj.id;
        c.objectIndex = oi;
        c.restLocal = welded.positions;
        c.faces = welded.faces;
        c.weldIndex = welded.weldIndex;
        // Rest geometry in world (initial transform)
        std::vector<glm::vec3> rest(n);
        for (size_t i = 0; i < n; ++i) rest[i] = XformPoint(obj, welded.positions[i]);
        c.x = rest;
        c.v.assign(n, glm::vec3(0.0f));
        c.invMass.assign(n, 1.0f);
        c.pinned = ComputeZegoPinnedVertices(rest, obj.zego.pinMode);
        if (c.pinned.size() >= n) c.pinned.clear();
        for (uint32_t p : c.pinned) c.invMass[p] = 0.0f;

        // Baked cloth: the bake is the target (must match the welded mesh)
        if (obj.zego.bake && obj.zego.bake->vertexCount == n && obj.zego.bake->weldIndex == welded.weldIndex &&
            obj.zego.bake->positions.size() == static_cast<size_t>(obj.zego.bake->frameCount) * n) {
            c.bake = obj.zego.bake;
            ComputeBounds(c.bake->positions, c.bakeMin, c.bakeMax);
        }

        const ZegoClothData& z = obj.zego;
        c.kStretch = StretchStiffness(z.stiffness);
        c.kBend = BendStiffness(z.bendStiffness);
        const bool rubber = z.strainLimit <= 1e-4f;
        if (c.bake) {
            c.stretchLo = 0.85f;
            c.stretchHi = rubber ? 1.5f : 1.0f + std::max(z.strainLimit, 0.02f) + 0.02f;
        } else {
            c.stretchLo = rubber ? 1.0f : 0.96f;
            c.stretchHi = rubber ? 1.0f : 1.0f + z.strainLimit * 0.25f;
        }
        c.thickness = std::clamp(z.thicknessMm * 0.0005f + 0.008f, 0.008f, 0.03f);
        c.friction = std::clamp(z.friction, 0.0f, 1.0f);
        c.density = std::max(z.densityKgM2, 0.01f);
        c.follow = std::clamp(z.liveFollow, 0.05f, 1.0f);

        // Constraints: edges (stretch) and opposite vertices of adjacent triangles (bend)
        std::unordered_map<uint64_t, std::pair<uint32_t, uint32_t>> edgeOpp; // edge -> (opposite vertex, count)
        float area = 0.0f;
        auto edgeKey = [](uint32_t a, uint32_t b) {
            return (static_cast<uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
        };
        for (const auto& f : c.faces) {
            area += 0.5f * glm::length(glm::cross(rest[f.y] - rest[f.x], rest[f.z] - rest[f.x]));
            const uint32_t v3[3] = {f.x, f.y, f.z};
            for (int e = 0; e < 3; ++e) {
                const uint32_t a = v3[e], b = v3[(e + 1) % 3], opp = v3[(e + 2) % 3];
                auto [it, inserted] = edgeOpp.try_emplace(edgeKey(a, b), opp, 1u);
                if (inserted) {
                    c.stretch.push_back({a, b, glm::length(rest[a] - rest[b])});
                } else if (it->second.second == 1u) {
                    const uint32_t o2 = it->second.first;
                    if (o2 != opp) c.bend.push_back({o2, opp, glm::length(rest[o2] - rest[opp])});
                    it->second.second = 2u;
                }
            }
        }
        c.particleMass = std::max(c.density * area / static_cast<float>(n), 1e-5f);
        // Graph coloring is not needed: Gauss-Seidel in a shuffled-but-fixed order converges well enough.
        // Long range attachments: no particle drifts farther from its nearest pin than in the rest shape.
        if (!c.pinned.empty()) {
            const float slack = 1.0f + std::max(z.strainLimit, 0.01f) + (c.bake ? 0.03f : 0.0f);
            for (uint32_t i = 0; i < n; ++i) {
                if (c.invMass[i] == 0.0f) continue;
                float best = 1e30f;
                uint32_t bestP = c.pinned.front();
                for (uint32_t p : c.pinned) {
                    const float d = glm::length(rest[i] - rest[p]);
                    if (d < best) {
                        best = d;
                        bestP = p;
                    }
                }
                c.lra.push_back({i, bestP, best * (rubber ? 1.6f : slack)});
            }
        }
        ComputeBounds(c.x, c.boundsMin, c.boundsMax);
        BuildStaticGrid(scene, c);

        // Invisible floor (same rule as the bake)
        if (zg.invisibleFloor) {
            c.hasFloor = true;
            if (!zg.floorAuto) {
                c.floorZ = zg.floorZ;
            } else {
                float lowest = 1e30f;
                if (c.grid) for (const auto& t : c.grid->tris) lowest = std::min({lowest, t.p0.z, t.p1.z, t.p2.z});
                for (const auto& o : scene.objects) {
                    if (o.zego.enabled || !IsPrimitiveCollider(o.shape) || o.shape == ShapeType::Mesh) continue;
                    const glm::vec3 h = glm::abs(o.halfExtents * o.scale);
                    if (std::abs(o.position.x - c.boundsMin.x) > 30.0f || std::abs(o.position.y - c.boundsMin.y) > 30.0f) continue;
                    lowest = std::min(lowest, o.position.z - std::max({h.x, h.y, h.z}));
                }
                c.floorZ = lowest < 1e29f ? lowest : (c.boundsMin.z > 0.05f ? 0.0f : c.boundsMin.z - 1.0f);
            }
            if (c.floorZ > c.boundsMin.z - 0.002f) c.floorZ = c.boundsMin.z - 0.01f;
            if (c.bake) c.floorZ = std::min(c.floorZ, c.bakeMin.z + obj.position.z - c.bake->origin.z - 0.01f);
        }

        if (c.bake) {
            ResetToTarget(c, obj, scene.timeline.currentFrame);
            ComputeBounds(c.x, c.boundsMin, c.boundsMax);
        }
        clothById[obj.id] = cloths.size();
        cloths.push_back(std::move(c));
    }

    // Pre-settle unbaked cloths with the static scene: they start hanging / draped instead of flat.
    if (zg.livePresettle) {
        GatherFrame(scene, 1.0f / 60.0f);
        std::vector<size_t> todo;
        for (size_t i = 0; i < cloths.size(); ++i) {
            if (!cloths[i].bake) todo.push_back(i);
        }
        // Gravity only (the breeze is added live), coarse 30 Hz steps, stop as soon as the cloth is still.
        const glm::vec3 savedWind = wind;
        wind = glm::vec3(0.0f);
        pool.For(todo.size(), [&](size_t k) {
            Cloth& c = cloths[todo[k]];
            float quiet = 0.0f;
            for (int step = 0; step < 60; ++step) { // Up to 2 s (draping); hanging cloth stops much earlier
                SimulateCloth(c, scene, 1.0f / 30.0f, 0.0f, 0.0f, 2, 4);
                quiet = c.lastMotion < 0.06f ? quiet + 1.0f / 30.0f : 0.0f;
                if (quiet > 0.1f) break;
            }
            std::fill(c.v.begin(), c.v.end(), glm::vec3(0.0f));
        });
        wind = savedWind;
        for (size_t i : todo) WriteRender(cloths[i], scene.objects[cloths[i].objectIndex]);
        prev.clear();
    }
    buildKey = ComputeKey(scene);
    built = true;
}

void ZegoLiveWorld::Impl::GatherFrame(Scene& scene, float dt) {
    colliders.clear();
    interactors.clear();
    const bool sceneCols = scene.zegoGlobal.sceneColliders;
    const float invDt = dt > 1e-5f ? 1.0f / dt : 0.0f;
    std::unordered_set<uint32_t> seen;
    for (const auto& o : scene.objects) {
        if (o.zego.enabled) continue;
        const bool isChar = (o.shape == ShapeType::Character || o.shape == ShapeType::Npc);
        if (!isChar && !IsPrimitiveCollider(o.shape)) continue;
        if (o.pegoType == PegoPhysicsType::WaterVolume) continue;
        const bool dynamic = o.physicsEnabled && o.motion == MotionType::Dynamic;
        const bool animated = MayAnimate(o);
        if (!isChar && !dynamic && !sceneCols) continue;
        seen.insert(o.id);
        PrevPose& pp = prev[o.id];
        const glm::quat rot = glm::normalize(o.rotation);
        const glm::vec3 p0 = pp.valid ? pp.p : o.position;
        const glm::vec3 vel = (o.position - p0) * invDt;
        const bool moving = isChar || (dynamic && glm::length(vel) > 0.05f) || (animated && glm::length(o.position - p0) > 1e-5f) ||
                            (animated && std::abs(glm::dot(rot, pp.r)) < 0.99999f);
        const glm::vec3 absScale = glm::max(glm::abs(o.scale), glm::vec3(1e-3f));
        const float mu = std::clamp(o.material.friction, 0.0f, 1.0f);

        if (isChar) {
            // Body capsules following the animated skin (fallback: one capsule from the feet origin)
            const uint32_t assetId = (o.shape == ShapeType::Npc && o.npc.characterAssetId != 0) ? o.npc.characterAssetId
                                                                                                : o.characterAssetId;
            const CharacterAsset* ca = scene.FindCharacterAsset(assetId);
            bool usedProxy = false;
            if (ca && !o.skinnedCharacterVertices.empty() && o.skinnedCharacterVertices.size() == ca->bindVertices.size()) {
                auto it = proxies.find(assetId);
                if (it == proxies.end()) {
                    std::vector<glm::vec3> restP(ca->bindVertices.size());
                    std::vector<int> bone(ca->bindVertices.size());
                    for (size_t i = 0; i < ca->bindVertices.size(); ++i) {
                        const auto& bv = ca->bindVertices[i];
                        restP[i] = bv.position;
                        int best = 0;
                        for (int k = 1; k < 4; ++k) {
                            if (bv.boneWeights[k] > bv.boneWeights[best]) best = k;
                        }
                        bone[i] = bv.boneIds[best];
                    }
                    it = proxies.emplace(assetId, BuildZegoBodyProxy(restP, bone)).first;
                }
                const ZegoBodyProxy& proxy = it->second;
                if (!proxy.capsules.empty()) {
                    usedProxy = true;
                    // Only the sampled vertices are transformed
                    auto worldMean = [&](const std::vector<uint32_t>& idx) {
                        glm::vec3 m(0.0f);
                        for (uint32_t i : idx) m += o.skinnedCharacterVertices[i].position;
                        m /= static_cast<float>(std::max<size_t>(idx.size(), 1));
                        return XformPoint(o, m);
                    };
                    const bool havePrev = pp.valid && pp.capA.size() == proxy.capsules.size();
                    std::vector<glm::vec3> nowA(proxy.capsules.size()), nowB(proxy.capsules.size());
                    const float s = std::max({absScale.x, absScale.y, absScale.z});
                    for (size_t k = 0; k < proxy.capsules.size(); ++k) {
                        const ZegoBodyCapsule& cap = proxy.capsules[k];
                        const glm::vec3 a = worldMean(cap.lowSamples), b = worldMean(cap.highSamples);
                        const glm::vec3 ab = b - a;
                        nowA[k] = a - ab * cap.extendA;
                        nowB[k] = b + ab * cap.extendB;
                        Collider col;
                        col.kind = ColKind::Capsule;
                        col.a1 = nowA[k];
                        col.b1 = nowB[k];
                        col.a0 = havePrev ? pp.capA[k] : nowA[k];
                        col.b0 = havePrev ? pp.capB[k] : nowB[k];
                        col.radius = cap.radius * s;
                        col.friction = 0.6f;
                        col.skin = 0.012f;
                        colliders.push_back(col);
                    }
                    pp.capA = std::move(nowA);
                    pp.capB = std::move(nowB);
                }
            }
            if (!usedProxy) {
                const float r = std::clamp(std::max(o.halfExtents.x, o.halfExtents.y) * absScale.x, 0.22f, 0.45f);
                Collider col;
                col.kind = ColKind::Capsule;
                col.a1 = o.position + glm::vec3(0, 0, r);
                col.b1 = o.position + glm::vec3(0, 0, 1.75f * absScale.z - r);
                col.a0 = p0 + glm::vec3(0, 0, r);
                col.b0 = p0 + glm::vec3(0, 0, 1.75f * absScale.z - r);
                col.radius = r;
                col.friction = 0.6f;
                col.skin = 0.01f;
                colliders.push_back(col);
            }
            interactors.push_back({o.position + glm::vec3(0, 0, 0.9f * absScale.z), vel, 1.1f * absScale.z});
        } else {
            Collider col;
            col.friction = mu;
            bool valid = true;
            const glm::vec3 h = glm::abs(o.halfExtents) * absScale;
            switch (o.shape) {
            case ShapeType::Sphere:
                col.kind = ColKind::Sphere;
                col.radius = std::abs(o.halfExtents.x) * std::max({absScale.x, absScale.y, absScale.z});
                col.a0 = p0;
                col.a1 = o.position;
                break;
            case ShapeType::Capsule:
            case ShapeType::Cylinder: {
                const float r = std::abs(o.halfExtents.x) * std::max(absScale.x, absScale.y);
                const float hh = std::abs(o.halfExtents.z) * absScale.z;
                const float seg = (o.shape == ShapeType::Capsule) ? hh : std::max(hh - r, 0.0f);
                if (o.shape == ShapeType::Cylinder && r > hh * 0.8f) {
                    col.kind = ColKind::Box; // Wide, short disk: a box fits better than a capsule
                    col.half = glm::vec3(r * 0.9f, r * 0.9f, hh);
                    col.rot = rot;
                    col.a0 = p0;
                    col.a1 = o.position;
                } else {
                    col.kind = ColKind::Capsule;
                    col.radius = r;
                    const glm::vec3 ax = rot * glm::vec3(0, 0, seg);
                    const glm::vec3 ax0 = (pp.valid ? glm::normalize(pp.r) : rot) * glm::vec3(0, 0, seg);
                    col.a1 = o.position - ax;
                    col.b1 = o.position + ax;
                    col.a0 = p0 - ax0;
                    col.b0 = p0 + ax0;
                }
                break;
            }
            case ShapeType::Box:
                col.kind = ColKind::Box;
                col.half = h;
                col.rot = rot;
                col.a0 = p0;
                col.a1 = o.position;
                break;
            case ShapeType::Mesh: {
                // Static meshes are in the triangle grid; moving meshes collide as their bounding box.
                const MeshAsset* a = scene.FindMeshAsset(o.meshAssetId);
                if ((!dynamic && !animated) || !a) {
                    valid = false;
                    break;
                }
                col.kind = ColKind::Box;
                col.half = (a->boundsMax - a->boundsMin) * 0.5f * absScale;
                col.rot = rot;
                const glm::vec3 off = rot * ((a->boundsMax + a->boundsMin) * 0.5f * o.scale);
                col.a0 = p0 + off;
                col.a1 = o.position + off;
                break;
            }
            default:
                valid = false;
                break;
            }
            if (valid) colliders.push_back(col);
            if (moving) {
                const float r = std::max({h.x, h.y, h.z}) + 0.1f;
                interactors.push_back({o.position, vel, r});
            }
        }
        pp.p = o.position;
        pp.r = rot;
        pp.valid = true;
    }
    for (auto it = prev.begin(); it != prev.end();) {
        it = seen.count(it->first) ? std::next(it) : prev.erase(it);
    }
    // Swept bounds of every collider
    for (auto& c : colliders) {
        glm::vec3 ext(c.radius + c.skin);
        if (c.kind == ColKind::Box) ext = glm::vec3(glm::length(c.half) + c.skin);
        c.bmin = glm::min(glm::min(c.a0, c.a1), (c.kind == ColKind::Capsule) ? glm::min(c.b0, c.b1) : c.a1) - ext;
        c.bmax = glm::max(glm::max(c.a0, c.a1), (c.kind == ColKind::Capsule) ? glm::max(c.b0, c.b1) : c.a1) + ext;
    }
}

void ZegoLiveWorld::Impl::SimulateCloth(Cloth& c, const Scene& scene, float dt, float frameA, float frameB, int subs,
                                       int iters) {
    (void)frameA;
    (void)frameB;
    const size_t n = c.x.size();
    if (n == 0) return;
    const SceneObject& obj = scene.objects[c.objectIndex];
    subs = std::max(1, static_cast<int>(std::lround(static_cast<float>(subs) * std::clamp(dt * 60.0f, 0.5f, 2.0f))));
    iters = std::max(2, static_cast<int>(std::lround(static_cast<float>(iters) * c.lodScale)));
    const float h = dt / static_cast<float>(subs);
    const float kS = IterStiffness(c.kStretch, iters);
    const float kB = IterStiffness(c.kBend, iters);
    // Velocity damping: fabric internal friction + still-air drag (lighter cloth settles faster)
    const float airDamp = std::clamp(0.006f * rhoAir / c.density, 0.0f, 0.04f);
    const float damp = std::pow(0.975f - airDamp, h * 60.0f);
    const bool baked = static_cast<bool>(c.bake) && c.tA.size() == n && c.tB.size() == n;
    const float followRate = 1.0f - std::pow(1.0f - (0.02f + 0.16f * c.follow), h * 60.0f);
    // Deviation velocity damping: a bit under the critical value (one soft rebound, then still)
    const float critD = std::max(0.0f, (1.0f + followRate) - 2.0f * std::sqrt(followRate));
    const float devDamp = critD + 0.35f * (1.0f - critD);
    const glm::vec3 g(0.0f, 0.0f, gravityZ);

    // Colliders near this cloth
    glm::vec3 mn = c.boundsMin - glm::vec3(0.5f), mx = c.boundsMax + glm::vec3(0.5f);
    c.colliderIdx.clear();
    for (uint32_t i = 0; i < colliders.size(); ++i) {
        const Collider& col = colliders[i];
        if (col.bmax.x < mn.x || col.bmin.x > mx.x || col.bmax.y < mn.y || col.bmin.y > mx.y || col.bmax.z < mn.z ||
            col.bmin.z > mx.z) {
            continue;
        }
        c.colliderIdx.push_back(i);
    }

    std::vector<glm::vec3> xStart(n), force;
    float motion = 0.0f;
    for (int s = 0; s < subs; ++s) {
        const float s0 = static_cast<float>(s) / static_cast<float>(subs);
        const float s1 = static_cast<float>(s + 1) / static_cast<float>(subs);
        // Aerodynamics (unbaked only; a baked cloth already carries the wind of its bake)
        if (!baked) {
            force.assign(n, glm::vec3(0.0f));
            const float t = time + s0 * dt;
            for (const auto& f : c.faces) {
                const glm::vec3 e1 = c.x[f.y] - c.x[f.x], e2 = c.x[f.z] - c.x[f.x];
                const glm::vec3 nn = glm::cross(e1, e2);
                const float a2 = glm::length(nn);
                if (a2 < 1e-12f) continue;
                const glm::vec3 nrm = nn / a2;
                const glm::vec3 ctr = (c.x[f.x] + c.x[f.y] + c.x[f.z]) / 3.0f;
                const float gust = 1.0f + 0.30f * std::sin(1.7f * t + 0.9f * (ctr.x + ctr.y)) +
                                   0.15f * std::sin(4.3f * t + 2.1f * ctr.z + 0.7f * ctr.x);
                const glm::vec3 vAvg = (c.v[f.x] + c.v[f.y] + c.v[f.z]) / 3.0f;
                const glm::vec3 rel = wind * gust - vAvg;
                const float vn = glm::dot(rel, nrm);
                const glm::vec3 vt = rel - nrm * vn;
                const float area = 0.5f * a2;
                // 0.35: woven fabric is porous, part of the air goes through it
                const glm::vec3 F = (nrm * (vn * std::abs(vn)) + vt * (0.06f * glm::length(vt))) * (0.35f * 0.5f * rhoAir * area);
                const glm::vec3 Fp = F / 3.0f;
                force[f.x] += Fp;
                force[f.y] += Fp;
                force[f.z] += Fp;
            }
        }
        // Targets of this substep
        if (baked) {
            c.tCur.resize(n);
            for (size_t i = 0; i < n; ++i) c.tCur[i] = glm::mix(c.tA[i], c.tB[i], s1);
        }
        // Predict
        for (size_t i = 0; i < n; ++i) {
            xStart[i] = c.x[i];
            if (c.invMass[i] == 0.0f) {
                c.x[i] = baked ? c.tCur[i] : XformPoint(obj, c.restLocal[i]);
                continue;
            }
            if (baked) {
                // Deviation from the bake: decays towards 0 (follow), keeps its own velocity
                const glm::vec3 tPrevSub = glm::mix(c.tA[i], c.tB[i], s0);
                const glm::vec3 d = c.x[i] - tPrevSub;
                c.x[i] = c.tCur[i] + d * (1.0f - followRate) + c.v[i] * h;
            } else {
                glm::vec3 acc = g + force[i] / c.particleMass;
                const float al = glm::length(acc);
                if (al > 250.0f) acc *= 250.0f / al;
                c.v[i] *= damp;
                c.x[i] += c.v[i] * h + acc * (h * h);
            }
        }
        if (baked && kB > 0.0f) {
            c.bendDyn.resize(c.bend.size());
            for (size_t k = 0; k < c.bend.size(); ++k) c.bendDyn[k] = glm::length(c.tCur[c.bend[k].a] - c.tCur[c.bend[k].b]);
        }
        // Collision pass (also run once in the middle of the constraint iterations)
        auto collide = [&](bool withFriction) {
            const float th = c.thickness;
            for (size_t i = 0; i < n; ++i) {
                if (c.invMass[i] == 0.0f) continue;
                glm::vec3& p = c.x[i];
                for (uint32_t ci : c.colliderIdx) {
                    const Collider& col = colliders[ci];
                    if (p.x < col.bmin.x - th || p.x > col.bmax.x + th || p.y < col.bmin.y - th || p.y > col.bmax.y + th ||
                        p.z < col.bmin.z - th || p.z > col.bmax.z + th) {
                        continue;
                    }
                    glm::vec3 nrm, mv;
                    if (PushOut(col, s1, s0, p, th, nrm, mv) && withFriction) {
                        ApplyFriction(p, xStart[i], nrm, mv, std::sqrt(c.friction * col.friction));
                    }
                }
                if (c.grid) {
                    if (const auto* list = c.grid->Query(p)) {
                        for (uint32_t ti : *list) {
                            const Tri& t = c.grid->tris[ti];
                            const glm::vec3 q = ClosestOnTriangle(p, t.p0, t.p1, t.p2);
                            const glm::vec3 d = p - q;
                            const float dist2 = glm::dot(d, d);
                            const float sidePrev = glm::dot(xStart[i] - t.p0, t.n);
                            const float sideNow = glm::dot(p - t.p0, t.n);
                            const bool crossed = (sidePrev >= 0.0f) != (sideNow >= 0.0f) && dist2 < 1e-4f;
                            if (dist2 >= th * th && !crossed) continue;
                            const float side = sidePrev >= 0.0f ? 1.0f : -1.0f;
                            p = q + t.n * (side * th);
                            if (withFriction) ApplyFriction(p, xStart[i], t.n * side, glm::vec3(0.0f), c.friction);
                        }
                    }
                }
                if (c.hasFloor && p.z < c.floorZ + th) {
                    p.z = c.floorZ + th;
                    if (withFriction) ApplyFriction(p, xStart[i], glm::vec3(0, 0, 1), glm::vec3(0.0f), c.friction);
                }
            }
        };
        // Solve
        for (int it = 0; it < iters; ++it) {
            for (const DistC& dc : c.stretch) {
                const float wa = c.invMass[dc.a], wb = c.invMass[dc.b];
                const float w = wa + wb;
                if (w <= 0.0f) continue;
                glm::vec3 d = c.x[dc.b] - c.x[dc.a];
                const float len = glm::length(d);
                if (len < 1e-9f) continue;
                const float lo = dc.rest * c.stretchLo, hi = dc.rest * c.stretchHi;
                float target;
                if (len > hi) target = hi;
                else if (len < lo) target = lo;
                else continue;
                const glm::vec3 corr = d * ((len - target) / (len * w) * kS);
                c.x[dc.a] += corr * wa;
                c.x[dc.b] -= corr * wb;
            }
            if (kB > 0.0f) {
                for (size_t k = 0; k < c.bend.size(); ++k) {
                    const DistC& dc = c.bend[k];
                    const float wa = c.invMass[dc.a], wb = c.invMass[dc.b];
                    const float w = wa + wb;
                    if (w <= 0.0f) continue;
                    glm::vec3 d = c.x[dc.b] - c.x[dc.a];
                    const float len = glm::length(d);
                    if (len < 1e-9f) continue;
                    const float rest = baked ? c.bendDyn[k] : dc.rest;
                    const glm::vec3 corr = d * ((len - rest) / (len * w) * kB);
                    c.x[dc.a] += corr * wa;
                    c.x[dc.b] -= corr * wb;
                }
            }
            if (it == iters / 2) collide(false);
        }
        // Long range attachments (cheap anti-stretch for pinned cloth)
        for (const LraC& l : c.lra) {
            const glm::vec3 d = c.x[l.p] - c.x[l.anchor];
            const float len = glm::length(d);
            if (len > l.maxDist) c.x[l.p] = c.x[l.anchor] + d * (l.maxDist / len);
        }
        collide(true);
        // Velocities
        const float invH = 1.0f / h;
        float maxMove = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            if (baked) {
                // Deviation velocity
                const glm::vec3 tPrevSub = glm::mix(c.tA[i], c.tB[i], s0);
                const glm::vec3 dNew = c.x[i] - c.tCur[i];
                const glm::vec3 dOld = xStart[i] - tPrevSub;
                c.v[i] = (dNew - dOld) * invH * devDamp;
                maxMove = std::max(maxMove, glm::length(dNew));
            } else {
                c.v[i] = (c.x[i] - xStart[i]) * invH;
                maxMove = std::max(maxMove, glm::length(c.v[i])); // m/s
            }
        }
        motion = maxMove;
    }
    c.lastMotion = motion;
    ComputeBounds(c.x, c.boundsMin, c.boundsMax);
}

void ZegoLiveWorld::Impl::WriteRender(Cloth& c, SceneObject& obj) const {
    const size_t n = c.x.size();
    thread_local std::vector<glm::vec3> nrm;
    nrm.assign(n, glm::vec3(0.0f));
    const size_t corners = c.weldIndex.size();
    for (size_t k = 0; k + 2 < corners; k += 3) {
        const uint32_t a = c.weldIndex[k], b = c.weldIndex[k + 1], d = c.weldIndex[k + 2];
        if (a >= n || b >= n || d >= n) continue;
        const glm::vec3 fn = glm::cross(c.x[b] - c.x[a], c.x[d] - c.x[a]);
        nrm[a] += fn;
        nrm[b] += fn;
        nrm[d] += fn;
    }
    obj.softBodyDeformedVertices.resize(corners);
    for (size_t k = 0; k < corners; ++k) {
        const uint32_t w = std::min<uint32_t>(c.weldIndex[k], static_cast<uint32_t>(n - 1));
        const float len = glm::length(nrm[w]);
        obj.softBodyDeformedVertices[k] = {c.x[w] - obj.position, len > 1e-12f ? nrm[w] / len : glm::vec3(0, 0, 1)};
    }
    c.everWritten = true;
}

ZegoLiveWorld::ZegoLiveWorld() : impl_(std::make_unique<Impl>()) {}
ZegoLiveWorld::~ZegoLiveWorld() = default;

void ZegoLiveWorld::Clear() {
    impl_ = std::make_unique<Impl>();
    stats_ = ZegoLiveStats{};
}

bool ZegoLiveWorld::IsAwake(uint32_t id) const {
    auto it = impl_->clothById.find(id);
    return it != impl_->clothById.end() && impl_->cloths[it->second].awake;
}

bool ZegoLiveWorld::HasCloth(uint32_t id) const {
    return impl_->clothById.count(id) != 0;
}

float ZegoLiveWorld::MaxDeviationFromBake(uint32_t id) const {
    auto it = impl_->clothById.find(id);
    if (it == impl_->clothById.end()) return 0.0f;
    const Cloth& c = impl_->cloths[it->second];
    if (!c.bake || !c.awake || c.tB.size() != c.x.size()) return 0.0f;
    float m = 0.0f;
    for (size_t i = 0; i < c.x.size(); ++i) m = std::max(m, glm::length(c.x[i] - c.tB[i]));
    return m;
}

float ZegoLiveWorld::LastMotion(uint32_t id) const {
    auto it = impl_->clothById.find(id);
    return it == impl_->clothById.end() ? 0.0f : impl_->cloths[it->second].lastMotion;
}

void ZegoLiveWorld::Step(Scene& scene, float dt, const glm::vec3& cameraPos) {
    const auto t0 = std::chrono::steady_clock::now();
    Impl& w = *impl_;
    dt = std::clamp(dt, 0.0f, 1.0f / 20.0f);
    bool anyLive = false;
    for (const auto& o : scene.objects) {
        if (o.zego.enabled && o.zego.liveInteraction) {
            anyLive = true;
            break;
        }
    }
    if (!anyLive) {
        if (w.built) Clear();
        return;
    }
    if (!w.built || w.buildKey != Impl::ComputeKey(scene)) {
        const auto b0 = std::chrono::steady_clock::now();
        w.Build(scene);
        stats_.buildMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - b0).count();
    }
    if (dt <= 0.0f) return;
    // Object indices can shift if objects were added / removed: re-resolve by id.
    for (auto& c : w.cloths) {
        if (c.objectIndex >= scene.objects.size() || scene.objects[c.objectIndex].id != c.objectId) {
            const SceneObject* o = scene.FindById(c.objectId);
            c.objectIndex = o ? static_cast<size_t>(o - scene.objects.data()) : scene.objects.size();
        }
    }
    w.GatherFrame(scene, dt);

    const float frame = scene.timeline.currentFrame;
    const bool wrapped = w.hasLastFrame && frame < w.lastFrame;
    const float frameA = (w.hasLastFrame && !wrapped) ? w.lastFrame : frame;
    const auto& zg = scene.zegoGlobal;
    const bool windy = zg.windSpeed > 0.5f && zg.airDensity > 0.0f;

    // Wake decisions (prediction: where each interactor will be shortly)
    int awakeCount = 0;
    std::vector<size_t> candidates;
    for (size_t i = 0; i < w.cloths.size(); ++i) {
        Cloth& c = w.cloths[i];
        if (c.objectIndex >= scene.objects.size()) continue;
        const SceneObject& obj = scene.objects[c.objectIndex];
        glm::vec3 mn = c.boundsMin, mx = c.boundsMax;
        if (c.bake && !c.awake) {
            mn = c.bakeMin + obj.position - c.bake->origin;
            mx = c.bakeMax + obj.position - c.bake->origin;
        }
        mn -= glm::vec3(kWakeMargin);
        mx += glm::vec3(kWakeMargin);
        const glm::vec3 center = (mn + mx) * 0.5f;
        const float camDist = glm::length(glm::clamp(cameraPos, mn, mx) - cameraPos);
        c.lodScale = camDist > 18.0f ? 0.6f : 1.0f;
        bool near = false;
        float best = 1e30f;
        if (camDist <= zg.liveMaxDistance) {
            for (const auto& it : w.interactors) {
                if (SweptSphereHitsBox(it.center, it.center + it.velocity * kWakeLookahead, it.radius, mn, mx)) {
                    near = true;
                    best = std::min(best, glm::length(it.center - center));
                }
            }
        }
        const bool windWants = !c.bake && windy && camDist <= zg.liveMaxDistance;
        c.wantsAwake = near || windWants;
        c.priority = near ? best : 1000.0f + camDist;
        if (c.awake) {
            ++awakeCount;
            // Baked: deviation from the bake (m). Unbaked: fastest particle (m/s).
            const bool quietNow = !near && !windWants && c.lastMotion < (c.bake ? 0.004f : 0.05f);
            c.quietTime = quietNow ? c.quietTime + dt : 0.0f;
        } else if (c.wantsAwake) {
            candidates.push_back(i);
        }
    }
    std::sort(candidates.begin(), candidates.end(),
              [&](size_t a, size_t b) { return w.cloths[a].priority < w.cloths[b].priority; });
    const int maxActive = std::max(1, zg.liveMaxActive);
    for (size_t i : candidates) {
        if (awakeCount >= maxActive) break;
        Cloth& c = w.cloths[i];
        c.awake = true;
        c.quietTime = 0.0f;
        ++awakeCount;
        if (c.bake) {
            // Start exactly on the bake: no pop when the cloth wakes up
            w.ResetToTarget(c, scene.objects[c.objectIndex], frameA);
        }
    }

    // Simulate awake cloths in parallel
    std::vector<size_t> active;
    for (size_t i = 0; i < w.cloths.size(); ++i) {
        Cloth& c = w.cloths[i];
        if (!c.awake || c.objectIndex >= scene.objects.size()) continue;
        if (c.bake) {
            const SceneObject& obj = scene.objects[c.objectIndex];
            const glm::vec3 off = obj.position - c.bake->origin;
            if (c.tB.size() != c.x.size()) w.ResetToTarget(c, obj, frameA);
            if (wrapped) {
                // Timeline loop: the bake jumps back; keep the current deviation on top of the new pose
                std::vector<glm::vec3> newT;
                SampleBake(*c.bake, frame, off, newT);
                for (size_t k = 0; k < c.x.size() && k < newT.size(); ++k) c.x[k] += newT[k] - c.tB[k];
                c.tA = newT;
                c.tB = newT;
            } else {
                c.tA = c.tB;
                SampleBake(*c.bake, frame, off, c.tB);
            }
        }
        active.push_back(i);
    }
    w.pool.For(active.size(), [&](size_t k) {
        w.SimulateCloth(w.cloths[active[k]], scene, dt, frameA, frame, w.substeps, w.iterations);
    });
    int awakeParticles = 0;
    for (size_t i : active) {
        Cloth& c = w.cloths[i];
        awakeParticles += static_cast<int>(c.x.size());
        if (c.quietTime > kSleepDelay) {
            c.awake = false; // Baked: the timeline bake takes over (deviation is < 4 mm). Unbaked: frozen.
            c.quietTime = 0.0f;
            if (!c.bake) w.WriteRender(c, scene.objects[c.objectIndex]);
            continue;
        }
        w.WriteRender(c, scene.objects[c.objectIndex]);
    }
    w.time += dt;
    w.lastFrame = frame;
    w.hasLastFrame = true;

    stats_.liveCloths = static_cast<int>(w.cloths.size());
    stats_.awakeCloths = static_cast<int>(active.size());
    stats_.particles = 0;
    for (const auto& c : w.cloths) stats_.particles += static_cast<int>(c.x.size());
    stats_.awakeParticles = awakeParticles;
    stats_.interactors = static_cast<int>(w.interactors.size());
    stats_.lastStepMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
    stats_.avgStepMs = stats_.avgStepMs * 0.95f + stats_.lastStepMs * 0.05f;
}

} // namespace oge
