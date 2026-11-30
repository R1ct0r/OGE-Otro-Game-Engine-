#include "physics/physics_world.hpp"

#include "core/units.hpp"

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/TaperedCapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/ConeConstraint.h>
#include <Jolt/Physics/SoftBody/SoftBodyCreationSettings.h>
#include <Jolt/Physics/SoftBody/SoftBodySharedSettings.h>
#include <Jolt/Physics/SoftBody/SoftBodyMotionProperties.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Body/BodyFilter.h>

#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

JPH_SUPPRESS_WARNINGS

namespace oge {

namespace {

namespace Layers {
constexpr JPH::ObjectLayer kNonMoving = 0;
constexpr JPH::ObjectLayer kMoving = 1;
constexpr JPH::ObjectLayer kNumLayers = 2;
} // namespace Layers

namespace BroadPhaseLayers {
constexpr JPH::BroadPhaseLayer kNonMoving(0);
constexpr JPH::BroadPhaseLayer kMoving(1);
constexpr JPH::uint kNumLayers = 2;
} // namespace BroadPhaseLayers

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override {
        switch (inObject1) {
        case Layers::kNonMoving:
            return inObject2 == Layers::kMoving;
        case Layers::kMoving:
            return true;
        default:
            return false;
        }
    }
};

class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
public:
    BPLayerInterfaceImpl() {
        map_[Layers::kNonMoving] = BroadPhaseLayers::kNonMoving;
        map_[Layers::kMoving] = BroadPhaseLayers::kMoving;
    }

    JPH::uint GetNumBroadPhaseLayers() const override {
        return BroadPhaseLayers::kNumLayers;
    }

    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
        return map_[inLayer];
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
        switch (static_cast<JPH::BroadPhaseLayer::Type>(inLayer)) {
        case static_cast<JPH::BroadPhaseLayer::Type>(BroadPhaseLayers::kNonMoving): return "NON_MOVING";
        case static_cast<JPH::BroadPhaseLayer::Type>(BroadPhaseLayers::kMoving):    return "MOVING";
        default: return "INVALID";
        }
    }
#endif

private:
    JPH::BroadPhaseLayer map_[Layers::kNumLayers]{};
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override {
        switch (inLayer1) {
        case Layers::kNonMoving:
            return inLayer2 == BroadPhaseLayers::kMoving;
        case Layers::kMoving:
            return true;
        default:
            return false;
        }
    }
};

inline JPH::Vec3 ToJoltVec(const glm::vec3& v) {
    return JPH::Vec3(v.x, v.y, v.z);
}

inline JPH::Quat ToJoltQuat(const glm::quat& q) {
    const glm::quat n = glm::normalize(q);
    return JPH::Quat(n.x, n.y, n.z, n.w);
}

inline glm::vec3 ToGlmVec(JPH::RVec3Arg v) {
    return glm::vec3(static_cast<float>(v.GetX()), static_cast<float>(v.GetY()), static_cast<float>(v.GetZ()));
}

inline glm::quat ToGlmQuat(JPH::QuatArg q) {
    return glm::quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ());
}

uint64_t MakePairKey(uint32_t a, uint32_t b) {
    if (a > b) std::swap(a, b);
    return (static_cast<uint64_t>(a) << 32) | static_cast<uint64_t>(b);
}

class PegoContactListener final : public JPH::ContactListener {
public:
    void SetSensorBodyIds(const std::unordered_set<uint32_t>& sensorIds) {
        std::lock_guard<std::mutex> lock(mutex_);
        sensorBodyIds_ = sensorIds;
        activePairs_.clear();
        enteredPairs_.clear();
        exitedPairs_.clear();
    }

    void OnContactAdded(
        const JPH::Body& inBody1,
        const JPH::Body& inBody2,
        const JPH::ContactManifold& /*inManifold*/,
        JPH::ContactSettings& /*ioSettings*/
    ) override {
        const uint32_t id1 = inBody1.GetID().GetIndexAndSequenceNumber();
        const uint32_t id2 = inBody2.GetID().GetIndexAndSequenceNumber();
        std::lock_guard<std::mutex> lock(mutex_);
        const bool s1 = sensorBodyIds_.count(id1) > 0;
        const bool s2 = sensorBodyIds_.count(id2) > 0;
        if (!s1 && !s2) return;

        const uint32_t sensorId = s1 ? id1 : id2;
        const uint32_t otherId = s1 ? id2 : id1;
        const uint64_t key = MakePairKey(sensorId, otherId);
        activePairs_[key] = {sensorId, otherId};
        enteredPairs_.push_back({sensorId, otherId});
    }

    void OnContactRemoved(const JPH::SubShapeIDPair& inSubShapePair) override {
        const uint32_t id1 = inSubShapePair.GetBody1ID().GetIndexAndSequenceNumber();
        const uint32_t id2 = inSubShapePair.GetBody2ID().GetIndexAndSequenceNumber();
        const uint64_t key = MakePairKey(id1, id2);
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = activePairs_.find(key);
        if (it != activePairs_.end()) {
            exitedPairs_.push_back(it->second);
            activePairs_.erase(it);
        }
    }

    void Snapshot(
        std::vector<std::pair<uint32_t, uint32_t>>& outEntered,
        std::vector<std::pair<uint32_t, uint32_t>>& outExited,
        std::vector<std::pair<uint32_t, uint32_t>>& outActive
    ) {
        std::lock_guard<std::mutex> lock(mutex_);
        outEntered = std::move(enteredPairs_);
        outExited = std::move(exitedPairs_);
        enteredPairs_.clear();
        exitedPairs_.clear();
        outActive.clear();
        outActive.reserve(activePairs_.size());
        for (const auto& [k, pair] : activePairs_) {
            (void)k;
            outActive.push_back(pair);
        }
    }

private:
    std::mutex mutex_;
    std::unordered_set<uint32_t> sensorBodyIds_;
    std::unordered_map<uint64_t, std::pair<uint32_t, uint32_t>> activePairs_;
    std::vector<std::pair<uint32_t, uint32_t>> enteredPairs_;
    std::vector<std::pair<uint32_t, uint32_t>> exitedPairs_;
};

void ComputeObjectLocalExtents(
    const Scene& scene,
    const SceneObject& obj,
    glm::vec3& outHalfExtents,
    glm::vec3& outLocalCenter
) {
    if (obj.shape == ShapeType::Mesh) {
        if (const MeshAsset* asset = scene.FindMeshAsset(obj.meshAssetId)) {
            const glm::vec3 absScale = glm::abs(obj.scale);
            const glm::vec3 bMin = asset->boundsMin * absScale;
            const glm::vec3 bMax = asset->boundsMax * absScale;
            outLocalCenter = (bMin + bMax) * 0.5f;
            outHalfExtents = metric::SanitizeBoxHalfExtents((bMax - bMin) * 0.5f);
            return;
        }
    }
    outLocalCenter = glm::vec3(0.0f);
    outHalfExtents = metric::SanitizeBoxHalfExtents(obj.halfExtents * glm::abs(obj.scale));
}

JPH::ShapeRefC WrapCenterOffset(const JPH::ShapeRefC& shape, const glm::vec3& centerOffset) {
    if (!shape) return nullptr;
    if (glm::length(centerOffset) <= 1e-4f) return shape;
    JPH::RotatedTranslatedShapeSettings rt(ToJoltVec(centerOffset), JPH::Quat::sIdentity(), shape);
    const auto res = rt.Create();
    return res.IsValid() ? res.Get() : shape;
}

JPH::ShapeRefC CreateShapeForMeshAsset(
    const SceneObject& obj,
    const MeshAsset& asset,
    const glm::vec3& scale,
    PegoCollisionShape effShape
) {
    const glm::vec3 absScale = glm::max(glm::abs(scale), glm::vec3(0.005f));
    const glm::vec3 bMin = asset.boundsMin * absScale;
    const glm::vec3 bMax = asset.boundsMax * absScale;
    const glm::vec3 center = (bMin + bMax) * 0.5f;
    const glm::vec3 hx = metric::SanitizeBoxHalfExtents((bMax - bMin) * 0.5f);
    const JPH::Quat yToZ = JPH::Quat::sRotation(JPH::Vec3::sAxisX(), JPH::JPH_PI * 0.5f);

    if (effShape == PegoCollisionShape::Auto) {
        effShape = (obj.motion == MotionType::Static) ? PegoCollisionShape::Mesh : PegoCollisionShape::ConvexHull;
    }

    switch (effShape) {
    case PegoCollisionShape::Box: {
        const float minDim = std::min({hx.x, hx.y, hx.z});
        const float convexRadius = std::min(metric::kDefaultConvexRadiusMeters, minDim * 0.25f);
        JPH::BoxShapeSettings settings(ToJoltVec(hx), convexRadius);
        const auto res = settings.Create();
        return res.IsValid() ? WrapCenterOffset(res.Get(), center) : nullptr;
    }
    case PegoCollisionShape::Sphere: {
        const float r = metric::SanitizeRadius(std::max({hx.x, hx.y, hx.z}));
        JPH::SphereShapeSettings settings(r);
        const auto res = settings.Create();
        return res.IsValid() ? WrapCenterOffset(res.Get(), center) : nullptr;
    }
    case PegoCollisionShape::Capsule: {
        const float r = metric::SanitizeRadius(std::max(hx.x, hx.y));
        const float halfH = metric::ClampExtentMeters(std::max(0.05f, hx.z - r));
        JPH::Ref<JPH::CapsuleShapeSettings> cap = new JPH::CapsuleShapeSettings(halfH, r);
        JPH::RotatedTranslatedShapeSettings rot(ToJoltVec(center), yToZ, cap);
        const auto res = rot.Create();
        return res.IsValid() ? res.Get() : nullptr;
    }
    case PegoCollisionShape::Cylinder: {
        const float r = metric::SanitizeRadius(std::max(hx.x, hx.y));
        const float halfH = metric::ClampExtentMeters(hx.z);
        const float minDim = std::min(r, halfH);
        const float convexRadius = std::min(metric::kDefaultConvexRadiusMeters, minDim * 0.25f);
        JPH::Ref<JPH::CylinderShapeSettings> cyl = new JPH::CylinderShapeSettings(halfH, r, convexRadius);
        JPH::RotatedTranslatedShapeSettings rot(ToJoltVec(center), yToZ, cyl);
        const auto res = rot.Create();
        return res.IsValid() ? res.Get() : nullptr;
    }
    case PegoCollisionShape::TaperedCapsule: {
        const float rBottom = metric::SanitizeRadius(std::max(hx.x, hx.y));
        const float rTop = metric::SanitizeRadius(rBottom * 0.55f);
        const float halfH = metric::ClampExtentMeters(std::max(0.05f, hx.z - rBottom * 0.5f));
        JPH::Ref<JPH::TaperedCapsuleShapeSettings> tap = new JPH::TaperedCapsuleShapeSettings(halfH, rTop, rBottom);
        JPH::RotatedTranslatedShapeSettings rot(ToJoltVec(center), yToZ, tap);
        const auto res = rot.Create();
        return res.IsValid() ? res.Get() : nullptr;
    }
    case PegoCollisionShape::ConvexHull: {
        if (asset.vertices.size() >= 3) {
            JPH::Array<JPH::Vec3> pts;
            pts.reserve(asset.vertices.size());
            for (const auto& v : asset.vertices) {
                const glm::vec3 p = v.position * scale;
                pts.emplace_back(p.x, p.y, p.z);
            }
            const float minDim = std::min({hx.x, hx.y, hx.z});
            const float convexRadius = std::min(metric::kDefaultConvexRadiusMeters, minDim * 0.2f);
            JPH::ConvexHullShapeSettings settings(pts, convexRadius);
            const auto res = settings.Create();
            if (res.IsValid()) return res.Get();
        }
        break;
    }
    case PegoCollisionShape::Mesh: {
        if (asset.vertices.size() >= 3 && obj.motion == MotionType::Static) {
            JPH::TriangleList tris;
            tris.reserve(asset.vertices.size() / 3);
            for (size_t i = 0; i + 2 < asset.vertices.size(); i += 3) {
                const glm::vec3 p0 = asset.vertices[i].position * scale;
                const glm::vec3 p1 = asset.vertices[i + 1].position * scale;
                const glm::vec3 p2 = asset.vertices[i + 2].position * scale;
                tris.emplace_back(JPH::Float3(p0.x, p0.y, p0.z), JPH::Float3(p1.x, p1.y, p1.z), JPH::Float3(p2.x, p2.y, p2.z));
            }
            JPH::MeshShapeSettings settings(tris);
            const auto res = settings.Create();
            if (res.IsValid()) return res.Get();
        }
        if (asset.vertices.size() >= 3) {
            JPH::Array<JPH::Vec3> pts;
            pts.reserve(asset.vertices.size());
            for (const auto& v : asset.vertices) {
                const glm::vec3 p = v.position * scale;
                pts.emplace_back(p.x, p.y, p.z);
            }
            JPH::ConvexHullShapeSettings ch(pts, metric::kDefaultConvexRadiusMeters);
            const auto res = ch.Create();
            if (res.IsValid()) return res.Get();
        }
        break;
    }
    case PegoCollisionShape::Auto:
        break;
    }

    const float minDim = std::min({hx.x, hx.y, hx.z});
    JPH::BoxShapeSettings fallback(ToJoltVec(hx), std::min(metric::kDefaultConvexRadiusMeters, minDim * 0.25f));
    const auto fbRes = fallback.Create();
    return fbRes.IsValid() ? WrapCenterOffset(fbRes.Get(), center) : nullptr;
}

