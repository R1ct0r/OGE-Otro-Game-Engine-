#pragma once

// Parameters of the procedural city (Generadores Procedurales > Ciudad). Saved in the .oge since v29.
// Season, weather and view distances are shared with the terrain (TerrainSettings).

#include <array>
#include <cstdint>

namespace oge {

enum class CityDistrict : uint8_t {
    Suburb = 0,     // Suburbio: casas con jardin
    Humble,         // Barrio popular
    Residential,    // Departamentos y casas adosadas
    Shopping,       // Comercial
    OldTown,        // Centro antiguo de ladrillo
    Downtown,       // Centro moderno con rascacielos
    Industrial,     // Fabricas y depositos
    Entertainment   // Hoteles, casinos y neones
};
inline constexpr int kCityDistrictCount = 8;

/// Ready-made mixes of districts.
enum class CityKind : int32_t { QuietSuburb = 0, SmallTown, MediumCity, BigCity, NeonCity, IndustrialPort, Custom };
inline constexpr int kCityKindCount = 7;

struct CitySettings {
    bool enabled = false;
    int32_t seed = 1992;
    int32_t kind = static_cast<int32_t>(CityKind::BigCity);
    float sizeMeters = 2000.0f;      // Side of the city
    bool infinite = true;            // In the game the city never ends (otherwise it is surrounded by countryside)

    // Layout
    float blockSize = 96.0f;
    int32_t avenueEvery = 3;         // One avenue every N streets
    float curves = 0.6f;
    float hills = 0.25f;
    float promenades = 0.5f;         // Streets turned into pedestrian walks
    std::array<float, kCityDistrictCount> districtAmount{0.7f, 0.5f, 0.8f, 0.6f, 0.65f, 1.0f, 0.4f, 0.4f};

    // Buildings and street life
    float buildingHeight = 1.0f;
    float parks = 1.0f;
    float trees = 1.0f;
    float furniture = 1.0f;
    float parkedCars = 0.7f;

    // Live settings: never rebuild the city
    float traffic = 1.0f;
    float trafficSpeed = 1.0f;
    bool trafficLights = true;
    float greenSeconds = 10.0f;
    float pedestrians = 1.0f;
    float hour = 14.0f;
    bool hourAuto = false;
    float dayMinutes = 24.0f;        // Minutes of game for a whole day
    float nightLights = 1.0f;

    bool operator==(const CitySettings&) const = default;
};

/// Parameters that change the streets or the buildings.
template <typename S, typename F>
void VisitCityShape(S& s, F&& f) {
    f(s.seed); f(s.sizeMeters); f(s.infinite);
    f(s.blockSize); f(s.avenueEvery); f(s.curves); f(s.hills); f(s.promenades);
    for (auto& v : s.districtAmount) f(v);
    f(s.buildingHeight); f(s.parks); f(s.trees); f(s.furniture); f(s.parkedCars);
}

/// Every parameter, in file order (new ones go at the end).
template <typename S, typename F>
void VisitCitySettings(S& s, F&& f) {
    f(s.enabled); f(s.kind);
    VisitCityShape(s, f);
    f(s.traffic); f(s.trafficSpeed); f(s.trafficLights); f(s.greenSeconds); f(s.pedestrians);
    f(s.hour); f(s.hourAuto); f(s.dayMinutes); f(s.nightLights);
}

inline bool SameCityShape(const CitySettings& a, const CitySettings& b) {
    double va[48] = {}, vb[48] = {};
    int na = 0, nb = 0;
    VisitCityShape(a, [&](const auto& v) { va[na++] = static_cast<double>(v); });
    VisitCityShape(b, [&](const auto& v) { vb[nb++] = static_cast<double>(v); });
    for (int i = 0; i < na; ++i) {
        if (va[i] != vb[i]) return false;
    }
    return true;
}

void ClampCitySettings(CitySettings& s);
/// Sets the districts, heights and streets that define a kind of city.
void ApplyCityKind(CitySettings& s, CityKind kind);

} // namespace oge
