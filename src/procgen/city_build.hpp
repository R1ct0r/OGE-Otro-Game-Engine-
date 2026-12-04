#pragma once

// Geometry of one city block: its half of the surrounding streets, pavements, buildings, parks and street furniture.

#include "procgen/asset_kit.hpp"
#include "procgen/city_plan.hpp"
#include "procgen/terrain_world.hpp"
#include <memory>
#include <vector>

namespace oge {

enum class CityLampKind : uint8_t { Street = 0, Wall, Neon };

struct CityLamp {
    glm::vec3 pos{0.0f};
    glm::vec3 color{1.0f, 0.78f, 0.45f};
    float radius = 7.0f;       // Pool of light on the ground (0: none)
    float ground = 0.0f;
};

struct CityParkedCar {
    glm::vec3 pos{0.0f};
    float yaw = 0.0f, pitch = 0.0f;
    CityVehicle type = CityVehicle::Sedan;
    uint32_t seed = 1;
};

struct CityCell {
    uint32_t id = 0;
    int i = 0, j = 0;
    bool full = false;                  // false: only what is seen from far away
    glm::vec3 lo{1e9f}, hi{-1e9f};
    std::vector<CityVertex> base;       // Streets, walls and roofs: always drawn
    std::vector<CityVertex> detail;     // Everything small: only nearby
    std::vector<CityVertex> own, ownDetail; // The same two, made by the user (seen from both sides)
    std::vector<glm::vec3> solids;      // Triangles for physics
    std::vector<TerrainPropGroup> plants;
    std::vector<CityLamp> lamps;
    std::vector<CityParkedCar> parked;
};

std::shared_ptr<CityCell> BuildCityCell(const CityPlan& plan, int i, int j, bool full, const AssetKit& kit = DefaultAssetKit());

/// Examples of what has no model of its own because the city builds it piece by piece. Front at -y.
std::vector<CityVertex> CityPropSample(CityProp what);
std::vector<CityVertex> CityBuildingSample(CityBuilding what, int variant);

} // namespace oge
