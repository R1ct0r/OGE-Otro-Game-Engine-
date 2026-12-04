#pragma once

// Solid side of the procedural terrain inside Jolt: one static body per 64 m chunk near anything that moves.
// Only physics_world.cpp and terrain_physics.cpp include this (it needs the Jolt headers).

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <cstdint>
#include <future>
#include <glm/glm.hpp>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace oge {

class TerrainWorld;

class TerrainBodies {
public:
    struct Focus {
        glm::vec2 pos{0.0f};
        float ahead = 8.0f; // Chunks this close are prepared in advance
    };

    /// Adds and removes chunks. The ground right under every focus always exists when this returns.
    void Update(JPH::PhysicsSystem& system, JPH::ObjectLayer layer, const std::shared_ptr<TerrainWorld>& world, const std::vector<Focus>& focus);
    /// City cars near the player are solid: they push what they touch. seconds = time about to be simulated.
    void UpdateCars(JPH::PhysicsSystem& system, JPH::ObjectLayer layer, const TerrainWorld* world, const std::vector<Focus>& focus, float seconds);
    bool IsCar(const JPH::BodyID& id) const { return carIds_.count(id.GetIndexAndSequenceNumber()) != 0; }
    /// Moves back up the loose bodies that went through the ground.
    void Rescue(JPH::PhysicsSystem& system, const TerrainWorld& world);
    /// The physics system is going away (finished shapes are kept for the next one).
    void Forget();

private:
    void AddWalls(JPH::PhysicsSystem& system, JPH::ObjectLayer layer, float halfSize);

    std::weak_ptr<TerrainWorld> world_;
    std::unordered_map<uint64_t, JPH::ShapeRefC> shapes_;
    std::unordered_map<uint64_t, std::future<JPH::ShapeRefC>> pending_;
    std::unordered_map<uint64_t, JPH::BodyID> bodies_;
    std::unordered_map<uint32_t, JPH::BodyID> cars_; // By city car
    std::unordered_set<uint32_t> carIds_;
    std::unordered_set<uint32_t> above_; // Bodies seen above the ground
    JPH::BodyID walls_;
    float wallsAt_ = 0.0f;
};

} // namespace oge
