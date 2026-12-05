#pragma once

// "Bases de Blender": everything the generators place, either the built-in style or what the user made in the .blend
// next to the project. Immutable once built, so worker threads can read it freely.

#include "procgen/city_assets.hpp"
#include "procgen/terrain_assets.hpp"
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace oge {

/// Assets read from a .blend, as scripts/oge_base_bridge.py writes them. Saved inside the .oge.
struct AssetBase {
    std::vector<uint8_t> bytes; // Empty: built-in style
    int64_t stamp = 0;          // Modification time of the .blend
    std::vector<std::string> keys; // Extras Animados: every slot the .blend has
};

enum class CityProp : uint8_t { Lamp = 0, LampTall, Signal, Bench, Bin, Hydrant, LetterBox, PhoneBox, Newspapers, Planter, Rubbish, BusStop, Fountain, Palm, Count };
inline constexpr int kCityPropCount = static_cast<int>(CityProp::Count);

enum class CityBuilding : uint8_t { House = 0, Humble, Apartments, Shops, OldTown, Tower, Hotel, Warehouse, School, Hospital, Police, FireStation, Market, Church, GasStation, Count };
inline constexpr int kCityBuildingCount = static_cast<int>(CityBuilding::Count);

/// Furniture or building made by the user. x to the right, front at -y, on the ground.
struct CityOwnModel {
    std::vector<CityVertex> near_, far_;
    glm::vec3 lo{0.0f}, hi{0.0f};
    glm::vec3 light{0.0f};      // Centre of what shines (z = 0: nothing)
};

struct CityOwnSlot {
    uint32_t native = 1;        // How many turns the built-in version takes
    std::vector<CityOwnModel> own;
    /// Null: use the built-in version.
    const CityOwnModel* Pick(uint32_t seed) const {
        if (own.empty()) return nullptr;
        const uint32_t k = seed % (native + static_cast<uint32_t>(own.size()));
        return k < native ? nullptr : &own[k - native];
    }
};

struct AssetImage {
    int w = 0, h = 0;
    std::vector<uint8_t> px;    // RGBA
    bool cut = false;           // Has holes
    AssetImage Resized(int nw, int nh) const;
};

/// Layers of the user's textures. City vertices add kOwnLayer.
inline constexpr int kOwnLayer = 128, kOwnGlass = 0, kOwnWhite = 1, kOwnFirst = 2;

struct AssetKit {
    uint32_t id = 0;
    std::shared_ptr<const AssetBase> land, city;

    TerrainAssetLibrary plants;
    std::array<std::vector<CityVehicleModel>, static_cast<size_t>(kCityVehicleCount)> vehicles;
    std::vector<CityPersonShape> people;
    std::array<CityOwnSlot, static_cast<size_t>(kCityPropCount)> props;
    std::array<CityOwnSlot, static_cast<size_t>(kCityBuildingCount)> buildings;
    std::map<std::string, AssetImage> textures;       // Replaced ones: "ground/2", "tile/5", "layer/17"

    int layerSize = 1;
    std::vector<AssetImage> layers;                   // All of layerSize x layerSize

    std::array<int, 2> ownModels{}, ownTextures{};    // Land, city
    std::array<std::vector<std::string>, 2> messages; // What OGE had to fix

    size_t VehicleIndex(CityVehicle v, uint32_t seed) const { return (seed >> 9) % vehicles[static_cast<size_t>(v)].size(); }
    const CityVehicleModel& Vehicle(CityVehicle v, uint32_t seed) const { return vehicles[static_cast<size_t>(v)][VehicleIndex(v, seed)]; }
    const AssetImage* Texture(const std::string& key) const {
        const auto it = textures.find(key);
        return it == textures.end() ? nullptr : &it->second;
    }
};

/// Material of the models of a base. layer >= 0: untouched material of the template (its role says what it was).
struct BaseMaterialInfo {
    std::string name, role;
    int layer = -1;
    float emission = 0.0f;
};

/// One model of a base as plain triangles. Corners carry the colour of their material, vertex colours and image.
struct BaseOwnModel {
    std::string name;
    std::vector<glm::vec3> pos, normal, color; // Per corner
    std::vector<int32_t> material;             // Per triangle
};

struct BaseOwnSlot {
    std::string key;
    uint32_t originals = 0;                    // Bit per built-in variant still there
    std::vector<BaseOwnModel> models;
};

struct BaseModels {
    std::vector<BaseMaterialInfo> materials;
    std::vector<BaseOwnSlot> slots;
    std::vector<std::string> messages;
};

/// Every slot of a base read from a .blend (for bases other than the generators'). False if it cannot be read.
bool ReadBaseModels(const std::vector<uint8_t>& bytes, BaseModels& out);

/// Built-in style when both are null. Repeated calls with the same bases return the same kit.
std::shared_ptr<const AssetKit> GetAssetKit(const std::shared_ptr<const AssetBase>& land, const std::shared_ptr<const AssetBase>& city);
const AssetKit& DefaultAssetKit();

} // namespace oge
