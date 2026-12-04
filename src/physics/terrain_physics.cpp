#include "physics/terrain_physics.hpp"

#include "procgen/city_world.hpp"

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>

#include <algorithm>
#include <chrono>
#include <cmath>

JPH_SUPPRESS_WARNINGS

namespace oge {

namespace {

uint64_t ChunkKey(int x, int y) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) | static_cast<uint32_t>(y);
}

int ChunkOf(float v) {
    return static_cast<int>(std::floor(v / kTerrainChunk));
}

/// Ground (same triangles as the drawn tile), trunks, rocks and bridges. Local to the chunk corner.
JPH::ShapeRefC BuildChunkShape(const std::shared_ptr<TerrainWorld>& world, int ix, int iy) {
    const auto tile = world->Chunk(ix, iy, true);
    const auto cell = world->ChunkObjects(ix, iy, true);
    const glm::vec3 origin(tile->origin, 0.0f);

    constexpr uint32_t n = kTerrainQuads, w = n + 1;
    JPH::VertexList verts;
    verts.reserve(w * w);
    for (uint32_t i = 0; i < w * w; ++i) {
        const glm::vec3 p = tile->vertices[i].pos - origin;
        verts.push_back(JPH::Float3(p.x, p.y, p.z));
    }
    JPH::IndexedTriangleList tris;
    tris.reserve(n * n * 2);
    for (uint32_t y = 0; y < n; ++y) {
        for (uint32_t x = 0; x < n; ++x) {
            const uint32_t a = y * w + x;
            tris.push_back(JPH::IndexedTriangle(a, a + 1, a + w + 1, 0));
            tris.push_back(JPH::IndexedTriangle(a, a + w + 1, a + w, 0));
        }
    }
    JPH::MeshShapeSettings mesh(std::move(verts), std::move(tris));
    const auto ground = mesh.Create();
    if (!ground.IsValid()) return nullptr;

    JPH::StaticCompoundShapeSettings compound;
    compound.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), ground.Get());
    int parts = 0;
    auto add = [&](const JPH::ShapeSettings& s, const glm::vec3& p, const JPH::Quat& q) {
        const auto r = s.Create();
        if (!r.IsValid()) return;
        compound.AddShape(JPH::Vec3(p.x - origin.x, p.y - origin.y, p.z), q, r.Get());
        ++parts;
    };
    const JPH::Quat upright = JPH::Quat::sRotation(JPH::Vec3::sAxisX(), 0.5f * JPH::JPH_PI); // Jolt cylinders stand along Y
    for (const auto& g : cell->groups) {
        const TerrainAssetMesh& asset = world->Kit().plants.Get(g.asset, g.variant);
        for (const auto& it : g.items) {
            if (asset.trunkRadius > 0.0f) {
                const float half = std::max(asset.trunkHeight * it.scale * 0.5f, 0.1f) + 0.25f; // Sunk into the slope
                const float r = std::max(asset.trunkRadius * it.scale, 0.06f);
                add(JPH::CylinderShapeSettings(half, r, std::min(0.03f, r * 0.5f)), it.pos + glm::vec3(0.0f, 0.0f, half - 0.5f), upright);
            } else if (!asset.hull.empty()) {
                JPH::Array<JPH::Vec3> pts;
                for (const auto& p : asset.hull) pts.push_back(JPH::Vec3(p.x, p.y, p.z) * it.scale);
                add(JPH::ConvexHullShapeSettings(pts, 0.02f), it.pos, JPH::Quat::sRotation(JPH::Vec3::sAxisZ(), it.yaw));
            }
        }
    }
    if (world->City()) { // Streets, buildings, parked cars...
        std::vector<glm::vec3> solid;
        world->City()->CollectSolids(tile->origin, tile->origin + glm::vec2(kTerrainChunk), solid);
        JPH::TriangleList list;
        list.reserve(solid.size() / 3);
        auto point = [&](const glm::vec3& p) { return JPH::Float3(p.x - origin.x, p.y - origin.y, p.z); };
        for (size_t i = 0; i + 2 < solid.size(); i += 3) list.push_back(JPH::Triangle(point(solid[i]), point(solid[i + 1]), point(solid[i + 2])));
        if (!list.empty()) add(JPH::MeshShapeSettings(list), origin, JPH::Quat::sIdentity());
    }
    for (const auto& b : cell->bridges) {
        const glm::vec3 d = b.b - b.a;
        const float len = glm::length(d);
        if (len < 0.3f) continue;
        const JPH::Quat q = JPH::Quat::sRotation(JPH::Vec3::sAxisZ(), std::atan2(d.y, d.x)) *
                            JPH::Quat::sRotation(JPH::Vec3::sAxisY(), -std::asin(std::clamp(d.z / len, -1.0f, 1.0f)));
        const JPH::Vec3 up = q.RotateAxisZ(), side = q.RotateAxisY();
        const glm::vec3 mid = (b.a + b.b) * 0.5f;
        auto at = [&](float s, float u) { return mid + glm::vec3(side.GetX(), side.GetY(), side.GetZ()) * s + glm::vec3(up.GetX(), up.GetY(), up.GetZ()) * u; };
        add(JPH::BoxShapeSettings(JPH::Vec3(len * 0.5f, b.width * 0.5f, 0.15f), 0.02f), at(0.0f, -0.15f), q);
        for (float s : {-0.5f, 0.5f}) add(JPH::BoxShapeSettings(JPH::Vec3(len * 0.5f, 0.06f, 0.5f), 0.02f), at(s * b.width, 0.45f), q);
    }
    if (parts == 0) return ground.Get();
    const auto all = compound.Create();
    return all.IsValid() ? all.Get() : ground.Get();
}

} // namespace

