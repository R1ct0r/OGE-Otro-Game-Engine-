#include "procgen/city_plan.hpp"

#include "procgen/terrain_noise.hpp"
#include <algorithm>
#include <cmath>

namespace oge {

using namespace procgen;

namespace {

int FloorMod(int a, int n) { return ((a % n) + n) % n; }

float Cross(const glm::vec2& a, const glm::vec2& b) { return a.x * b.y - a.y * b.x; }

/// Corner of a polygon whose two sides moved inwards by da (incoming) and db (outgoing).
glm::vec2 Inset(const glm::vec2& prev, const glm::vec2& p, const glm::vec2& next, float da, float db) {
    const glm::vec2 a = glm::normalize(p - prev), b = glm::normalize(next - p);
    const glm::vec2 na(-a.y, a.x), nb(-b.y, b.x); // Inwards (counter-clockwise polygon)
    const glm::vec2 pa = p + na * da, pb = p + nb * db;
    const float c = Cross(a, b);
    if (std::abs(c) < 0.05f) return (pa + pb) * 0.5f;
    return pa + a * (Cross(pb - pa, b) / c);
}

} // namespace

void ClampCitySettings(CitySettings& s) {
    auto c = [](float& v, float lo, float hi) { v = std::isfinite(v) ? std::clamp(v, lo, hi) : lo; };
    s.kind = std::clamp(s.kind, 0, kCityKindCount - 1);
    c(s.sizeMeters, 300.0f, 2000.0f);
    c(s.blockSize, 76.0f, 130.0f);
    s.avenueEvery = std::clamp(s.avenueEvery, 2, 8);
    c(s.curves, 0.0f, 1.0f);
    c(s.hills, 0.0f, 1.0f);
    c(s.promenades, 0.0f, 1.0f);
    for (auto& v : s.districtAmount) c(v, 0.0f, 1.0f);
    c(s.buildingHeight, 0.4f, 2.0f);
    c(s.parks, 0.0f, 2.0f);
    c(s.trees, 0.0f, 2.0f);
    c(s.furniture, 0.0f, 2.0f);
    c(s.parkedCars, 0.0f, 1.0f);
    c(s.traffic, 0.0f, 2.0f);
    c(s.trafficSpeed, 0.5f, 1.8f);
    c(s.greenSeconds, 4.0f, 30.0f);
    c(s.pedestrians, 0.0f, 2.0f);
    c(s.hour, 0.0f, 24.0f);
    c(s.dayMinutes, 1.0f, 240.0f);
    c(s.nightLights, 0.0f, 2.0f);
}

void ApplyCityKind(CitySettings& s, CityKind kind) {
    s.kind = static_cast<int32_t>(kind);
    struct Mix { std::array<float, kCityDistrictCount> d; float height, hills, curves; int avenue; float size; };
    //                  Suburbio Popular Resid. Comerc. Antiguo Moderno Industr. Ocio
    static const Mix kMix[kCityKindCount - 1] = {
        {{1.0f, 0.15f, 0.0f, 0.2f, 0.0f, 0.0f, 0.0f, 0.0f}, 0.8f, 0.35f, 1.0f, 5, 700.0f},
        {{0.9f, 0.5f, 0.2f, 0.6f, 0.4f, 0.0f, 0.15f, 0.0f}, 0.7f, 0.25f, 0.8f, 4, 900.0f},
        {{0.8f, 0.7f, 1.0f, 0.8f, 0.8f, 0.25f, 0.4f, 0.2f}, 0.9f, 0.4f, 0.7f, 3, 1300.0f},
        {{0.7f, 0.5f, 0.8f, 0.6f, 0.65f, 1.0f, 0.4f, 0.4f}, 1.0f, 0.25f, 0.6f, 3, 2000.0f},
        {{0.6f, 0.3f, 0.5f, 0.6f, 0.2f, 0.5f, 0.1f, 1.0f}, 1.0f, 0.05f, 0.4f, 2, 1400.0f},
        {{0.3f, 0.9f, 0.6f, 0.5f, 0.7f, 0.2f, 1.0f, 0.1f}, 0.8f, 0.1f, 0.4f, 3, 1400.0f}};
    if (kind == CityKind::Custom) return;
    const Mix& m = kMix[static_cast<size_t>(kind)];
    s.districtAmount = m.d;
    s.buildingHeight = m.height;
    s.hills = m.hills;
    s.curves = m.curves;
    s.avenueEvery = m.avenue;
    s.sizeMeters = m.size;
}

CityPlan::CityPlan(const CitySettings& settings) : s_(settings) {
    ClampCitySettings(s_);
    seed_ = Hash(s_.seed, 7717, 0xC17Fu);
    extent_ = std::max(s_.sizeMeters * 0.5f / s_.blockSize, 1.5f);
}

float CityPlan::Line(int axis, int i) const {
    // Lines 0 and 1 hold the starting square, centred on the origin
    const float jitter = i == 0 || i == 1 ? 0.0f : (Hash01(i, axis, seed_ + 11u) - 0.5f) * 0.34f;
    return (static_cast<float>(i) - 0.5f + jitter) * s_.blockSize;
}

glm::vec2 CityPlan::Warp(const glm::vec2& q) const {
    const float k = 30.0f * s_.curves * Smooth(0.7f, 3.0f, glm::length(q) / s_.blockSize);
    return glm::vec2(Noise(q / 430.0f, seed_ + 21u), Noise(q / 430.0f, seed_ + 22u)) * k;
}

glm::vec2 CityPlan::Node(int i, int j) const {
    const glm::vec2 q(Line(0, i), Line(1, j));
    return q + Warp(q);
}

float CityPlan::StreetHeight(const glm::vec2& p) const {
    const float flat = Smooth(0.6f, 2.6f, glm::length(p) / s_.blockSize);
    if (flat <= 0.0f || s_.hills <= 0.0f) return -kCityCurb;
    return flat * s_.hills * (26.0f * Noise(p / 620.0f, seed_ + 31u) + 5.0f * Noise(p / 260.0f, seed_ + 32u)) - kCityCurb;
}

glm::vec2 CityPlan::Lattice(const glm::vec2& p) const {
    glm::vec2 q = p;
    for (int k = 0; k < 4; ++k) q = p - Warp(q);
    glm::vec2 out;
    for (int a = 0; a < 2; ++a) {
        int i = static_cast<int>(std::floor(q[a] / s_.blockSize + 0.5f));
        while (Line(a, i) > q[a]) --i;
        while (Line(a, i + 1) <= q[a]) ++i;
        out[a] = static_cast<float>(i) + (q[a] - Line(a, i)) / (Line(a, i + 1) - Line(a, i));
    }
    return out;
}

/// Distance to the centre in blocks, with rounded corners.
float CityPlan::Norm(const glm::vec2& q) const {
    const glm::vec2 d = glm::abs(q - glm::vec2(0.5f));
    return std::pow(std::pow(d.x, 3.0f) + std::pow(d.y, 3.0f), 1.0f / 3.0f);
}

bool CityPlan::Active(int i, int j, bool everything) const {
    if (everything && s_.infinite) return true;
    return Norm(glm::vec2(static_cast<float>(i) + 0.5f, static_cast<float>(j) + 0.5f)) <= extent_;
}

bool CityPlan::HasRoad(int i, int j, int dir) const {
    dir &= 3;
    if (dir >= 2) {
        const glm::ivec2 d = CityStep(dir);
        return HasRoad(i + d.x, j + d.y, dir - 2);
    }
    // Blocks on both sides of the street
    const bool a = Active(i, j), b = dir == 0 ? Active(i, j - 1) : Active(i - 1, j);
    if (!a && !b) return false;
    if (!a || !b || IsAvenue(i, j, dir)) return true; // Ring road
    // At most one street closed per crossing: the traffic always has a way out
    if (FloorMod(i + 2 * j, 5) != (dir == 0 ? 0 : 2)) return true;
    if (std::abs(i) <= 1 && std::abs(j) <= 1) return true;
    return Hash01(i * 2 + dir, j, seed_ + 41u) > s_.promenades * 0.7f;
}

bool CityPlan::IsAvenue(int i, int j, int dir) const {
    return FloorMod((dir & 1) ? i : j, s_.avenueEvery) == 0;
}

float CityPlan::HalfWidth(int i, int j, int dir) const { return IsAvenue(i, j, dir) ? 7.6f : 5.6f; }

bool CityPlan::HasSignals(int i, int j) const {
    int arms = 0;
    for (int d = 0; d < 4; ++d) arms += HasRoad(i, j, d);
    if (arms < 3) return false;
    const bool ax = IsAvenue(i, j, 0), ay = IsAvenue(i, j, 1);
    if (ax && ay) return true;
    const CityDistrict d = District(i, j);
    const bool busy = d == CityDistrict::Downtown || d == CityDistrict::OldTown || d == CityDistrict::Entertainment || d == CityDistrict::Shopping;
    return (ax || ay) && (busy || Hash01(i, j, seed_ + 51u) < 0.5f);
}

int CitySignalState(float time, float greenSeconds, int offset, int axis) {
    const float part = greenSeconds + kCityYellow + kCityAllRed, cycle = 2.0f * part;
    const float t = std::fmod(time + cycle * static_cast<float>(offset) / 16.0f + (axis ? part : 0.0f), cycle);
    return t < greenSeconds ? 2 : t < greenSeconds + kCityYellow ? 1 : 0;
}

int CityPlan::SignalOffset(int i, int j) const { return static_cast<int>(Hash(i, j, seed_ + 52u) & 15u); }

float CityPlan::ArmStart(int i, int j, int dir) const {
    const glm::vec2 n = Node(i, j);
    auto toward = [&](int d) {
        const glm::ivec2 s = CityStep(d);
        return glm::normalize(Node(i + s.x, j + s.y) - n);
    };
    const glm::vec2 d = toward(dir);
    const float h = HalfWidth(i, j, dir);
    float start = 1.0f;
    for (int side : {1, 3}) {
        if (!HasRoad(i, j, dir + side)) continue;
        const glm::vec2 e = toward(dir + side);
        const float s = std::max(std::abs(Cross(d, e)), 0.3f);
        start = std::max(start, (HalfWidth(i, j, (dir + side) & 3) + h * glm::dot(d, e)) / s + kCityCorner);
    }
    return start;
}

CityDistrict CityPlan::District(int i, int j, float* outCenter) const {
    const glm::vec2 q(static_cast<float>(i) + 0.5f, static_cast<float>(j) + 0.5f);
    // The heart of the city is at the origin. An endless city has more centres further away.
    float center = 1.0f - Norm(q) / std::max(extent_, 2.5f);
    if (s_.infinite) center = std::max(center, Smooth(0.15f, 0.65f, Noise(q / 15.0f, seed_ + 61u)) * Smooth(0.0f, -0.6f, center));
    center = Saturate(center + 0.1f * Noise(q / 2.6f, seed_ + 62u));
    if (outCenter) *outCenter = center;
    static const glm::vec2 kPlace[kCityDistrictCount] = { // Best distance to the centre, and how strict it is
        {0.0f, 0.34f}, {0.22f, 0.3f}, {0.45f, 0.3f}, {0.55f, 0.35f}, {0.68f, 0.28f}, {1.0f, 0.32f}, {0.12f, 0.24f}, {0.72f, 0.24f}};
    float best = -1.0f;
    int pick = 0;
    for (int d = 0; d < kCityDistrictCount; ++d) {
        const float amount = s_.districtAmount[static_cast<size_t>(d)];
        if (amount < 0.005f) continue;
        const float off = (center - kPlace[d].x) / kPlace[d].y;
        const float area = 0.55f + 0.45f * Noise(q / 3.4f, seed_ + 70u + static_cast<uint32_t>(d));
        const float score = amount * (std::exp(-0.5f * off * off) + 0.02f) * area;
        if (score > best) {
            best = score;
            pick = d;
        }
    }
    return static_cast<CityDistrict>(pick);
}

CityBlock CityPlan::Block(int i, int j) const {
    CityBlock b;
    b.i = i;
    b.j = j;
    b.seed = Hash(i, j, seed_ + 81u);
    b.node = {Node(i, j), Node(i + 1, j), Node(i + 1, j + 1), Node(i, j + 1)};
    const glm::ivec3 side[4] = {{i, j, 0}, {i + 1, j, 1}, {i, j + 1, 0}, {i, j, 1}}; // First crossing and direction
    b.district = District(i, j, &b.center);
    const bool green = b.district == CityDistrict::Suburb || b.district == CityDistrict::Humble;
    for (size_t k = 0; k < 4; ++k) {
        b.road[k] = HasRoad(side[k].x, side[k].y, side[k].z);
        b.avenue[k] = IsAvenue(side[k].x, side[k].y, side[k].z);
        b.half[k] = HalfWidth(side[k].x, side[k].y, side[k].z);
        b.walk[k] = b.avenue[k] ? 4.2f : (green ? 2.8f : 3.4f);
    }
    for (size_t k = 0; k < 4; ++k) {
        const size_t p = (k + 3) & 3, n = (k + 1) & 3;
        b.curb[k] = Inset(b.node[p], b.node[k], b.node[n], b.road[p] ? b.half[p] : 0.0f, b.road[k] ? b.half[k] : 0.0f); // A closed street is all pavement
        b.lot[k] = Inset(b.node[p], b.node[k], b.node[n], b.half[p] + b.walk[p], b.half[k] + b.walk[k]);
    }

    // Every group of 4 x 4 blocks has a park, a square, a public service and an open lot, always in different places
    if (i == 0 && j == 0) {
        b.use = CityUse::StartPlaza;
        return b;
    }
    const int gx = static_cast<int>(std::floor(static_cast<float>(i) / 4.0f)), gy = static_cast<int>(std::floor(static_cast<float>(j) / 4.0f));
    const int slot = FloorMod(FloorMod(i, 4) + 4 * FloorMod(j, 4) + static_cast<int>(Hash(gx, gy, seed_ + 82u) % 16u), 16);
    const uint32_t turn = Hash(gx, gy, seed_ + 83u);
    const bool factory = b.district == CityDistrict::Industrial;
    const float roll = Hash01(i, j, seed_ + 84u);
    switch (slot) {
    case 2: if (s_.parks > 0.05f) b.use = CityUse::Park; break;
    case 13: if (s_.parks > 0.35f) b.use = factory ? CityUse::Parking : CityUse::Plaza; break;
    case 7: {
        constexpr CityUse kService[6] = {CityUse::Hospital, CityUse::School, CityUse::Church, CityUse::Police, CityUse::FireStation, CityUse::Market};
        b.use = kService[(turn + static_cast<uint32_t>(gx + 2 * gy)) % 6u];
        break;
    }
    case 4: {
        constexpr CityUse kService[5] = {CityUse::Church, CityUse::Market, CityUse::School, CityUse::FireStation, CityUse::Hospital};
        if (roll < 0.6f) b.use = kService[(turn >> 8) % 5u];
        break;
    }
    case 10: {
        constexpr CityUse kOpen[4] = {CityUse::SportCourt, CityUse::GasStation, CityUse::Parking, CityUse::Construction};
        b.use = kOpen[(turn >> 16) % 4u];
        break;
    }
    case 15: if (roll < 0.35f) b.use = CityUse::GasStation; break;
    default:
        if (roll < 0.05f * (s_.parks - 1.0f)) b.use = CityUse::Park;
        break;
    }
    return b;
}

glm::ivec2 CityPlan::Locate(const glm::vec2& p) const {
    const glm::vec2 q = Lattice(p);
    const glm::ivec2 c(static_cast<int>(std::floor(q.x)), static_cast<int>(std::floor(q.y)));
    auto inside = [&](int i, int j) {
        const glm::vec2 n[4] = {Node(i, j), Node(i + 1, j), Node(i + 1, j + 1), Node(i, j + 1)};
        for (int k = 0; k < 4; ++k) {
            if (Cross(n[(k + 1) & 3] - n[k], p - n[k]) < 0.0f) return false;
        }
        return true;
    };
    if (inside(c.x, c.y)) return c;
    for (int y = -1; y <= 1; ++y) { // The bent lattice is only approximate next to the streets
        for (int x = -1; x <= 1; ++x) {
            if ((x || y) && inside(c.x + x, c.y + y)) return c + glm::ivec2(x, y);
        }
    }
    return c;
}

float CityPlan::Mask(const glm::vec2& p) const {
    if (s_.infinite) return 1.0f;
    return Smooth(extent_ + 3.4f, extent_ + 1.1f, Norm(Lattice(p)));
}

bool CityPlan::Covered(const glm::vec2& p, float& outInside) const {
    outInside = -1e3f;
    const glm::ivec2 c = Locate(p);
    if (Active(c.x, c.y)) {
        const glm::vec2 n[4] = {Node(c.x, c.y), Node(c.x + 1, c.y), Node(c.x + 1, c.y + 1), Node(c.x, c.y + 1)};
        auto side = [&](int i, int j, int dir) { return HasRoad(i, j, dir) ? HalfWidth(i, j, dir) : 0.0f; };
        const float half[4] = {side(c.x, c.y, 0), side(c.x + 1, c.y, 1), side(c.x, c.y + 1, 0), side(c.x, c.y, 1)};
        outInside = 1e3f;
        for (int k = 0; k < 4; ++k) {
            const glm::vec2 d = glm::normalize(n[(k + 1) & 3] - n[k]);
            outInside = std::min(outInside, Cross(d, p - n[k]) - half[k]);
        }
        return true;
    }
    // Outer half of the ring road
    for (int k = 0; k < 8; ++k) {
        const float a = static_cast<float>(k) * 0.785398f;
        const glm::ivec2 o = Locate(p + glm::vec2(std::cos(a), std::sin(a)) * 8.0f);
        if (Active(o.x, o.y)) return true;
    }
    return false;
}

} // namespace oge
