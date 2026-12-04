#pragma once

// Street plan of the city. Deterministic and infinite: every block, street and district can be asked for on its own.
// Streets are the edges of a bent lattice. Node (i, j) is a crossing; block (i, j) lies between nodes (i, j) and (i+1, j+1).

#include "procgen/city_settings.hpp"
#include <array>
#include <cstdint>
#include <glm/glm.hpp>

namespace oge {

enum class CityUse : uint8_t {
    Buildings = 0, StartPlaza, Plaza, Park, Parking, SportCourt, GasStation, Church, School, Hospital, Police, FireStation, Market, Construction
};

struct CityBlock {
    int i = 0, j = 0;
    // Counter-clockwise corners. Side k goes from corner k to corner k + 1.
    std::array<glm::vec2, 4> node{};  // Crossings
    std::array<glm::vec2, 4> curb{};  // Edge of the pavement
    std::array<glm::vec2, 4> lot{};   // Where buildings start
    std::array<float, 4> half{};      // Centre of the street to the curb
    std::array<float, 4> walk{};      // Width of the pavement
    std::array<bool, 4> road{};       // false: pedestrian walk
    std::array<bool, 4> avenue{};
    CityDistrict district = CityDistrict::Suburb;
    CityUse use = CityUse::Buildings;
    float center = 0.0f;              // 1 in the heart of the city
    uint32_t seed = 1;
};

/// Directions from a crossing: 0 = +i, 1 = +j, 2 = -i, 3 = -j.
inline glm::ivec2 CityStep(int dir) {
    constexpr int dx[4] = {1, 0, -1, 0}, dy[4] = {0, 1, 0, -1};
    return {dx[dir & 3], dy[dir & 3]};
}

inline constexpr float kCityCurb = 0.15f;        // The pavement stands this high over the street
inline constexpr float kCityCorner = 4.0f;       // Radius of the rounded corners

inline constexpr float kCityYellow = 2.6f, kCityAllRed = 1.6f;

/// 0 red, 1 yellow, 2 green. The shader that lights the lamps uses the same formula.
int CitySignalState(float time, float greenSeconds, int offset, int axis);

class CityPlan {
public:
    explicit CityPlan(const CitySettings& settings);

    const CitySettings& Settings() const { return s_; }
    uint32_t Seed() const { return seed_; }

    glm::vec2 Node(int i, int j) const;
    /// Height of the street at any point (the pavement is kCityCurb higher, and 0 at the origin).
    float StreetHeight(const glm::vec2& p) const;
    /// Part of the city. With everything = false, only what the editor shows.
    bool Active(int i, int j, bool everything = true) const;
    bool HasRoad(int i, int j, int dir) const;
    bool IsAvenue(int i, int j, int dir) const;
    float HalfWidth(int i, int j, int dir) const;
    int Lanes(int i, int j, int dir) const { return IsAvenue(i, j, dir) ? 2 : 1; }
    bool HasSignals(int i, int j) const;
    /// Crossings do not change all at the same time.
    int SignalOffset(int i, int j) const;
    /// Distance from the centre of a crossing to where that street starts.
    float ArmStart(int i, int j, int dir) const;
    CityDistrict District(int i, int j, float* outCenter = nullptr) const;
    CityBlock Block(int i, int j) const;

    /// Block that contains a point.
    glm::ivec2 Locate(const glm::vec2& p) const;
    /// Where the city meets the countryside: 1 in the city, 0 far from it.
    float Mask(const glm::vec2& p) const;
    /// Paved by the city. outInside: metres from the point to the curb, towards the block (< 0 on the street).
    bool Covered(const glm::vec2& p, float& outInside) const;

private:
    float Line(int axis, int i) const;
    glm::vec2 Warp(const glm::vec2& q) const;
    glm::vec2 Lattice(const glm::vec2& p) const;
    float Norm(const glm::vec2& q) const;

    CitySettings s_;
    uint32_t seed_ = 1;
    float extent_ = 4.0f; // Half side, in blocks
};

} // namespace oge