JPH::ShapeRefC CreateJoltShape(const Scene& scene, const SceneObject& obj) {
    if (obj.shape == ShapeType::Curve || obj.shape == ShapeType::Empty ||
        obj.shape == ShapeType::Light || obj.shape == ShapeType::Audio ||
        obj.shape == ShapeType::Fluid) {
        return nullptr;
    }

    // Geometry Nodes / Instanced meshes: build a StaticCompoundShape containing every individual instance transform!
    if (!obj.instanceFrames.empty()) {
        if (const InstanceFrame* iframe = obj.FindInstanceFrame(obj.evaluatedFrame)) {
            const MeshAsset* protoAsset = scene.FindMeshAsset(iframe->prototypeAssetId);
            if (protoAsset && !iframe->transforms.empty()) {
                JPH::ShapeRefC protoShape = CreateShapeForMeshAsset(obj, *protoAsset, glm::vec3(1.0f), obj.collisionShape);
                if (protoShape) {
                    JPH::StaticCompoundShapeSettings compound;
                    // Include base realized mesh too if the object combines base geometry + instances
                    if (const MeshAsset* baseAsset = scene.FindMeshAsset(obj.meshAssetId)) {
                        if (baseAsset->vertices.size() >= 3) {
                            if (JPH::ShapeRefC baseShape = CreateShapeForMeshAsset(obj, *baseAsset, obj.scale, obj.collisionShape)) {
                                compound.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), baseShape.GetPtr());
                            }
                        }
                    }

                    const glm::mat4 objScaleMat = glm::scale(glm::mat4(1.0f), obj.scale);
                    for (const glm::mat4& rawMat : iframe->transforms) {
                        const glm::mat4 m = objScaleMat * rawMat;
                        const glm::vec3 instPos = glm::vec3(m[3]);
                        glm::vec3 c0 = glm::vec3(m[0]);
                        glm::vec3 c1 = glm::vec3(m[1]);
                        glm::vec3 c2 = glm::vec3(m[2]);
                        const float sx = glm::length(c0);
                        const float sy = glm::length(c1);
                        const float sz = glm::length(c2);
                        if (sx < 1e-4f || sy < 1e-4f || sz < 1e-4f) continue;

                        c0 /= sx;
                        c1 /= sy;
                        c2 /= sz;
                        if (glm::dot(glm::cross(c0, c1), c2) < 0.0f) {
                            c0 = -c0;
                        }
                        const glm::mat3 rotMat(c0, c1, c2);
                        const glm::quat instRot = glm::normalize(glm::quat_cast(rotMat));
                        glm::vec3 instScale(sx, sy, sz);
                        if (obj.collisionShape == PegoCollisionShape::Sphere) {
                            const float u = std::max({sx, sy, sz});
                            instScale = glm::vec3(u);
                        }

                        JPH::ShapeRefC subShape = protoShape;
                        if (glm::length(instScale - glm::vec3(1.0f)) > 1e-3f) {
                            JPH::ScaledShapeSettings scaledSet(protoShape.GetPtr(), ToJoltVec(instScale));
                            const auto sRes = scaledSet.Create();
                            if (sRes.IsValid()) {
                                subShape = sRes.Get();
                            }
                        }
                        compound.AddShape(ToJoltVec(instPos), ToJoltQuat(instRot), subShape.GetPtr());
                    }

                    if (!compound.mSubShapes.empty()) {
                        const auto compRes = compound.Create();
                        if (compRes.IsValid()) {
                            return compRes.Get();
                        }
                    }
                }
            }
        }
    }

    const JPH::Quat yToZ = JPH::Quat::sRotation(JPH::Vec3::sAxisX(), JPH::JPH_PI * 0.5f);

    PegoCollisionShape effShape = obj.collisionShape;
    if (effShape == PegoCollisionShape::Auto) {
        switch (obj.shape) {
        case ShapeType::Trigger:
        case ShapeType::Box:      effShape = PegoCollisionShape::Box; break;
        case ShapeType::Sphere:   effShape = PegoCollisionShape::Sphere; break;
        case ShapeType::Capsule:  effShape = PegoCollisionShape::Capsule; break;
        case ShapeType::Cylinder: effShape = PegoCollisionShape::Cylinder; break;
        case ShapeType::Mesh:
            effShape = (obj.motion == MotionType::Static) ? PegoCollisionShape::Mesh : PegoCollisionShape::ConvexHull;
            break;
        default:
            effShape = PegoCollisionShape::Box;
            break;
        }
    }

    glm::vec3 hx{0.5f};
    glm::vec3 center{0.0f};
    ComputeObjectLocalExtents(scene, obj, hx, center);

    switch (effShape) {
    case PegoCollisionShape::Box: {
        const float minDim = std::min({hx.x, hx.y, hx.z});
        const float convexRadius = std::min(metric::kDefaultConvexRadiusMeters, minDim * 0.25f);
        JPH::BoxShapeSettings settings(ToJoltVec(hx), convexRadius);
        const auto res = settings.Create();
        return res.IsValid() ? WrapCenterOffset(res.Get(), center) : nullptr;
    }
    case PegoCollisionShape::Sphere: {
        const float r = metric::SanitizeRadius((obj.shape == ShapeType::Sphere) ? (obj.halfExtents.x * glm::abs(obj.scale.x)) : std::max({hx.x, hx.y, hx.z}));
        JPH::SphereShapeSettings settings(r);
        const auto res = settings.Create();
        return res.IsValid() ? WrapCenterOffset(res.Get(), center) : nullptr;
    }
    case PegoCollisionShape::Capsule: {
        const float r = metric::SanitizeRadius((obj.shape == ShapeType::Capsule) ? obj.halfExtents.x : std::max(hx.x, hx.y));
        const float halfH = metric::ClampExtentMeters((obj.shape == ShapeType::Capsule) ? obj.halfExtents.z : std::max(0.05f, hx.z - r));
        JPH::Ref<JPH::CapsuleShapeSettings> cap = new JPH::CapsuleShapeSettings(halfH, r);
        JPH::RotatedTranslatedShapeSettings rot(ToJoltVec(center), yToZ, cap);
        const auto res = rot.Create();
        return res.IsValid() ? res.Get() : nullptr;
    }
    case PegoCollisionShape::Cylinder: {
        const float r = metric::SanitizeRadius((obj.shape == ShapeType::Cylinder) ? obj.halfExtents.x : std::max(hx.x, hx.y));
        const float halfH = metric::ClampExtentMeters((obj.shape == ShapeType::Cylinder) ? obj.halfExtents.z : hx.z);
        const float minDim = std::min(r, halfH);
        const float convexRadius = std::min(metric::kDefaultConvexRadiusMeters, minDim * 0.25f);
        JPH::Ref<JPH::CylinderShapeSettings> cyl = new JPH::CylinderShapeSettings(halfH, r, convexRadius);
        JPH::RotatedTranslatedShapeSettings rot(ToJoltVec(center), yToZ, cyl);
        const auto res = rot.Create();
        return res.IsValid() ? res.Get() : nullptr;
    }
    case PegoCollisionShape::TaperedCapsule: {
        const float rBottom = metric::SanitizeRadius(std::max(hx.x, hx.y));
        const float rTop = metric::SanitizeRadius(rBottom * 0.55f);
        const float halfH = metric::ClampExtentMeters(std::max(0.05f, hx.z - rBottom * 0.5f));
        JPH::Ref<JPH::TaperedCapsuleShapeSettings> tap = new JPH::TaperedCapsuleShapeSettings(halfH, rTop, rBottom);
        JPH::RotatedTranslatedShapeSettings rot(ToJoltVec(center), yToZ, tap);
        const auto res = rot.Create();
        return res.IsValid() ? res.Get() : nullptr;
    }
    case PegoCollisionShape::ConvexHull: {
        if (const MeshAsset* asset = scene.FindMeshAsset(obj.meshAssetId)) {
            if (asset->vertices.size() >= 3) {
                JPH::Array<JPH::Vec3> pts;
                pts.reserve(asset->vertices.size());
                for (const auto& v : asset->vertices) {
                    const glm::vec3 p = v.position * obj.scale;
                    pts.emplace_back(p.x, p.y, p.z);
                }
                const float minDim = std::min({hx.x, hx.y, hx.z});
                const float convexRadius = std::min(metric::kDefaultConvexRadiusMeters, minDim * 0.2f);
                JPH::ConvexHullShapeSettings settings(pts, convexRadius);
                const auto res = settings.Create();
                if (res.IsValid()) {
                    return res.Get();
                }
            }
        }
        // Fallback to tight Box if degenerate/non-mesh
        const float minDim = std::min({hx.x, hx.y, hx.z});
        JPH::BoxShapeSettings fallback(ToJoltVec(hx), std::min(metric::kDefaultConvexRadiusMeters, minDim * 0.25f));
        const auto fbRes = fallback.Create();
        return fbRes.IsValid() ? WrapCenterOffset(fbRes.Get(), center) : nullptr;
    }
    case PegoCollisionShape::Mesh: {
        const MeshAsset* asset = scene.FindMeshAsset(obj.meshAssetId);
        if (asset && asset->vertices.size() >= 3 && obj.motion == MotionType::Static) {
            JPH::TriangleList tris;
            tris.reserve(asset->vertices.size() / 3);
            for (size_t i = 0; i + 2 < asset->vertices.size(); i += 3) {
                const glm::vec3 p0 = asset->vertices[i].position * obj.scale;
                const glm::vec3 p1 = asset->vertices[i + 1].position * obj.scale;
                const glm::vec3 p2 = asset->vertices[i + 2].position * obj.scale;
                tris.emplace_back(JPH::Float3(p0.x, p0.y, p0.z), JPH::Float3(p1.x, p1.y, p1.z), JPH::Float3(p2.x, p2.y, p2.z));
            }
            JPH::MeshShapeSettings settings(tris);
            const auto res = settings.Create();
            if (res.IsValid()) return res.Get();
        }
        // Jolt MeshShape is only supported for Static bodies; fallback to ConvexHull for Dynamic/Kinematic
        if (asset && asset->vertices.size() >= 3) {
            JPH::Array<JPH::Vec3> pts;
            pts.reserve(asset->vertices.size());
            for (const auto& v : asset->vertices) {
                const glm::vec3 p = v.position * obj.scale;
                pts.emplace_back(p.x, p.y, p.z);
            }
            JPH::ConvexHullShapeSettings ch(pts, metric::kDefaultConvexRadiusMeters);
            const auto res = ch.Create();
            if (res.IsValid()) return res.Get();
        }
        JPH::BoxShapeSettings boxFallback(ToJoltVec(hx), std::min(metric::kDefaultConvexRadiusMeters, std::min({hx.x, hx.y, hx.z}) * 0.25f));
        const auto fbRes = boxFallback.Create();
        return fbRes.IsValid() ? WrapCenterOffset(fbRes.Get(), center) : nullptr;
    }
    case PegoCollisionShape::Auto:
        break;
    }
    return nullptr;
}