void TerrainBodies::Forget() {
    bodies_.clear();
    cars_.clear();
    carIds_.clear();
    above_.clear();
    walls_ = JPH::BodyID();
    wallsAt_ = 0.0f;
}

void TerrainBodies::AddWalls(JPH::PhysicsSystem& system, JPH::ObjectLayer layer, float halfSize) {
    JPH::BodyInterface& bi = system.GetBodyInterface();
    if (wallsAt_ == halfSize) return;
    if (!walls_.IsInvalid()) {
        bi.RemoveBody(walls_);
        bi.DestroyBody(walls_);
        walls_ = JPH::BodyID();
    }
    wallsAt_ = halfSize;
    if (halfSize <= 0.0f) return;
    JPH::StaticCompoundShapeSettings s;
    for (float k : {-1.0f, 1.0f}) {
        s.AddShape(JPH::Vec3(k * (halfSize + 0.6f), 0.0f, 0.0f), JPH::Quat::sIdentity(), new JPH::BoxShape(JPH::Vec3(1.0f, halfSize + 2.0f, 1000.0f)));
        s.AddShape(JPH::Vec3(0.0f, k * (halfSize + 0.6f), 0.0f), JPH::Quat::sIdentity(), new JPH::BoxShape(JPH::Vec3(halfSize + 2.0f, 1.0f, 1000.0f)));
    }
    const auto r = s.Create();
    if (!r.IsValid()) return;
    walls_ = bi.CreateAndAddBody(JPH::BodyCreationSettings(r.Get(), JPH::RVec3::sZero(), JPH::Quat::sIdentity(), JPH::EMotionType::Static, layer), JPH::EActivation::DontActivate);
}

