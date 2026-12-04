#pragma once

// Parameters of the procedural terrain (Generadores Procedurales > Terreno). Saved in the .oge since v28.

#include <array>
#include <cstdint>

namespace oge {

enum class TerrainBiome : uint8_t {
    Meadow = 0,   // Pradera
    Forest = 1,   // Bosque
    Swamp = 2,    // Pantano
    Savanna = 3,  // Sabana
    Desert = 4,   // Desierto
    Taiga = 5,    // Taiga
    Tundra = 6,   // Tundra nevada
    Highland = 7  // Tierras altas rocosas
};
inline constexpr int kTerrainBiomeCount = 8;

enum class TerrainSeason : int32_t { Spring = 0, Summer = 1, Autumn = 2, Winter = 3 };
enum class TerrainWeather : int32_t { Clear = 0, Cloudy = 1, Rain = 2, Storm = 3, Fog = 4, Snow = 5 };
inline constexpr int kTerrainWeatherCount = 6;

struct TerrainSettings {
    bool enabled = false;
    int32_t seed = 2006;
    float baseSizeMeters = 768.0f;   // Side of the terrain shown in the editor
    bool infinite = true;            // In the game the world keeps growing beyond the base terrain
    float startFlatRadius = 16.0f;   // Flat area around the origin, where the existing scene stands

    // Relief
    float hillHeight = 14.0f;
    float mountainHeight = 130.0f;
    float mountainAmount = 0.5f;
    float reliefScale = 1.0f;
    float cliffAmount = 0.45f;
    float landmarkHills = 0.6f;      // Isolated hills that hide the view and invite to go around or over them

    // Biomes
    float biomeSize = 1.0f;
    std::array<float, kTerrainBiomeCount> biomeAmount{1.0f, 1.0f, 0.8f, 0.8f, 0.8f, 0.9f, 0.7f, 0.8f};

    // Water
    float riverAmount = 0.6f;
    float riverWidth = 1.0f;
    float waterfallAmount = 0.6f;
    float lakeSize = 1.0f;
    float pondAmount = 0.5f;
    float seaAmount = 0.35f;
    bool swimBoxes = true;
    float swimMinMeters = 6.0f;      // Water narrower than this gets no swim box (the character wades)

    // Vegetation and rocks
    float treeDensity = 1.0f;
    float plantDensity = 1.0f;
    float rockDensity = 1.0f;
    float grassDensity = 1.0f;
    float grassHeight = 1.0f;

    // Paths
    bool paths = true;
    float pathWidth = 3.2f;
    float pathDensity = 0.5f;
    bool landmarks = true;           // Signposts and ruins where paths meet

    // Season and weather (never rebuild the terrain)
    int32_t season = static_cast<int32_t>(TerrainSeason::Summer);
    bool seasonAuto = false;
    float seasonMinutes = 10.0f;
    int32_t weather = static_cast<int32_t>(TerrainWeather::Clear);
    bool weatherAuto = false;
    float weatherMinutes = 4.0f;
    float haze = 0.5f;
    float windStrength = 0.5f;

    // Performance
    float viewDistance = 1300.0f;
    float treeDistance = 420.0f;
    float grassDistance = 55.0f;

    bool operator==(const TerrainSettings&) const = default;
};

/// Parameters that change the ground, the water, the paths or the vegetation.
template <typename S, typename F>
void VisitTerrainShape(S& s, F&& f) {
    f(s.seed); f(s.startFlatRadius);
    f(s.hillHeight); f(s.mountainHeight); f(s.mountainAmount); f(s.reliefScale); f(s.cliffAmount); f(s.landmarkHills);
    f(s.biomeSize);
    for (auto& v : s.biomeAmount) f(v);
    f(s.riverAmount); f(s.riverWidth); f(s.waterfallAmount); f(s.lakeSize); f(s.pondAmount); f(s.seaAmount);
    f(s.swimBoxes); f(s.swimMinMeters);
    f(s.treeDensity); f(s.plantDensity); f(s.rockDensity); f(s.grassDensity);
    f(s.paths); f(s.pathWidth); f(s.pathDensity); f(s.landmarks);
}

/// Every parameter, in file order.
template <typename S, typename F>
void VisitTerrainSettings(S& s, F&& f) {
    f(s.enabled); f(s.baseSizeMeters); f(s.infinite);
    VisitTerrainShape(s, f);
    f(s.grassHeight);
    f(s.season); f(s.seasonAuto); f(s.seasonMinutes);
    f(s.weather); f(s.weatherAuto); f(s.weatherMinutes); f(s.haze); f(s.windStrength);
    f(s.viewDistance); f(s.treeDistance); f(s.grassDistance);
}

/// True when both settings produce the same ground, water, paths and vegetation.
inline bool SameTerrainShape(const TerrainSettings& a, const TerrainSettings& b) {
    double va[64] = {}, vb[64] = {};
    int na = 0, nb = 0;
    VisitTerrainShape(a, [&](const auto& v) { va[na++] = static_cast<double>(v); });
    VisitTerrainShape(b, [&](const auto& v) { vb[nb++] = static_cast<double>(v); });
    for (int i = 0; i < na; ++i) {
        if (va[i] != vb[i]) return false;
    }
    return true;
}

/// Keeps every value in the range the generator supports.
void ClampTerrainSettings(TerrainSettings& s);

} // namespace oge