struct SoftBodyRuntimeData {
    uint32_t objectId = 0;
    std::vector<uint32_t> faceTriIndices; // 3 indices per face triangle in mVertices
};

// Generates a welded subdivided box (or sheet when thin) for SoftBody deformation on primitive boxes
void BuildSubdividedSoftBox(
    const glm::vec3& hx,
    int gridN,
    std::vector<glm::vec3>& outVerts,
    std::vector<uint32_t>& outTriIndices
) {
    std::unordered_map<uint64_t, uint32_t> vertLookup;
    auto addVert = [&](const glm::vec3& p) -> uint32_t {
        const int ix = static_cast<int>(std::round(p.x * 2000.0f));
        const int iy = static_cast<int>(std::round(p.y * 2000.0f));
        const int iz = static_cast<int>(std::round(p.z * 2000.0f));
        const uint64_t key =
            (static_cast<uint64_t>(static_cast<uint32_t>(ix) & 0x1FFFFFu) << 42) |
            (static_cast<uint64_t>(static_cast<uint32_t>(iy) & 0x1FFFFFu) << 21) |
            static_cast<uint64_t>(static_cast<uint32_t>(iz) & 0x1FFFFFu);
        auto it = vertLookup.find(key);
        if (it != vertLookup.end()) return it->second;
        const uint32_t id = static_cast<uint32_t>(outVerts.size());
        outVerts.push_back(p);
        vertLookup[key] = id;
        return id;
    };

    auto addFaceGrid = [&](const glm::vec3& origin, const glm::vec3& uVec, const glm::vec3& vVec) {
        std::vector<uint32_t> grid(static_cast<size_t>((gridN + 1) * (gridN + 1)));
        for (int j = 0; j <= gridN; ++j) {
            const float tv = static_cast<float>(j) / static_cast<float>(gridN);
            for (int i = 0; i <= gridN; ++i) {
                const float tu = static_cast<float>(i) / static_cast<float>(gridN);
                grid[static_cast<size_t>(j * (gridN + 1) + i)] = addVert(origin + uVec * tu + vVec * tv);
            }
        }
        for (int j = 0; j < gridN; ++j) {
            for (int i = 0; i < gridN; ++i) {
                const uint32_t a = grid[static_cast<size_t>(j * (gridN + 1) + i)];
                const uint32_t b = grid[static_cast<size_t>(j * (gridN + 1) + (i + 1))];
                const uint32_t c = grid[static_cast<size_t>((j + 1) * (gridN + 1) + (i + 1))];
                const uint32_t d = grid[static_cast<size_t>((j + 1) * (gridN + 1) + i)];
                if (a != b && b != c && a != c) {
                    outTriIndices.push_back(a); outTriIndices.push_back(b); outTriIndices.push_back(c);
                }
                if (a != c && c != d && a != d) {
                    outTriIndices.push_back(a); outTriIndices.push_back(c); outTriIndices.push_back(d);
                }
            }
        }
    };

    // 6 faces with outward CCW winding
    addFaceGrid(glm::vec3(-hx.x, -hx.y,  hx.z), glm::vec3( 2 * hx.x, 0, 0), glm::vec3(0,  2 * hx.y, 0)); // +Z
    addFaceGrid(glm::vec3(-hx.x,  hx.y, -hx.z), glm::vec3( 2 * hx.x, 0, 0), glm::vec3(0, -2 * hx.y, 0)); // -Z
    addFaceGrid(glm::vec3( hx.x, -hx.y, -hx.z), glm::vec3(0,  2 * hx.y, 0), glm::vec3(0, 0,  2 * hx.z)); // +X
    addFaceGrid(glm::vec3(-hx.x,  hx.y, -hx.z), glm::vec3(0, -2 * hx.y, 0), glm::vec3(0, 0,  2 * hx.z)); // -X
    addFaceGrid(glm::vec3( hx.x,  hx.y, -hx.z), glm::vec3(-2 * hx.x, 0, 0), glm::vec3(0, 0,  2 * hx.z)); // +Y
    addFaceGrid(glm::vec3(-hx.x, -hx.y, -hx.z), glm::vec3( 2 * hx.x, 0, 0), glm::vec3(0, 0,  2 * hx.z)); // -Y
}

void BuildWeldedSoftMeshFromAsset(
    const MeshAsset& asset,
    const glm::vec3& scale,
    std::vector<glm::vec3>& outVerts,
    std::vector<uint32_t>& outTriIndices
) {
    std::unordered_map<uint64_t, uint32_t> vertLookup;
    auto addVert = [&](const glm::vec3& p) -> uint32_t {
        const int ix = static_cast<int>(std::round(p.x * 2000.0f));
        const int iy = static_cast<int>(std::round(p.y * 2000.0f));
        const int iz = static_cast<int>(std::round(p.z * 2000.0f));
        const uint64_t key =
            (static_cast<uint64_t>(static_cast<uint32_t>(ix) & 0x1FFFFFu) << 42) |
            (static_cast<uint64_t>(static_cast<uint32_t>(iy) & 0x1FFFFFu) << 21) |
            static_cast<uint64_t>(static_cast<uint32_t>(iz) & 0x1FFFFFu);
        auto it = vertLookup.find(key);
        if (it != vertLookup.end()) return it->second;
        const uint32_t id = static_cast<uint32_t>(outVerts.size());
        outVerts.push_back(p);
        vertLookup[key] = id;
        return id;
    };

    for (size_t i = 0; i + 2 < asset.vertices.size(); i += 3) {
        const uint32_t i0 = addVert(asset.vertices[i].position * scale);
        const uint32_t i1 = addVert(asset.vertices[i + 1].position * scale);
        const uint32_t i2 = addVert(asset.vertices[i + 2].position * scale);
        if (i0 != i1 && i1 != i2 && i0 != i2) {
            outTriIndices.push_back(i0);
            outTriIndices.push_back(i1);
            outTriIndices.push_back(i2);
        }
    }
}

JPH::Vec3 AxisVecFromIndex(int axisIndex) {
    switch (axisIndex) {
    case 0: return JPH::Vec3::sAxisX();
    case 1: return JPH::Vec3::sAxisY();
    default: return JPH::Vec3::sAxisZ();
    }
}

JPH::Vec3 PerpNormalFromIndex(int axisIndex) {
    switch (axisIndex) {
    case 0: return JPH::Vec3::sAxisY();
    case 1: return JPH::Vec3::sAxisZ();
    default: return JPH::Vec3::sAxisX();
    }
}

bool gJoltGlobalsInitialized = false;

} // namespace