void TerrainBodies::Update(JPH::PhysicsSystem& system, JPH::ObjectLayer layer, const std::shared_ptr<TerrainWorld>& world, const std::vector<Focus>& focus) {
    JPH::BodyInterface& bi = system.GetBodyInterface();
    auto drop = [&](const JPH::BodyID& id) {
        bi.RemoveBody(id);
        bi.DestroyBody(id);
    };
    if (world_.lock() != world || !world) { // Another terrain (or none)
        for (const auto& b : bodies_) drop(b.second);
        bodies_.clear();
        pending_.clear();
        shapes_.clear();
        above_.clear();
        world_ = world;
        AddWalls(system, layer, 0.0f);
        if (!world) return;
    }
    AddWalls(system, layer, world->Settings().infinite ? 0.0f : world->Settings().baseSizeMeters * 0.5f);

    std::unordered_map<uint64_t, glm::ivec2> now, soon;
    std::unordered_set<uint64_t> keep;
    auto around = [](const Focus& f, float r, auto&& fn) {
        for (int y = ChunkOf(f.pos.y - r); y <= ChunkOf(f.pos.y + r); ++y) {
            for (int x = ChunkOf(f.pos.x - r); x <= ChunkOf(f.pos.x + r); ++x) fn(x, y);
        }
    };
    for (const Focus& f : focus) {
        around(f, 5.0f, [&](int x, int y) { now.emplace(ChunkKey(x, y), glm::ivec2(x, y)); });
        around(f, f.ahead, [&](int x, int y) { soon.emplace(ChunkKey(x, y), glm::ivec2(x, y)); });
        around(f, f.ahead + 24.0f, [&](int x, int y) { keep.insert(ChunkKey(x, y)); });
    }
    auto start = [&](uint64_t key, const glm::ivec2& c) {
        if (shapes_.count(key) || pending_.count(key)) return;
        pending_.emplace(key, std::async(std::launch::async, [world, c] { return BuildChunkShape(world, c.x, c.y); }));
    };
    for (const auto& c : now) start(c.first, c.second); // All at once: they are built in parallel
    for (const auto& c : soon) {
        if (pending_.size() < now.size() + 3) start(c.first, c.second);
    }
    for (auto it = pending_.begin(); it != pending_.end();) {
        if (now.count(it->first) || it->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            shapes_[it->first] = it->second.get();
            it = pending_.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& c : soon) {
        const auto s = shapes_.find(c.first);
        if (bodies_.count(c.first) || s == shapes_.end() || !s->second) continue;
        JPH::BodyCreationSettings bs(s->second, JPH::RVec3(static_cast<float>(c.second.x) * kTerrainChunk, static_cast<float>(c.second.y) * kTerrainChunk, 0.0f),
                                     JPH::Quat::sIdentity(), JPH::EMotionType::Static, layer);
        bs.mFriction = 0.8f;
        bs.mRestitution = 0.05f;
        bs.mEnhancedInternalEdgeRemoval = true; // No bumps when something rolls over the triangles
        const JPH::BodyID id = bi.CreateAndAddBody(bs, JPH::EActivation::DontActivate);
        if (!id.IsInvalid()) bodies_[c.first] = id;
    }
    std::erase_if(bodies_, [&](const auto& b) {
        if (keep.count(b.first)) return false;
        drop(b.second);
        return true;
    });
    if (shapes_.size() > 160) std::erase_if(shapes_, [&](const auto& s) { return !bodies_.count(s.first); });
}

void TerrainBodies::UpdateCars(JPH::PhysicsSystem& system, JPH::ObjectLayer layer, const TerrainWorld* world, const std::vector<Focus>& focus, float seconds) {
    JPH::BodyInterface& bi = system.GetBodyInterface();
    std::unordered_set<uint32_t> keep;
    if (world && world->City()) {
        for (const CityCar& c : world->City()->Traffic().Cars()) {
            const bool close = std::any_of(focus.begin(), focus.end(), [&](const Focus& f) { return glm::distance(f.pos, glm::vec2(c.pos)) < 34.0f; });
            if (!close) continue;
            keep.insert(c.id);
            const JPH::Quat q = JPH::Quat::sRotation(JPH::Vec3::sAxisZ(), std::atan2(c.heading.y, c.heading.x)) * JPH::Quat::sRotation(JPH::Vec3::sAxisY(), -c.pitch);
            const JPH::RVec3 p(c.pos.x, c.pos.y, c.pos.z);
            const auto it = cars_.find(c.id);
            if (it != cars_.end()) {
                if (seconds > 0.0f) bi.MoveKinematic(it->second, p, q, seconds);
                continue;
            }
            const glm::vec3 h = world->City()->Kit().Vehicle(c.type, c.seed).half;
            const bool box = c.type == CityVehicle::Bus || c.type == CityVehicle::Truck || c.type == CityVehicle::Van;
            JPH::StaticCompoundShapeSettings s;
            const float low = box ? h.z * 0.92f : h.z * 0.60f;
            s.AddShape(JPH::Vec3(0.0f, 0.0f, low + 0.16f), JPH::Quat::sIdentity(), new JPH::BoxShape(JPH::Vec3(h.x, h.y, low), 0.05f));
            if (!box) s.AddShape(JPH::Vec3(-0.12f * h.x, 0.0f, h.z * 1.55f), JPH::Quat::sIdentity(), new JPH::BoxShape(JPH::Vec3(h.x * 0.42f, h.y * 0.74f, h.z * 0.42f), 0.05f));
            else s.AddShape(JPH::Vec3(0.0f, 0.0f, 0.3f), JPH::Quat::sIdentity(), new JPH::BoxShape(JPH::Vec3(h.x * 0.8f, h.y * 0.8f, 0.2f), 0.05f));
            const auto r = s.Create();
            if (!r.IsValid()) continue;
            JPH::BodyCreationSettings bs(r.Get(), p, q, JPH::EMotionType::Kinematic, layer);
            bs.mFriction = 0.4f;
            const JPH::BodyID id = bi.CreateAndAddBody(bs, JPH::EActivation::Activate);
            if (id.IsInvalid()) continue;
            cars_[c.id] = id;
            carIds_.insert(id.GetIndexAndSequenceNumber());
        }
    }
    std::erase_if(cars_, [&](const auto& c) {
        if (keep.count(c.first)) return false;
        carIds_.erase(c.second.GetIndexAndSequenceNumber());
        bi.RemoveBody(c.second);
        bi.DestroyBody(c.second);
        return true;
    });
}

void TerrainBodies::Rescue(JPH::PhysicsSystem& system, const TerrainWorld& world) {
    JPH::BodyIDVector active;
    system.GetActiveBodies(JPH::EBodyType::RigidBody, active);
    JPH::BodyInterface& bi = system.GetBodyInterface();
    for (const JPH::BodyID& id : active) {
        JPH::AABox box;
        {
            JPH::BodyLockRead lock(system.GetBodyLockInterface(), id);
            if (!lock.Succeeded() || !lock.GetBody().IsDynamic() || lock.GetBody().IsSensor()) continue;
            box = lock.GetBody().GetWorldSpaceBounds();
        }
        const JPH::Vec3 c = box.GetCenter();
        const float ground = world.HeightAt({c.GetX(), c.GetY()});
        const uint32_t raw = id.GetIndexAndSequenceNumber();
        if (box.mMax.GetZ() > ground) {
            above_.insert(raw);
        } else if (box.mMax.GetZ() < ground - 0.05f && above_.count(raw)) {
            const JPH::RVec3 p = bi.GetPosition(id);
            bi.SetPosition(id, p + JPH::RVec3(0.0f, 0.0f, ground + 0.02f - box.mMin.GetZ()), JPH::EActivation::Activate);
            JPH::Vec3 v = bi.GetLinearVelocity(id);
            v.SetZ(std::max(v.GetZ(), 0.0f));
            bi.SetLinearVelocity(id, v);
        }
    }
}

} // namespace oge
