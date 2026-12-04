#pragma once

// Painted textures and procedural models of the city (PS2 era look: few polygons, tiled painted facades, shading in
// the vertices, tinted car windows).

#include <array>
#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

namespace oge {

/// Layers of the texture array. In the facades, alpha = 1 on the wall and less on the glass.
enum CityLayer : int {
    // Ground
    kCtPlain = 0, kCtAsphalt, kCtStreet, kCtAvenue, kCtCrosswalk, kCtStopLine, kCtPavement, kCtLawn, kCtPaving, kCtConcrete, kCtDirt, kCtParking, kCtCourt,
    // Roofs and walls
    kCtRoofTar, kCtShingle, kCtRoofTile, kCtSiding, kCtStucco, kCtBrick, kCtMetal, kCtPanel, kCtWood,
    // Facades: two bays by two floors
    kCtFHouse, kCtFStucco, kCtFBrickOld, kCtFBrick, kCtFApartment, kCtFOffice, kCtFGlass, kCtFGlassDark, kCtFStrip, kCtFDeco, kCtFFactory, kCtFVictorian,
    // Ground floors: one floor
    kCtShop, kCtShopWide, kCtShutter, kCtLobby, kCtGarage, kCtDoor, kCtDock,
    // Others
    kCtFence, kCtPicket, kCtAwning, kCtWater, kCtHedge, kCtPalm,
    kCtSigns,                                  // Four signs per layer
    kCtBillboards = kCtSigns + 14,             // Two posters per layer
    kCityLayerCount = kCtBillboards + 3
};
inline constexpr int kCityTextureSize = 256;

/// What the shader does with a surface.
enum CityKindOfSurface : int {
    kCkWall = 0, kCkCutout, kCkSign, kCkRoad, kCkGrass, kCkNeon, kCkWater, kCkLeaf,
    kCkSignal,                                  // Traffic light: seed = offset of the crossing, glow = lamp + 8 * axis
    // Vehicles
    kCkPaint, kCkTinted, kCkHeadlight, kCkTaillight, kCkWheelFront, kCkWheelRear, kCkChrome, kCkSiren, kCkTrim,
    // People
    kCkSkin, kCkShirt, kCkTrousers, kCkHair, kCkArm, kCkForearm, kCkLeg, kCkShoe,
    // People made by the user, with their textures
    kCkOwnBody, kCkOwnArm, kCkOwnLeg
};

struct CityVertex {
    glm::vec3 pos{0.0f};
    std::array<int8_t, 4> normal{0, 0, 127, 0}; // w: side of the limb (people)
    glm::vec2 uv{0.0f};
    std::array<uint8_t, 4> color{128, 128, 128, 255}; // 128 = 1.0; alpha = painted occlusion
    std::array<uint8_t, 4> misc{};                    // Layer, surface, seed of the lit windows, glow at night
};
static_assert(sizeof(CityVertex) == 32);

/// Geometry in quads (4 vertices each). Triangles repeat a corner.
struct CityMesher {
    std::vector<CityVertex>* out = nullptr;
    glm::vec3 tint{1.0f};
    int layer = kCtPlain;
    int kind = kCkWall;
    int seed = 0;
    float glow = 0.0f;
    float shade = 1.0f;

    void Quad(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d,
              const glm::vec2& ua = {0, 0}, const glm::vec2& ub = {1, 0}, const glm::vec2& uc = {1, 1}, const glm::vec2& ud = {0, 1});
    /// Vertical wall seen from the right of a -> b. uv = repetitions of the texture. low / high: shading at both ends.
    void Wall(const glm::vec3& a, const glm::vec3& b, float height, const glm::vec2& uv, float low = 0.72f, float high = 1.0f, const glm::vec2& uv0 = {0, 0});
    void Box(const glm::vec3& center, const glm::vec3& half, float yaw, float uvScale = 0.0f, bool bottom = false);
    void Tube(const glm::vec3& a, const glm::vec3& b, float ra, float rb, int sides, bool cap = true);
    void Palm(const glm::vec3& foot, float height, uint32_t seed);
};

// ------------------------------------------------------------------------------------------------------------- Signs

enum class CitySignGroup : int { Food = 0, Shop, Service, Hotel, Casino, Office, Factory, Count };
/// Layer and uv rectangle (x0, y0, x1, y1) of a sign with a name that suits the business.
int CitySign(CitySignGroup group, uint32_t pick, glm::vec4& outUv);
/// Names of public buildings.
enum class CityCivic : int { Hospital = 0, Police, School, Fire, Church, Market, Gas, Parking };
int CityCivicSign(CityCivic what, glm::vec4& outUv);
int CityBillboard(uint32_t pick, glm::vec4& outUv);

/// RGBA, kCityTextureSize squared. Safe to call from several threads.
std::vector<uint8_t> PaintCityLayer(int layer);

// ---------------------------------------------------------------------------------------------------------- Vehicles

enum class CityVehicle : uint8_t { Sedan = 0, Hatchback, Coupe, Muscle, Suv, Pickup, Van, Taxi, Police, Bus, Truck, Classic, Count };
inline constexpr int kCityVehicleCount = static_cast<int>(CityVehicle::Count);

/// Local space: x forward, z up, origin on the ground under the centre.
struct CityVehicleModel {
    std::vector<CityVertex> mesh;
    glm::vec3 half{2.2f, 0.9f, 0.7f};
    float wheelBase = 2.7f, wheelRadius = 0.33f;
    std::vector<CityVertex> far_;        // Simplified version (empty: same mesh)
    bool own = false;                    // Made by the user
};
const CityVehicleModel& CityVehicleModelOf(CityVehicle v);
/// Colour of the bodywork of one vehicle.
glm::vec3 CityVehiclePaint(CityVehicle v, uint32_t seed);

inline constexpr int kCityPersonCount = 4;
struct CityPersonShape {
    std::vector<CityVertex> mesh, far_;
    float size = 1.0f;                   // Compared with the built-in people
    bool own = false;
};
/// Feet at the origin, looking at +x.
const std::vector<CityVertex>& CityPersonModel(int variant);

} // namespace oge