void ApplyPegoPreset(SceneObject& obj, PegoPreset preset) {
    obj.pegoPreset = preset;
    switch (preset) {
    case PegoPreset::Custom:
        break;
    case PegoPreset::Wood:
        if (obj.pegoType == PegoPhysicsType::None || obj.pegoType == PegoPhysicsType::SoftBody) {
            obj.pegoType = PegoPhysicsType::Dynamic;
        }
        obj.material.massKg = 12.0f;
        obj.material.friction = 0.55f;
        obj.material.restitution = 0.15f;
        obj.material.linearDamping = 0.04f;
        obj.material.angularDamping = 0.05f;
        obj.material.gravityFactor = 1.0f;
        break;
    case PegoPreset::HeavyMetal:
        obj.pegoType = PegoPhysicsType::Dynamic;
        obj.material.massKg = 80.0f;
        obj.material.friction = 0.35f;
        obj.material.restitution = 0.08f;
        obj.material.linearDamping = 0.02f;
        obj.material.angularDamping = 0.03f;
        obj.material.gravityFactor = 1.0f;
        break;
    case PegoPreset::RubberBall:
        obj.pegoType = PegoPhysicsType::Dynamic;
        obj.material.massKg = 1.5f;
        obj.material.friction = 0.85f;
        obj.material.restitution = 0.84f;
        obj.material.linearDamping = 0.02f;
        obj.material.angularDamping = 0.02f;
        obj.material.gravityFactor = 1.0f;
        break;
    case PegoPreset::Ice:
        if (obj.pegoType != PegoPhysicsType::Static && obj.pegoType != PegoPhysicsType::Dynamic) {
            obj.pegoType = PegoPhysicsType::Dynamic;
        }
        obj.material.massKg = 15.0f;
        obj.material.friction = 0.02f;
        obj.material.restitution = 0.05f;
        obj.material.linearDamping = 0.01f;
        obj.material.angularDamping = 0.01f;
        obj.material.gravityFactor = 1.0f;
        break;
    case PegoPreset::Concrete:
        obj.pegoType = PegoPhysicsType::Static;
        obj.material.massKg = 250.0f;
        obj.material.friction = 0.78f;
        obj.material.restitution = 0.05f;
        obj.material.gravityFactor = 1.0f;
        break;
    case PegoPreset::MovingPlatform:
        obj.pegoType = PegoPhysicsType::Kinematic;
        obj.kinematicBehavior = KinematicBehavior::OscillateZ;
        obj.kinematicSpeed = 1.6f;
        obj.kinematicAmplitude = 2.0f;
        obj.material.friction = 0.80f;
        break;
    case PegoPreset::Cloth:
        obj.pegoType = PegoPhysicsType::SoftBody;
        obj.softBody.pressure = 0.0f;
        obj.softBody.stiffness = 0.008f;
        obj.softBody.damping = 0.14f;
        obj.softBody.friction = 0.65f;
        obj.softBody.numIterations = 6;
        obj.softBody.fixTopEdge = true;
        break;
    case PegoPreset::Gelatin:
        obj.pegoType = PegoPhysicsType::SoftBody;
        obj.softBody.pressure = 35.0f;
        obj.softBody.stiffness = 0.003f;
        obj.softBody.damping = 0.06f;
        obj.softBody.friction = 0.45f;
        obj.softBody.numIterations = 6;
        obj.softBody.fixTopEdge = false;
        break;
    case PegoPreset::Inflatable:
        obj.pegoType = PegoPhysicsType::SoftBody;
        obj.softBody.pressure = 120.0f;
        obj.softBody.stiffness = 0.0005f;
        obj.softBody.damping = 0.08f;
        obj.softBody.friction = 0.60f;
        obj.softBody.numIterations = 7;
        obj.softBody.fixTopEdge = false;
        break;
    case PegoPreset::Cushion:
        obj.pegoType = PegoPhysicsType::SoftBody;
        obj.softBody.pressure = 60.0f;
        obj.softBody.stiffness = 0.0012f;
        obj.softBody.damping = 0.22f;
        obj.softBody.friction = 0.75f;
        obj.softBody.numIterations = 6;
        obj.softBody.fixTopEdge = false;
        break;
    case PegoPreset::HingeDoor:
        obj.pegoType = PegoPhysicsType::ConstraintMotor;
        obj.physicsJoint.type = PhysicsJointType::Hinge;
        obj.physicsJoint.axisIndex = 2;
        obj.physicsJoint.useLimits = true;
        obj.physicsJoint.limitMin = 0.0f;
        obj.physicsJoint.limitMax = 1.65f;
        obj.physicsJoint.motorMode = JointMotorMode::Off;
        obj.physicsJoint.motorMaxForce = 40.0f;
        break;
    case PegoPreset::MotorFan:
        obj.pegoType = PegoPhysicsType::ConstraintMotor;
        obj.physicsJoint.type = PhysicsJointType::Hinge;
        obj.physicsJoint.axisIndex = 2;
        obj.physicsJoint.useLimits = false;
        obj.physicsJoint.motorMode = JointMotorMode::Velocity;
        obj.physicsJoint.motorTarget = 4.0f;
        obj.physicsJoint.motorMaxForce = 180.0f;
        break;
    case PegoPreset::SliderPiston:
        obj.pegoType = PegoPhysicsType::ConstraintMotor;
        obj.physicsJoint.type = PhysicsJointType::Slider;
        obj.physicsJoint.axisIndex = 2;
        obj.physicsJoint.useLimits = true;
        obj.physicsJoint.limitMin = -1.5f;
        obj.physicsJoint.limitMax = 2.5f;
        obj.physicsJoint.motorMode = JointMotorMode::Velocity;
        obj.physicsJoint.motorTarget = 1.5f;
        obj.physicsJoint.motorMaxForce = 220.0f;
        break;
    case PegoPreset::Pendulum:
        obj.pegoType = PegoPhysicsType::ConstraintMotor;
        obj.physicsJoint.type = PhysicsJointType::Point;
        obj.physicsJoint.anchorOffset = glm::vec3(0.0f, 0.0f, 1.5f);
        obj.physicsJoint.motorMode = JointMotorMode::Off;
        break;
    case PegoPreset::FixedWeld:
        obj.pegoType = PegoPhysicsType::ConstraintMotor;
        obj.physicsJoint.type = PhysicsJointType::Fixed;
        obj.physicsJoint.motorMode = JointMotorMode::Off;
        break;
    case PegoPreset::FloatingWood:
        if (obj.pegoType != PegoPhysicsType::Static && obj.pegoType != PegoPhysicsType::Dynamic) {
            obj.pegoType = PegoPhysicsType::Dynamic;
        }
        obj.material.massKg = 18.0f;
        obj.material.friction = 0.58f;
        obj.material.restitution = 0.12f;
        obj.material.linearDamping = 0.08f;
        obj.material.angularDamping = 0.10f;
        obj.material.gravityFactor = 1.0f;
        obj.material.waterBuoyancyScale = 1.65f;
        break;
    case PegoPreset::CalmWater:
        obj.pegoType = PegoPhysicsType::WaterVolume;
        obj.water.buoyancy = 1.25f;
        obj.water.linearDrag = 0.70f;
        obj.water.angularDrag = 0.60f;
        obj.water.fluidVelocity = glm::vec3(0.0f);
        break;
    }
    obj.SyncMotionFromPegoType();
}

namespace {

bool IsPointInsideBoxVolume(const glm::vec3& worldPos, const SceneObject& boxObj, float padXY = 0.0f, float padZ = 0.0f) {
    const glm::vec3 hx = glm::abs(boxObj.halfExtents * boxObj.scale);
    const glm::vec3 local = glm::inverse(glm::normalize(boxObj.rotation)) * (worldPos - boxObj.position);
    return std::abs(local.x) <= (hx.x + padXY) &&
           std::abs(local.y) <= (hx.y + padXY) &&
           std::abs(local.z) <= (hx.z + padZ);
}

float WaterSurfaceWorldZ(const SceneObject& waterObj) {
    const glm::vec3 upExtent = glm::normalize(waterObj.rotation) * glm::vec3(0.0f, 0.0f, std::abs(waterObj.halfExtents.z * waterObj.scale.z));
    return waterObj.position.z + upExtent.z;
}

JPH::ShapeRefC MakeCharacterCapsuleZUp(float radius, float totalHeight) {
    const float r = std::clamp(radius, 0.18f, 0.60f);
    const float h = std::max(totalHeight, r * 2.2f);
    const float halfCylinder = std::max(0.04f, (h - 2.0f * r) * 0.5f);
    JPH::Ref<JPH::CapsuleShapeSettings> cap = new JPH::CapsuleShapeSettings(halfCylinder, r);
    const JPH::Quat yToZ = JPH::Quat::sRotation(JPH::Vec3::sAxisX(), JPH::JPH_PI * 0.5f);
    const JPH::Vec3 offset(0.0f, 0.0f, halfCylinder + r);
    JPH::RotatedTranslatedShapeSettings rt(offset, yToZ, cap);
    const auto res = rt.Create();
    return res.IsValid() ? res.Get() : nullptr;
}

struct CharacterControllerRuntime {
    uint32_t objectId = 0;
    JPH::Ref<JPH::CharacterVirtual> controller;
    JPH::ShapeRefC standingShape;
    JPH::ShapeRefC crouchingShape;
    bool isCrouched = false;
    bool wasInWaterTrigger = false;
    PegoCharacterState state{};
};

class IgnoreBodyAndSensorsFilter final : public JPH::BodyFilter {
public:
    explicit IgnoreBodyAndSensorsFilter(uint32_t ignoreBodyRaw)
        : ignoreRaw_(ignoreBodyRaw) {}

    bool ShouldCollide(const JPH::BodyID& inBodyID) const override {
        return ignoreRaw_ == JPH::BodyID::cInvalidBodyID ||
               inBodyID.GetIndexAndSequenceNumber() != ignoreRaw_;
    }

    bool ShouldCollideLocked(const JPH::Body& inBody) const override {
        if (ignoreRaw_ != JPH::BodyID::cInvalidBodyID &&
            inBody.GetID().GetIndexAndSequenceNumber() == ignoreRaw_) {
            return false;
        }
        return !inBody.IsSensor();
    }

private:
    uint32_t ignoreRaw_;
};

} // namespace

glm::vec3 ComputeObjectCenterOfMassWorld(const Scene& scene, const SceneObject& obj) {
    glm::vec3 localCenter(0.0f);
    if (!obj.instanceFrames.empty()) {
        if (const InstanceFrame* iframe = obj.FindInstanceFrame(obj.evaluatedFrame)) {
            if (!iframe->transforms.empty()) {
                glm::dvec3 sum(0.0);
                for (const glm::mat4& m : iframe->transforms) {
                    sum += glm::dvec3(glm::vec3(m[3]) * obj.scale);
                }
                localCenter = glm::vec3(sum / static_cast<double>(iframe->transforms.size()));
                return obj.position + obj.rotation * localCenter;
            }
        }
    }
    if (obj.shape == ShapeType::Mesh) {
        if (const MeshAsset* asset = scene.FindMeshAsset(obj.meshAssetId)) {
            if (!asset->vertices.empty()) {
                glm::dvec3 sum(0.0);
                for (const auto& v : asset->vertices) {
                    sum += glm::dvec3(v.position * obj.scale);
                }
                localCenter = glm::vec3(sum / static_cast<double>(asset->vertices.size()));
            }
        }
    }
    return obj.position + obj.rotation * localCenter;
}

struct PhysicsWorld::Impl {
    BPLayerInterfaceImpl broadPhaseLayerInterface;
    ObjectVsBroadPhaseLayerFilterImpl objectVsBroadPhaseLayerFilter;
    ObjectLayerPairFilterImpl objectLayerPairFilter;
    PegoContactListener contactListener;

    std::unique_ptr<JPH::TempAllocatorImpl> tempAllocator;
    std::unique_ptr<JPH::JobSystemThreadPool> jobSystem;
    std::unique_ptr<JPH::PhysicsSystem> physicsSystem;

    std::unordered_map<uint32_t, SoftBodyRuntimeData> softBodies;
    std::unordered_map<uint32_t, CharacterControllerRuntime> characters;
    std::unordered_map<uint32_t, uint32_t> bodyIdToObjId;
    std::vector<uint32_t> triggeredAudioQueue;
    std::unordered_set<uint64_t> prevCharacterTriggerOverlaps;
};

bool PhysicsWorld::InitializeEngineGlobals() {
    if (gJoltGlobalsInitialized) {
        return true;
    }
    JPH::RegisterDefaultAllocator();
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
    gJoltGlobalsInitialized = true;
    return true;
}

void PhysicsWorld::ShutdownEngineGlobals() {
    if (!gJoltGlobalsInitialized) {
        return;
    }
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
    gJoltGlobalsInitialized = false;
}

PhysicsWorld::PhysicsWorld() : impl_(std::make_unique<Impl>()) {}

PhysicsWorld::~PhysicsWorld() {
    Clear();
}

void PhysicsWorld::Clear() {
    if (impl_) {
        impl_->characters.clear();
        impl_->softBodies.clear();
        impl_->bodyIdToObjId.clear();
        impl_->triggeredAudioQueue.clear();
        impl_->prevCharacterTriggerOverlaps.clear();
        if (impl_->physicsSystem) {
            impl_->physicsSystem->SetContactListener(nullptr);
            impl_->physicsSystem.reset();
            impl_->jobSystem.reset();
            impl_->tempAllocator.reset();
        }
    }
    simulationTime_ = 0.0;
    accumulator_ = 0.0f;
    bodyCount_ = 0;
}

void PhysicsWorld::SetGravityZ(float gravityZ) {
    if (impl_ && impl_->physicsSystem) {
        impl_->physicsSystem->SetGravity(JPH::Vec3(0.0f, 0.0f, gravityZ));
    }
}

std::vector<uint32_t> PhysicsWorld::ConsumeTriggeredAudioIds() {
    if (!impl_) return {};
    std::vector<uint32_t> out = std::move(impl_->triggeredAudioQueue);
    impl_->triggeredAudioQueue.clear();
    return out;
}

bool PhysicsWorld::BuildFromScene(Scene& scene) {
    InitializeEngineGlobals();
    Clear();

    impl_->tempAllocator = std::make_unique<JPH::TempAllocatorImpl>(16 * 1024 * 1024);
    const unsigned int workerThreads = std::max(1u, std::thread::hardware_concurrency() > 1 ? std::thread::hardware_concurrency() - 1 : 1u);
    impl_->jobSystem = std::make_unique<JPH::JobSystemThreadPool>(
        JPH::cMaxPhysicsJobs,
        JPH::cMaxPhysicsBarriers,
        static_cast<int>(workerThreads)
    );

    impl_->physicsSystem = std::make_unique<JPH::PhysicsSystem>();
    constexpr JPH::uint cMaxBodies = 2048;
    constexpr JPH::uint cNumBodyMutexes = 0;
    constexpr JPH::uint cMaxBodyPairs = 4096;
    constexpr JPH::uint cMaxContactConstraints = 4096;

    impl_->physicsSystem->Init(
        cMaxBodies,
        cNumBodyMutexes,
        cMaxBodyPairs,
        cMaxContactConstraints,
        impl_->broadPhaseLayerInterface,
        impl_->objectVsBroadPhaseLayerFilter,
        impl_->objectLayerPairFilter
    );

    impl_->physicsSystem->SetGravity(JPH::Vec3(0.0f, 0.0f, scene.pegoGlobal.gravityZ));

    JPH::BodyInterface& bodyInterface = impl_->physicsSystem->GetBodyInterface();
    std::unordered_set<uint32_t> sensorBodyIds;

    // Pass 1: Create Rigid Bodies, Triggers (Sensors), and Soft Bodies
    for (auto& obj : scene.objects) {
        obj.physicsBodyId = JPH::BodyID::cInvalidBodyID;
        obj.softBodyDeformedVertices.clear();
        obj.trigger.activeOverlapCount = 0;
        obj.trigger.lastEnteredName.clear();

        if (obj.shape == ShapeType::Trigger) {
            obj.physicsEnabled = true;
            obj.pegoType = PegoPhysicsType::Static;
            obj.motion = MotionType::Static;
        } else if (obj.shape == ShapeType::Light || obj.shape == ShapeType::Audio ||
                   obj.shape == ShapeType::Curve || obj.shape == ShapeType::Empty ||
                   obj.shape == ShapeType::Fluid) {
            continue;
        } else if (!obj.physicsEnabled || obj.pegoType == PegoPhysicsType::None) {
            continue;
        }

        obj.position = obj.initialPosition;
        obj.rotation = glm::normalize(obj.initialRotation);

        if (obj.shape == ShapeType::Character) {
            const float charRadius = std::clamp(
                std::max(obj.halfExtents.x * std::abs(obj.scale.x), obj.halfExtents.y * std::abs(obj.scale.y)),
                0.38f,
                0.55f
            );
            const float charHeight = std::clamp(2.0f * obj.halfExtents.z * std::abs(obj.scale.z), 1.20f, 3.00f);
            JPH::ShapeRefC standShape = MakeCharacterCapsuleZUp(charRadius, charHeight);
            JPH::ShapeRefC crouchShape = MakeCharacterCapsuleZUp(charRadius, std::max(0.90f, charHeight * 0.62f));
            if (standShape && crouchShape) {
                JPH::Ref<JPH::CharacterVirtualSettings> settings = new JPH::CharacterVirtualSettings();
                settings->mUp = JPH::Vec3::sAxisZ();
                settings->mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisZ(), -charRadius);
                settings->mMaxSlopeAngle = JPH::DegreesToRadians(50.0f);
                settings->mEnhancedInternalEdgeRemoval = true;
                settings->mCharacterPadding = 0.04f;
                settings->mPredictiveContactDistance = 0.14f;
                settings->mMass = metric::SanitizeMassKg(obj.material.massKg > 1.0f ? obj.material.massKg : 72.0f);
                settings->mMaxStrength = 180.0f;
                settings->mShape = standShape;
                settings->mInnerBodyShape = standShape;
                settings->mInnerBodyLayer = Layers::kMoving;

                JPH::Ref<JPH::CharacterVirtual> cv = new JPH::CharacterVirtual(
                    settings,
                    JPH::RVec3(obj.initialPosition.x, obj.initialPosition.y, obj.initialPosition.z),
                    JPH::Quat::sIdentity(),
                    obj.id,
                    impl_->physicsSystem.get()
                );
                const JPH::BodyID innerId = cv->GetInnerBodyID();
                if (!innerId.IsInvalid()) {
                    const uint32_t rawId = innerId.GetIndexAndSequenceNumber();
                    obj.physicsBodyId = rawId;
                    impl_->bodyIdToObjId[rawId] = obj.id;
                }
                CharacterControllerRuntime rt;
                rt.objectId = obj.id;
                rt.controller = cv;
                rt.standingShape = standShape;
                rt.crouchingShape = crouchShape;
                rt.state.hasCharacter = true;
                rt.state.grounded = true;
                impl_->characters[obj.id] = std::move(rt);
                ++bodyCount_;
            }
            continue;
        }

        if (obj.pegoType == PegoPhysicsType::SoftBody) {
            std::vector<glm::vec3> softVerts;
            std::vector<uint32_t> softIndices;
            if (obj.shape == ShapeType::Mesh) {
                if (const MeshAsset* asset = scene.FindMeshAsset(obj.meshAssetId)) {
                    BuildWeldedSoftMeshFromAsset(*asset, obj.scale, softVerts, softIndices);
                }
            }
            if (softVerts.empty() || softIndices.size() < 3) {
                const glm::vec3 hx = metric::SanitizeBoxHalfExtents(obj.halfExtents * glm::abs(obj.scale));
                BuildSubdividedSoftBox(hx, 3, softVerts, softIndices);
            }

            if (!softVerts.empty() && softIndices.size() >= 3) {
                JPH::Ref<JPH::SoftBodySharedSettings> shared = new JPH::SoftBodySharedSettings();
                float maxZ = -1e9f;
                for (const auto& p : softVerts) maxZ = std::max(maxZ, p.z);

                shared->mVertices.reserve(softVerts.size());
                for (const auto& p : softVerts) {
                    const float invMass = (obj.softBody.fixTopEdge && p.z >= maxZ - 0.05f) ? 0.0f : 1.0f;
                    shared->mVertices.emplace_back(JPH::Float3(p.x, p.y, p.z), JPH::Float3(0, 0, 0), invMass);
                }
                for (size_t i = 0; i + 2 < softIndices.size(); i += 3) {
                    JPH::SoftBodySharedSettings::Face face(softIndices[i], softIndices[i + 1], softIndices[i + 2]);
                    if (!face.IsDegenerate()) shared->AddFace(face);
                }
                shared->mVertexRadius = std::clamp(obj.softBody.vertexRadius, 0.005f, 0.15f);

                const float comp = std::clamp(obj.softBody.stiffness, 1e-6f, 0.25f);
                JPH::SoftBodySharedSettings::VertexAttributes va(
                    comp, comp * 1.5f, comp * 3.0f,
                    obj.softBody.fixTopEdge ? JPH::SoftBodySharedSettings::ELRAType::EuclideanDistance : JPH::SoftBodySharedSettings::ELRAType::None
                );
                shared->CreateConstraints(&va, 1, JPH::SoftBodySharedSettings::EBendType::Distance);
                shared->Optimize();

                JPH::SoftBodyCreationSettings sbSettings(
                    shared,
                    JPH::RVec3(obj.initialPosition.x, obj.initialPosition.y, obj.initialPosition.z),
                    ToJoltQuat(obj.initialRotation),
                    Layers::kMoving
                );
                sbSettings.mNumIterations = static_cast<JPH::uint32>(std::clamp(obj.softBody.numIterations, 1, 20));
                sbSettings.mPressure = std::max(obj.softBody.pressure, 0.0f);
                sbSettings.mFriction = metric::SanitizeFriction(obj.softBody.friction);
                sbSettings.mLinearDamping = std::clamp(obj.softBody.damping, 0.0f, 1.0f);
                sbSettings.mGravityFactor = obj.material.gravityFactor;
                sbSettings.mMakeRotationIdentity = true;

                const JPH::BodyID sbId = bodyInterface.CreateAndAddSoftBody(sbSettings, JPH::EActivation::Activate);
                if (!sbId.IsInvalid()) {
                    const uint32_t rawId = sbId.GetIndexAndSequenceNumber();
                    obj.physicsBodyId = rawId;
                    impl_->bodyIdToObjId[rawId] = obj.id;
                    impl_->softBodies[obj.id] = SoftBodyRuntimeData{obj.id, std::move(softIndices)};
                    ++bodyCount_;
                }
            }
            continue;
        }

        const JPH::ShapeRefC shape = CreateJoltShape(scene, obj);
        if (!shape) continue;

        obj.SyncMotionFromPegoType();
        JPH::EMotionType joltMotion = JPH::EMotionType::Dynamic;
        JPH::ObjectLayer layer = Layers::kMoving;
        JPH::EActivation activation = JPH::EActivation::Activate;

        if (obj.motion == MotionType::Static) {
            joltMotion = JPH::EMotionType::Static;
            layer = Layers::kNonMoving;
            activation = JPH::EActivation::DontActivate;
        } else if (obj.motion == MotionType::Kinematic) {
            joltMotion = JPH::EMotionType::Kinematic;
            layer = Layers::kMoving;
            activation = JPH::EActivation::Activate;
        }

        JPH::BodyCreationSettings settings(
            shape,
            JPH::RVec3(obj.initialPosition.x, obj.initialPosition.y, obj.initialPosition.z),
            ToJoltQuat(obj.initialRotation),
            joltMotion,
            layer
        );

        if (obj.shape == ShapeType::Trigger || obj.pegoType == PegoPhysicsType::WaterVolume) {
            settings.mIsSensor = true;
            settings.mCollideKinematicVsNonDynamic = true;
        } else {
            settings.mFriction = metric::SanitizeFriction(obj.material.friction);
            settings.mRestitution = metric::SanitizeRestitution(obj.material.restitution);
            settings.mLinearDamping = std::clamp(obj.material.linearDamping, 0.0f, 1.0f);
            settings.mAngularDamping = std::clamp(obj.material.angularDamping, 0.0f, 1.0f);
            settings.mGravityFactor = obj.material.gravityFactor;

            if (joltMotion == JPH::EMotionType::Dynamic) {
                settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
                settings.mMassPropertiesOverride.mMass = metric::SanitizeMassKg(obj.material.massKg);
                settings.mLinearVelocity = ToJoltVec(obj.initialLinearVelocity);
                settings.mAngularVelocity = ToJoltVec(obj.initialAngularVelocity);
            }
        }

        const JPH::BodyID bodyId = bodyInterface.CreateAndAddBody(settings, activation);
        if (!bodyId.IsInvalid()) {
            const uint32_t rawId = bodyId.GetIndexAndSequenceNumber();
            obj.physicsBodyId = rawId;
            impl_->bodyIdToObjId[rawId] = obj.id;
            if (obj.shape == ShapeType::Trigger || obj.pegoType == PegoPhysicsType::WaterVolume) {
                sensorBodyIds.insert(rawId);
            }
            ++bodyCount_;
        }
    }

    impl_->contactListener.SetSensorBodyIds(sensorBodyIds);
    impl_->physicsSystem->SetContactListener(&impl_->contactListener);

    // Pass 2: Build Constraints + Jolt Motors for ConstraintMotor objects
    auto& lockIface = impl_->physicsSystem->GetBodyLockInterface();
    for (const auto& obj : scene.objects) {
        if (obj.pegoType != PegoPhysicsType::ConstraintMotor ||
            obj.physicsBodyId == JPH::BodyID::cInvalidBodyID) {
            continue;
        }

        const JPH::BodyID id2(obj.physicsBodyId);
        JPH::Body* body2 = nullptr;
        {
            JPH::BodyLockWrite lock2(lockIface, id2);
            if (lock2.Succeeded()) body2 = &lock2.GetBody();
        }
        if (!body2) continue;

        JPH::Body* body1 = &JPH::Body::sFixedToWorld;
        if (obj.physicsJoint.connectedObjectId != 0) {
            if (const SceneObject* target = scene.FindById(obj.physicsJoint.connectedObjectId)) {
                if (target->physicsBodyId != JPH::BodyID::cInvalidBodyID && target->id != obj.id) {
                    JPH::BodyLockWrite lock1(lockIface, JPH::BodyID(target->physicsBodyId));
                    if (lock1.Succeeded()) body1 = &lock1.GetBody();
                }
            }
        }

        const glm::vec3 worldPivot = obj.initialPosition + obj.physicsJoint.anchorOffset;
        const JPH::RVec3 jPivot(worldPivot.x, worldPivot.y, worldPivot.z);
        const JPH::Vec3 jAxis = AxisVecFromIndex(obj.physicsJoint.axisIndex);
        const JPH::Vec3 jNorm = PerpNormalFromIndex(obj.physicsJoint.axisIndex);
        JPH::TwoBodyConstraint* constraint = nullptr;

        switch (obj.physicsJoint.type) {
        case PhysicsJointType::Fixed: {
            JPH::Ref<JPH::FixedConstraintSettings> s = new JPH::FixedConstraintSettings();
            s->mSpace = JPH::EConstraintSpace::WorldSpace;
            s->mAutoDetectPoint = true;
            constraint = s->Create(*body1, *body2);
            break;
        }
        case PhysicsJointType::Point: {
            JPH::Ref<JPH::PointConstraintSettings> s = new JPH::PointConstraintSettings();
            s->mSpace = JPH::EConstraintSpace::WorldSpace;
            s->mPoint1 = jPivot;
            s->mPoint2 = jPivot;
            constraint = s->Create(*body1, *body2);
            break;
        }
        case PhysicsJointType::Distance: {
            JPH::Ref<JPH::DistanceConstraintSettings> s = new JPH::DistanceConstraintSettings();
            s->mSpace = JPH::EConstraintSpace::WorldSpace;
            s->mPoint1 = (body1 == &JPH::Body::sFixedToWorld) ? jPivot : body1->GetCenterOfMassPosition();
            s->mPoint2 = body2->GetCenterOfMassPosition();
            if (obj.physicsJoint.useLimits) {
                s->mMinDistance = std::max(0.05f, obj.physicsJoint.limitMin);
                s->mMaxDistance = std::max(s->mMinDistance, obj.physicsJoint.limitMax);
            }
            constraint = s->Create(*body1, *body2);
            break;
        }
        case PhysicsJointType::Cone: {
            JPH::Ref<JPH::ConeConstraintSettings> s = new JPH::ConeConstraintSettings();
            s->mSpace = JPH::EConstraintSpace::WorldSpace;
            s->mPoint1 = jPivot;
            s->mPoint2 = jPivot;
            s->mTwistAxis1 = jAxis;
            s->mTwistAxis2 = jAxis;
            s->mHalfConeAngle = std::clamp(std::abs(obj.physicsJoint.limitMax), 0.05f, 3.0f);
            constraint = s->Create(*body1, *body2);
            break;
        }
        case PhysicsJointType::Hinge: {
            JPH::Ref<JPH::HingeConstraintSettings> s = new JPH::HingeConstraintSettings();
            s->mSpace = JPH::EConstraintSpace::WorldSpace;
            s->mPoint1 = jPivot;
            s->mPoint2 = jPivot;
            s->mHingeAxis1 = jAxis;
            s->mHingeAxis2 = jAxis;
            s->mNormalAxis1 = jNorm;
            s->mNormalAxis2 = jNorm;
            if (obj.physicsJoint.useLimits) {
                s->mLimitsMin = std::clamp(obj.physicsJoint.limitMin, -JPH::JPH_PI, 0.0f);
                s->mLimitsMax = std::clamp(obj.physicsJoint.limitMax, 0.0f, JPH::JPH_PI);
            }
            const float fMax = std::max(obj.physicsJoint.motorMaxForce, 1.0f);
            s->mMotorSettings = JPH::MotorSettings(2.0f, 1.0f, fMax, fMax);
            auto* hinge = static_cast<JPH::HingeConstraint*>(s->Create(*body1, *body2));
            if (hinge) {
                if (obj.physicsJoint.motorMode == JointMotorMode::Velocity) {
                    hinge->SetMotorState(JPH::EMotorState::Velocity);
                    hinge->SetTargetAngularVelocity(obj.physicsJoint.motorTarget);
                } else if (obj.physicsJoint.motorMode == JointMotorMode::Position) {
                    hinge->SetMotorState(JPH::EMotorState::Position);
                    hinge->SetTargetAngle(obj.physicsJoint.motorTarget);
                } else {
                    hinge->SetMotorState(JPH::EMotorState::Off);
                }
                constraint = hinge;
            }
            break;
        }
        case PhysicsJointType::Slider: {
            JPH::Ref<JPH::SliderConstraintSettings> s = new JPH::SliderConstraintSettings();
            s->mSpace = JPH::EConstraintSpace::WorldSpace;
            s->mAutoDetectPoint = true;
            s->mSliderAxis1 = jAxis;
            s->mSliderAxis2 = jAxis;
            s->mNormalAxis1 = jNorm;
            s->mNormalAxis2 = jNorm;
            if (obj.physicsJoint.useLimits) {
                s->mLimitsMin = std::min(obj.physicsJoint.limitMin, 0.0f);
                s->mLimitsMax = std::max(obj.physicsJoint.limitMax, 0.0f);
            }
            const float fMax = std::max(obj.physicsJoint.motorMaxForce, 1.0f);
            s->mMotorSettings = JPH::MotorSettings(2.0f, 1.0f, fMax, fMax);
            auto* slider = static_cast<JPH::SliderConstraint*>(s->Create(*body1, *body2));
            if (slider) {
                if (obj.physicsJoint.motorMode == JointMotorMode::Velocity) {
                    slider->SetMotorState(JPH::EMotorState::Velocity);
                    slider->SetTargetVelocity(obj.physicsJoint.motorTarget);
                } else if (obj.physicsJoint.motorMode == JointMotorMode::Position) {
                    slider->SetMotorState(JPH::EMotorState::Position);
                    slider->SetTargetPosition(obj.physicsJoint.motorTarget);
                } else {
                    slider->SetMotorState(JPH::EMotorState::Off);
                }
                constraint = slider;
            }
            break;
        }
        }

        if (constraint) {
            impl_->physicsSystem->AddConstraint(constraint);
        }
    }

    impl_->physicsSystem->OptimizeBroadPhase();
    return true;
}

void PhysicsWorld::Step(Scene& scene, float deltaTimeSeconds) {
    if (!impl_->physicsSystem || scene.objects.empty() || !scene.pegoGlobal.simulationActive) {
        return;
    }

    impl_->physicsSystem->SetGravity(JPH::Vec3(0.0f, 0.0f, scene.pegoGlobal.gravityZ));

    constexpr float kFixedStep = 1.0f / 60.0f;
    const float clampedDt = std::clamp(deltaTimeSeconds, 0.0f, 0.1f);
    accumulator_ += clampedDt;

    JPH::BodyInterface& bodyInterface = impl_->physicsSystem->GetBodyInterface();
    const int substeps = std::clamp(scene.pegoGlobal.solverSubsteps, 1, 8);

    auto hasSceneAnim = [](const SceneObject& o) {
        return !o.animationChannels.empty() || !o.drivers.empty() ||
               !o.constraints.empty() || o.parentId != 0;
    };

    // Keep Static colliders that have timeline/constraint/driver animations synced to their animated pose
    for (const auto& obj : scene.objects) {
        if (obj.motion == MotionType::Static && obj.physicsEnabled &&
            obj.physicsBodyId != JPH::BodyID::cInvalidBodyID && hasSceneAnim(obj)) {
            bodyInterface.SetPositionAndRotation(
                JPH::BodyID(obj.physicsBodyId),
                JPH::RVec3(obj.position.x, obj.position.y, obj.position.z),
                ToJoltQuat(obj.rotation),
                JPH::EActivation::DontActivate
            );
        }
    }

    while (accumulator_ >= kFixedStep) {
        simulationTime_ += kFixedStep;

        for (const auto& obj : scene.objects) {
            if (obj.motion != MotionType::Kinematic || obj.physicsBodyId == JPH::BodyID::cInvalidBodyID) {
                continue;
            }
            const JPH::BodyID id(obj.physicsBodyId);
            if (obj.kinematicBehavior == KinematicBehavior::None) {
                if (hasSceneAnim(obj)) {
                    bodyInterface.MoveKinematic(
                        id,
                        JPH::RVec3(obj.position.x, obj.position.y, obj.position.z),
                        ToJoltQuat(obj.rotation),
                        kFixedStep
                    );
                }
                continue;
            }

            const float t = static_cast<float>(simulationTime_);
            glm::vec3 targetPos = obj.initialPosition;
            glm::quat targetRot = obj.initialRotation;

            switch (obj.kinematicBehavior) {
            case KinematicBehavior::SpinZ: {
                const float angle = obj.kinematicSpeed * t;
                targetRot = glm::normalize(glm::angleAxis(angle, glm::vec3(0.0f, 0.0f, 1.0f)) * obj.initialRotation);
                break;
            }
            case KinematicBehavior::OscillateX:
                targetPos.x += std::sin(obj.kinematicSpeed * t) * obj.kinematicAmplitude;
                break;
            case KinematicBehavior::OscillateY:
                targetPos.y += std::sin(obj.kinematicSpeed * t) * obj.kinematicAmplitude;
                break;
            case KinematicBehavior::OscillateZ:
                targetPos.z += std::sin(obj.kinematicSpeed * t) * obj.kinematicAmplitude;
                break;
            case KinematicBehavior::None:
                break;
            }

            bodyInterface.MoveKinematic(
                id,
                JPH::RVec3(targetPos.x, targetPos.y, targetPos.z),
                ToJoltQuat(targetRot),
                kFixedStep
            );
        }

        // Apply Jolt Water Buoyancy & Fluid Drag to dynamic rigid bodies submerged in WaterVolume boxes
        for (const auto& waterObj : scene.objects) {
            if (waterObj.pegoType != PegoPhysicsType::WaterVolume) continue;
            const float surfZ = WaterSurfaceWorldZ(waterObj);
            const JPH::RVec3 surfPos(waterObj.position.x, waterObj.position.y, surfZ);
            const JPH::Vec3 surfNorm = JPH::Vec3::sAxisZ();
            const JPH::Vec3 fluidVel = ToJoltVec(waterObj.water.fluidVelocity);
            const JPH::Vec3 gravity(0.0f, 0.0f, scene.pegoGlobal.gravityZ);

            for (const auto& bodyObj : scene.objects) {
                if (!bodyObj.physicsEnabled || bodyObj.motion != MotionType::Dynamic ||
                    bodyObj.pegoType == PegoPhysicsType::SoftBody ||
                    bodyObj.shape == ShapeType::Character ||
                    bodyObj.physicsBodyId == JPH::BodyID::cInvalidBodyID) {
                    continue;
                }
                const JPH::BodyID bid(bodyObj.physicsBodyId);
                const glm::vec3 comPos = ToGlmVec(bodyInterface.GetCenterOfMassPosition(bid));
                if (IsPointInsideBoxVolume(comPos, waterObj, 0.0f, 0.35f) && comPos.z < surfZ + 0.65f) {
                    const float effBuoyancy = std::max(0.05f, bodyObj.material.waterBuoyancyScale) * waterObj.water.buoyancy;
                    bodyInterface.ApplyBuoyancyImpulse(
                        bid,
                        surfPos,
                        surfNorm,
                        effBuoyancy,
                        waterObj.water.linearDrag,
                        waterObj.water.angularDrag,
                        fluidVel,
                        gravity,
                        kFixedStep
                    );
                }
            }
        }

        impl_->physicsSystem->Update(
            kFixedStep,
            substeps,
            impl_->tempAllocator.get(),
            impl_->jobSystem.get()
        );

        accumulator_ -= kFixedStep;
    }

    // Process Trigger Volume events safely on main physics thread
    std::vector<std::pair<uint32_t, uint32_t>> entered, exited, active;
    impl_->contactListener.Snapshot(entered, exited, active);

    auto findObjByBody = [&](uint32_t bodyRaw) -> SceneObject* {
        auto it = impl_->bodyIdToObjId.find(bodyRaw);
        return (it != impl_->bodyIdToObjId.end()) ? scene.FindById(it->second) : nullptr;
    };

    for (auto& obj : scene.objects) {
        if (obj.shape == ShapeType::Trigger) {
            obj.trigger.activeOverlapCount = 0;
        }
    }
    for (const auto& [sensorRaw, otherRaw] : active) {
        SceneObject* trig = findObjByBody(sensorRaw);
        SceneObject* other = findObjByBody(otherRaw);
        if (!trig || !other) continue;
        trig->trigger.activeOverlapCount++;
        if (trig->trigger.action == TriggerActionType::ZeroGravityZone &&
            other->pegoType != PegoPhysicsType::SoftBody &&
            other->motion == MotionType::Dynamic) {
            bodyInterface.SetGravityFactor(JPH::BodyID(otherRaw), 0.0f);
        }
    }
    for (const auto& [sensorRaw, otherRaw] : exited) {
        SceneObject* trig = findObjByBody(sensorRaw);
        SceneObject* other = findObjByBody(otherRaw);
        if (trig && other && trig->trigger.action == TriggerActionType::ZeroGravityZone) {
            bodyInterface.SetGravityFactor(JPH::BodyID(otherRaw), other->material.gravityFactor);
        }
    }
    for (const auto& [sensorRaw, otherRaw] : entered) {
        SceneObject* trig = findObjByBody(sensorRaw);
        SceneObject* other = findObjByBody(otherRaw);
        if (!trig || !other) continue;
        trig->trigger.lastEnteredName = other->name;

        if (trig->trigger.action == TriggerActionType::ImpulseUp && other->motion == MotionType::Dynamic) {
            const JPH::BodyID oid(otherRaw);
            JPH::Vec3 vel = bodyInterface.GetLinearVelocity(oid);
            vel.SetZ(std::max(vel.GetZ(), trig->trigger.strength));
            bodyInterface.SetLinearVelocity(oid, vel);
        } else if (trig->trigger.action == TriggerActionType::TeleportToStart && other->motion == MotionType::Dynamic) {
            const JPH::BodyID oid(otherRaw);
            bodyInterface.SetPositionAndRotation(
                oid,
                JPH::RVec3(other->initialPosition.x, other->initialPosition.y, other->initialPosition.z),
                ToJoltQuat(other->initialRotation),
                JPH::EActivation::Activate
            );
            bodyInterface.SetLinearVelocity(oid, JPH::Vec3::sZero());
            bodyInterface.SetAngularVelocity(oid, JPH::Vec3::sZero());
        } else if (trig->trigger.action == TriggerActionType::TriggerAudio && trig->trigger.targetAudioObjectId != 0) {
            impl_->triggeredAudioQueue.push_back(trig->trigger.targetAudioObjectId);
        }
    }

    // Sync active transforms & SoftBody deformed meshes back to OGE scene objects
    auto& lockIface = impl_->physicsSystem->GetBodyLockInterface();
    for (auto& obj : scene.objects) {
        if (obj.shape == ShapeType::Character) {
            continue; // CharacterVirtual handles its transform in StepCharacter
        }
        if (!obj.physicsEnabled || obj.motion == MotionType::Static || obj.physicsBodyId == JPH::BodyID::cInvalidBodyID) {
            continue;
        }
        if (obj.motion == MotionType::Kinematic &&
            obj.kinematicBehavior == KinematicBehavior::None &&
            hasSceneAnim(obj)) {
            // Preserve the timeline/constraint-evaluated transform on animated Kinematic objects
            bodyInterface.SetPositionAndRotation(
                JPH::BodyID(obj.physicsBodyId),
                JPH::RVec3(obj.position.x, obj.position.y, obj.position.z),
                ToJoltQuat(obj.rotation),
                JPH::EActivation::Activate
            );
            continue;
        }
        const JPH::BodyID id(obj.physicsBodyId);
        obj.position = ToGlmVec(bodyInterface.GetPosition(id));
        obj.rotation = ToGlmQuat(bodyInterface.GetRotation(id));

        if (obj.pegoType == PegoPhysicsType::SoftBody) {
            auto sbIt = impl_->softBodies.find(obj.id);
            if (sbIt != impl_->softBodies.end()) {
                JPH::BodyLockRead lock(lockIface, id);
                if (lock.Succeeded()) {
                    const auto* sbProps = static_cast<const JPH::SoftBodyMotionProperties*>(lock.GetBody().GetMotionProperties());
                    const auto& sbVerts = sbProps->GetVertices();
                    const auto& indices = sbIt->second.faceTriIndices;
                    obj.softBodyDeformedVertices.resize(indices.size());
                    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
                        const JPH::Vec3& p0j = sbVerts[indices[i]].mPosition;
                        const JPH::Vec3& p1j = sbVerts[indices[i + 1]].mPosition;
                        const JPH::Vec3& p2j = sbVerts[indices[i + 2]].mPosition;
                        const glm::vec3 p0(p0j.GetX(), p0j.GetY(), p0j.GetZ());
                        const glm::vec3 p1(p1j.GetX(), p1j.GetY(), p1j.GetZ());
                        const glm::vec3 p2(p2j.GetX(), p2j.GetY(), p2j.GetZ());
                        glm::vec3 n = glm::cross(p1 - p0, p2 - p0);
                        const float len = glm::length(n);
                        n = (len > 1e-6f) ? (n / len) : glm::vec3(0.0f, 0.0f, 1.0f);
                        obj.softBodyDeformedVertices[i + 0] = {p0, n};
                        obj.softBodyDeformedVertices[i + 1] = {p1, n};
                        obj.softBodyDeformedVertices[i + 2] = {p2, n};
                    }
                }
            }
        }
    }
}

void PhysicsWorld::StepCharacter(
    Scene& scene,
    SceneObject& charObj,
    const glm::vec3& desiredVelocityXY,
    bool jumpRequested,
    float jumpSpeed,
    bool crouched,
    float maxStepHeight,
    float deltaTimeSeconds
) {
    if (!impl_ || !impl_->physicsSystem || !scene.pegoGlobal.simulationActive) {
        return;
    }
    auto it = impl_->characters.find(charObj.id);
    if (it == impl_->characters.end() || !it->second.controller) {
        return;
    }

    CharacterControllerRuntime& rt = it->second;
    const float dt = std::clamp(deltaTimeSeconds, 1e-4f, 0.05f);
    const JPH::DefaultBroadPhaseLayerFilter bpFilter(impl_->objectVsBroadPhaseLayerFilter, Layers::kMoving);
    const JPH::DefaultObjectLayerFilter objFilter(impl_->objectLayerPairFilter, Layers::kMoving);
    const uint32_t innerRaw = rt.controller->GetInnerBodyID().GetIndexAndSequenceNumber();
    const IgnoreBodyAndSensorsFilter bodyFilter(innerRaw);
    const JPH::ShapeFilter shapeFilter;

    // 1. Crouch capsule switching (anti-ceiling clip via SetShape penetration check)
    if (crouched != rt.isCrouched) {
        const JPH::Shape* targetShape = crouched ? rt.crouchingShape.GetPtr() : rt.standingShape.GetPtr();
        if (rt.controller->SetShape(targetShape, 0.03f, bpFilter, objFilter, bodyFilter, shapeFilter, *impl_->tempAllocator)) {
            rt.controller->SetInnerBodyShape(targetShape);
            rt.isCrouched = crouched;
        }
    }

    // 2. Check water immersion (Box de Nado OR PEGO WaterVolume) & Trigger volume overlaps
    glm::vec3 charPos = ToGlmVec(rt.controller->GetPosition());
    const glm::vec3 chestProbe = charPos + glm::vec3(0.0f, 0.0f, 1.05f);
    bool inWater = false;
    float waterSurfaceZ = 0.0f;

    std::unordered_set<uint64_t> activePairs;
    for (auto& obj : scene.objects) {
        if (obj.pegoType == PegoPhysicsType::WaterVolume) {
            if (IsPointInsideBoxVolume(chestProbe, obj, 0.08f, 0.35f)) {
                const float surfZ = WaterSurfaceWorldZ(obj);
                if (charPos.z + 0.90f < surfZ + 0.25f) {
                    inWater = true;
                    waterSurfaceZ = std::max(waterSurfaceZ, surfZ);
                }
            }
            continue;
        }
        if (obj.shape != ShapeType::Trigger) continue;

        const bool overlap = IsPointInsideBoxVolume(charPos + glm::vec3(0.0f, 0.0f, 0.85f), obj, 0.25f, 0.25f);
        if (!overlap) continue;

        obj.trigger.activeOverlapCount++;
        obj.trigger.lastEnteredName = charObj.name;
        const uint64_t pairKey = (static_cast<uint64_t>(charObj.id) << 32) | obj.id;
        activePairs.insert(pairKey);
        const bool justEntered = (impl_->prevCharacterTriggerOverlaps.find(pairKey) == impl_->prevCharacterTriggerOverlaps.end());

        if (obj.trigger.action == TriggerActionType::WaterSwimVolume) {
            const float surfZ = WaterSurfaceWorldZ(obj);
            if (charPos.z + 0.85f < surfZ + 0.30f) {
                inWater = true;
                waterSurfaceZ = std::max(waterSurfaceZ, surfZ);
            }
        } else if (justEntered) {
            if (obj.trigger.action == TriggerActionType::ImpulseUp) {
                JPH::Vec3 curV = rt.controller->GetLinearVelocity();
                curV.SetZ(std::max(curV.GetZ(), obj.trigger.strength));
                rt.controller->SetLinearVelocity(curV);
            } else if (obj.trigger.action == TriggerActionType::TeleportToStart) {
                rt.controller->SetPosition(JPH::RVec3(charObj.initialPosition.x, charObj.initialPosition.y, charObj.initialPosition.z));
                rt.controller->SetLinearVelocity(JPH::Vec3::sZero());
                rt.controller->RefreshContacts(bpFilter, objFilter, bodyFilter, shapeFilter, *impl_->tempAllocator);
                charPos = charObj.initialPosition;
            } else if (obj.trigger.action == TriggerActionType::TriggerAudio && obj.trigger.targetAudioObjectId != 0) {
                impl_->triggeredAudioQueue.push_back(obj.trigger.targetAudioObjectId);
            }
        }
    }
    impl_->prevCharacterTriggerOverlaps = std::move(activePairs);

    // 3. Velocity integration (Land, Stairs/Slope, Air, and Water Surface Floating)
    rt.controller->UpdateGroundVelocity();
    const JPH::CharacterBase::EGroundState gState = rt.controller->GetGroundState();
    const bool grounded = (gState == JPH::CharacterBase::EGroundState::OnGround);
    const bool steep = (gState == JPH::CharacterBase::EGroundState::OnSteepGround);
    const glm::vec3 groundVel = ToGlmVec(rt.controller->GetGroundVelocity());
    const glm::vec3 prevVel = ToGlmVec(rt.controller->GetLinearVelocity());

    glm::vec3 newVel = desiredVelocityXY;
    const bool hasHorizInput = (glm::length(glm::vec2(desiredVelocityXY.x, desiredVelocityXY.y)) > 0.05f);

    // If stationary on a stair tread corner where capsule edge contacts report OnSteepGround,
    // verify whether flat tread exists right beneath center so we never slide down off stairs alone.
    bool stationarySupportedOnEdge = false;
    if (!inWater && !jumpRequested && !hasHorizInput && (grounded || steep)) {
        if (grounded) {
            stationarySupportedOnEdge = true;
        } else {
            const RaycastHit centerFloor = RaycastScene(
                scene, charPos + glm::vec3(0.0f, 0.0f, 0.25f), glm::vec3(0.0f, 0.0f, -1.0f), 0.36f, charObj.id
            );
            if (centerFloor.hit && centerFloor.normal.z > 0.65f) {
                stationarySupportedOnEdge = true;
            }
        }
    }

    if (grounded || stationarySupportedOnEdge) {
        newVel += glm::vec3(groundVel.x, groundVel.y, 0.0f);
    }

    if (inWater) {
        // Buoyant floating near surface (chest/shoulders at waterSurfaceZ)
        const float targetFeetZ = waterSurfaceZ - 1.32f;
        const float depthError = targetFeetZ - charPos.z;
        float velZ = prevVel.z + (depthError * 14.0f - prevVel.z * 5.2f) * dt;
        if (jumpRequested && charPos.z >= waterSurfaceZ - 1.45f) {
            velZ = std::max(velZ, jumpSpeed * 0.85f);
        }
        newVel.x *= 0.68f;
        newVel.y *= 0.68f;
        newVel.z = std::clamp(velZ, -5.0f, 9.0f);
        rt.state.airtimeSeconds = 0.0f;
    } else if (grounded || stationarySupportedOnEdge) {
        rt.state.airtimeSeconds = 0.0f;
        if (jumpRequested) {
            newVel.z = jumpSpeed;
        } else if (hasHorizInput) {
            newVel.z = std::min(groundVel.z, 0.0f) - 0.35f;
        } else {
            // Stand firmly anchored on stairs, edges, and slopes when stationary (never slide/step down alone)
            newVel.z = groundVel.z;
        }
    } else {
        rt.state.airtimeSeconds += dt;
        newVel.z = prevVel.z + scene.pegoGlobal.gravityZ * dt;
        if (steep && jumpRequested) {
            newVel.z = jumpSpeed * 0.82f;
        }
    }

    // Slope speed cancellation when pushing into overly steep cliff (skip when anchored stationary on stair corner)
    if (steep && !inWater && !stationarySupportedOnEdge) {
        const JPH::Vec3 clampedV = rt.controller->CancelVelocityTowardsSteepSlopes(ToJoltVec(newVel));
        newVel = glm::vec3(clampedV.GetX(), clampedV.GetY(), newVel.z);
    }

    rt.controller->SetLinearVelocity(ToJoltVec(newVel));

    JPH::CharacterVirtual::ExtendedUpdateSettings ext;
    ext.mStickToFloorStepDown = (inWater || jumpRequested || !grounded || !hasHorizInput)
        ? JPH::Vec3::sZero()
        : JPH::Vec3(0.0f, 0.0f, -0.45f);
    ext.mWalkStairsStepUp = inWater
        ? JPH::Vec3::sZero()
        : JPH::Vec3(0.0f, 0.0f, std::clamp(maxStepHeight, 0.05f, 0.65f));
    ext.mWalkStairsMinStepForward = 0.04f;
    ext.mWalkStairsStepForwardTest = 0.22f;
    ext.mWalkStairsCosAngleForwardContact = std::cos(JPH::DegreesToRadians(80.0f));

    rt.controller->ExtendedUpdate(
        dt,
        JPH::Vec3(0.0f, 0.0f, scene.pegoGlobal.gravityZ),
        ext,
        bpFilter,
        objFilter,
        bodyFilter,
        shapeFilter,
        *impl_->tempAllocator
    );

    charObj.position = ToGlmVec(rt.controller->GetPosition());

    const auto postState = rt.controller->GetGroundState();
    rt.state.hasCharacter = true;
    rt.state.grounded = (!inWater && postState == JPH::CharacterBase::EGroundState::OnGround);
    rt.state.onSteepGround = (!inWater && postState == JPH::CharacterBase::EGroundState::OnSteepGround);
    rt.state.inWater = inWater;
    rt.state.waterSurfaceZ = waterSurfaceZ;
    rt.state.groundNormal = rt.controller->IsSupported() ? ToGlmVec(rt.controller->GetGroundNormal()) : glm::vec3(0.0f, 0.0f, 1.0f);
    rt.state.groundVelocity = ToGlmVec(rt.controller->GetGroundVelocity());
    rt.state.linearVelocity = ToGlmVec(rt.controller->GetLinearVelocity());
    rt.state.horizontalSpeed = glm::length(glm::vec2(rt.state.linearVelocity.x, rt.state.linearVelocity.y));
}

PegoCharacterState PhysicsWorld::GetCharacterState(uint32_t objectId) const {
    if (!impl_) return {};
    auto it = impl_->characters.find(objectId);
    return (it != impl_->characters.end()) ? it->second.state : PegoCharacterState{};
}

RaycastHit PhysicsWorld::RaycastScene(
    const Scene& scene,
    const glm::vec3& origin,
    const glm::vec3& dir,
    float maxDistance,
    uint32_t ignoreObjectId
) const {
    RaycastHit out;
    const float dLen = glm::length(dir);
    if (dLen < 1e-6f || maxDistance <= 1e-4f) {
        return out;
    }
    const glm::vec3 dirN = dir / dLen;

    if (impl_ && impl_->physicsSystem) {
        uint32_t ignoreRaw = JPH::BodyID::cInvalidBodyID;
        if (ignoreObjectId != 0) {
            if (const SceneObject* ign = scene.FindById(ignoreObjectId)) {
                ignoreRaw = ign->physicsBodyId;
            }
        }
        const JPH::RRayCast ray(
            JPH::RVec3(origin.x, origin.y, origin.z),
            JPH::Vec3(dirN.x * maxDistance, dirN.y * maxDistance, dirN.z * maxDistance)
        );
        JPH::RayCastResult hit;
        const IgnoreBodyAndSensorsFilter filter(ignoreRaw);
        if (impl_->physicsSystem->GetNarrowPhaseQuery().CastRay(ray, hit, {}, {}, filter)) {
            out.hit = true;
            out.fraction = hit.mFraction;
            out.distance = hit.mFraction * maxDistance;
            out.position = origin + dirN * out.distance;

            auto& lockIface = impl_->physicsSystem->GetBodyLockInterface();
            JPH::BodyLockRead lock(lockIface, hit.mBodyID);
            if (lock.Succeeded()) {
                const JPH::Vec3 n = lock.GetBody().GetWorldSpaceSurfaceNormal(
                    hit.mSubShapeID2,
                    JPH::RVec3(out.position.x, out.position.y, out.position.z)
                );
                out.normal = ToGlmVec(n);
            }
            const auto oit = impl_->bodyIdToObjId.find(hit.mBodyID.GetIndexAndSequenceNumber());
            if (oit != impl_->bodyIdToObjId.end()) {
                out.objectId = oit->second;
            }
            return out;
        }
        return out;
    }

    // Fallback analytical OBB raycast if Jolt PhysicsSystem is not yet built
    float bestT = maxDistance;
    for (const auto& obj : scene.objects) {
        if (obj.id == ignoreObjectId) continue;
        if (obj.shape == ShapeType::Trigger || obj.shape == ShapeType::Light ||
            obj.shape == ShapeType::Audio || obj.shape == ShapeType::Curve ||
            obj.shape == ShapeType::Empty || obj.pegoType == PegoPhysicsType::WaterVolume) {
            continue;
        }
        const glm::quat invRot = glm::inverse(glm::normalize(obj.rotation));
        const glm::vec3 ro = invRot * (origin - obj.position);
        const glm::vec3 rd = invRot * dirN;
        const glm::vec3 hx = glm::abs(obj.halfExtents * obj.scale);
        float tMin = 0.0f;
        float tMax = bestT;
        int hitAxis = -1;
        float hitSign = 1.0f;
        bool miss = false;
        for (int a = 0; a < 3; ++a) {
            if (std::abs(rd[a]) < 1e-6f) {
                if (ro[a] < -hx[a] || ro[a] > hx[a]) { miss = true; break; }
            } else {
                const float invD = 1.0f / rd[a];
                float t0 = (-hx[a] - ro[a]) * invD;
                float t1 = (hx[a] - ro[a]) * invD;
                float s = -1.0f;
                if (t0 > t1) { std::swap(t0, t1); s = 1.0f; }
                if (t0 > tMin) { tMin = t0; hitAxis = a; hitSign = s; }
                tMax = std::min(tMax, t1);
                if (tMin > tMax) { miss = true; break; }
            }
        }
        if (!miss && hitAxis >= 0 && tMin > 0.0f && tMin < bestT) {
            bestT = tMin;
            out.hit = true;
            out.distance = tMin;
            out.fraction = tMin / maxDistance;
            out.position = origin + dirN * tMin;
            glm::vec3 ln(0.0f);
            ln[hitAxis] = hitSign;
            out.normal = glm::normalize(obj.rotation) * ln;
            out.objectId = obj.id;
        }
    }
    return out;
}

} // namespace oge
