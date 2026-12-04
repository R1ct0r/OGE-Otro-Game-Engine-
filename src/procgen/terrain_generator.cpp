#include "procgen/terrain_generator.hpp"

#include "procgen/city_plan.hpp"
#include "procgen/terrain_noise.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <queue>

namespace oge {

using namespace procgen;

namespace {

constexpr float kRow = 0.8660254f; // Row height of a triangular lattice
constexpr int kNx[6] = {1, 0, -1, -1, 0, 1};
constexpr int kNy[6] = {0, 1, 1, 0, -1, -1};
constexpr float kValley = 58.0f;       // How far a river shapes the ground around it
constexpr float kWaterMargin = 150.0f; // Rivers are collected this far so ponds and paths can avoid them

uint64_t Key(int x, int y, int k = 0) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 34) ^ (static_cast<uint64_t>(static_cast<uint32_t>(y)) << 3) ^
           static_cast<uint64_t>(k);
}

struct BiomeClimate {
    float temperature, humidity, hills;
};
constexpr BiomeClimate kClimate[kTerrainBiomeCount] = {
    {0.52f, 0.46f, 0.75f}, // Meadow
    {0.50f, 0.74f, 1.00f}, // Forest
    {0.70f, 0.88f, 0.22f}, // Swamp
    {0.76f, 0.40f, 0.60f}, // Savanna
    {0.88f, 0.12f, 0.45f}, // Desert
    {0.26f, 0.64f, 1.10f}, // Taiga
    {0.08f, 0.42f, 0.80f}, // Tundra
    {0.38f, 0.24f, 1.60f}, // Highland
};

float SegmentDistance(const glm::vec2& p, const glm::vec2& a, const glm::vec2& b, float& t) {
    const glm::vec2 ab = b - a;
    const float l2 = glm::dot(ab, ab);
    t = l2 > 1e-8f ? Saturate(glm::dot(p - a, ab) / l2) : 0.0f;
    return glm::length(p - (a + ab * t));
}

struct WaterSegment {
    glm::vec2 a{0.0f}, b{0.0f};
    float la = 0.0f, lb = 0.0f; // Water level
    float ga = 0.0f, gb = 0.0f; // Same without waterfalls: shapes the valley
    float wa = 2.0f, wb = 2.0f; // Half width
    float depth = 1.0f;
    float speed = 0.0f;
    bool swim = false;
};

struct WaterBasin {
    glm::vec2 c{0.0f};
    float radius = 10.0f, level = 0.0f, depth = 2.0f, blend = 45.0f;
    uint32_t seed = 0;
    bool swim = false;
};

struct Hill {
    glm::vec2 c{0.0f};
    float radius = 60.0f, height = 20.0f, flatTop = 0.2f;
    glm::vec2 axis{1.0f, 0.0f};
    float stretch = 1.0f; // Ridges instead of round domes
    uint32_t seed = 0;
};

struct PathSegment {
    glm::vec3 a{0.0f}, b{0.0f};
};

float BasinShore(const glm::vec2& p, const WaterBasin& w) {
    return glm::length(p - w.c) -
           w.radius * (1.0f + 0.34f * Noise(p * (0.9f / w.radius), w.seed) + 0.1f * Noise(p * (3.1f / w.radius), w.seed + 7u));
}

} // namespace

struct TerrainGenerator::RiverEdge {
    std::vector<WaterSegment> segments;
    bool lake = false;
    WaterBasin basin;
    glm::vec2 lo{0.0f}, hi{0.0f};
};

struct TerrainGenerator::Context {
    std::vector<WaterSegment> rivers;
    std::vector<WaterBasin> basins;
    std::vector<Hill> hills;
    std::vector<PathSegment> paths;
};

template <typename T, typename F>
const T& TerrainGenerator::Once(SlotMap<T>& map, uint64_t key, F&& make) const {
    std::shared_ptr<Slot<T>> slot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto& s = map[key];
        if (!s) s = std::make_shared<Slot<T>>();
        slot = s;
    }
    std::call_once(slot->once, [&] { slot->value = make(); });
    return slot->value; // Slots live as long as the generator
}

int TerrainSample::MainBiome() const {
    return static_cast<int>(std::max_element(biome.begin(), biome.end()) - biome.begin());
}

void ClampTerrainSettings(TerrainSettings& s) {
    auto c = [](float& v, float lo, float hi) { v = std::isfinite(v) ? std::clamp(v, lo, hi) : lo; };
    c(s.baseSizeMeters, 256.0f, 2048.0f);
    s.baseSizeMeters = std::round(s.baseSizeMeters / 128.0f) * 128.0f;
    c(s.startFlatRadius, 4.0f, 40.0f);
    c(s.hillHeight, 0.0f, 40.0f);
    c(s.mountainHeight, 0.0f, 300.0f);
    c(s.mountainAmount, 0.0f, 1.0f);
    c(s.reliefScale, 0.5f, 2.0f);
    c(s.cliffAmount, 0.0f, 1.0f);
    c(s.landmarkHills, 0.0f, 1.0f);
    c(s.biomeSize, 0.3f, 3.0f);
    for (auto& v : s.biomeAmount) c(v, 0.0f, 1.0f);
    c(s.riverAmount, 0.0f, 1.0f);
    c(s.riverWidth, 0.5f, 2.5f);
    c(s.waterfallAmount, 0.0f, 1.0f);
    c(s.lakeSize, 0.0f, 1.6f);
    c(s.pondAmount, 0.0f, 1.0f);
    c(s.seaAmount, 0.0f, 1.0f);
    c(s.swimMinMeters, 2.0f, 60.0f);
    c(s.treeDensity, 0.0f, 2.0f);
    c(s.plantDensity, 0.0f, 2.0f);
    c(s.rockDensity, 0.0f, 2.0f);
    c(s.grassDensity, 0.0f, 2.0f);
    c(s.grassHeight, 0.4f, 2.0f);
    c(s.pathWidth, 1.5f, 8.0f);
    c(s.pathDensity, 0.0f, 1.0f);
    s.season = std::clamp(s.season, 0, 3);
    s.weather = std::clamp(s.weather, 0, kTerrainWeatherCount - 1);
    c(s.seasonMinutes, 0.5f, 120.0f);
    c(s.weatherMinutes, 0.5f, 60.0f);
    c(s.haze, 0.0f, 1.0f);
    c(s.windStrength, 0.0f, 1.0f);
    c(s.viewDistance, 300.0f, 2500.0f);
    c(s.treeDistance, 120.0f, 800.0f);
    c(s.grassDistance, 0.0f, 100.0f);
}

TerrainGenerator::TerrainGenerator(const TerrainSettings& settings, std::shared_ptr<const CityPlan> city) : s_(settings), city_(std::move(city)) {
    ClampTerrainSettings(s_);
    seed_ = static_cast<uint32_t>(s_.seed) * 7919u + 17u;
    nodeSpacing_ = Lerp(330.0f, 150.0f, s_.pathDensity);
    macro0_ = Macro(glm::vec2(0.0f));
    sea_ = (s_.seaAmount > 0.01f) ? -Lerp(34.0f, 7.0f, s_.seaAmount) : -1e6f;
}

// ---------------------------------------------------------------------------------------------- Relief and climate

float TerrainGenerator::MountainMask(const glm::vec2& p) const {
    if (s_.mountainAmount < 0.01f) return 0.0f;
    const float n = Fbm(p / (1150.0f * s_.reliefScale), 2, seed_ + 11u) * 1.25f;
    const float t = Lerp(0.75f, -0.35f, s_.mountainAmount);
    return Smooth(t - 0.22f, t + 0.40f, n) * Smooth(130.0f, 420.0f, glm::length(p));
}

float TerrainGenerator::Macro(const glm::vec2& p) const {
    const float land = Fbm(p / (1900.0f * s_.reliefScale), 2, seed_ + 3u) * 46.0f + Noise(p / (640.0f * s_.reliefScale), seed_ + 5u) * 9.0f;
    return land + MountainMask(p) * s_.mountainHeight * 0.38f - macro0_;
}

void TerrainGenerator::Climate(const glm::vec2& p, float macro, float mountain, TerrainSample& out) const {
    const float scale = 1250.0f * s_.biomeSize;
    const glm::vec2 q = p + glm::vec2(Noise(p / 170.0f, seed_ + 21u), Noise(p / 170.0f, seed_ + 22u)) * 26.0f;
    out.temperature = 0.5f + 1.15f * Fbm(q / scale, 2, seed_ + 23u) - std::max(macro, 0.0f) * 0.0035f;
    out.humidity = 0.5f + 1.15f * Fbm(q / (scale * 0.85f), 2, seed_ + 29u);
    // The closest climate wins; borders stay soft
    float best = 1e9f, score[kTerrainBiomeCount];
    for (int i = 0; i < kTerrainBiomeCount; ++i) {
        const float amount = s_.biomeAmount[static_cast<size_t>(i)];
        const float dt = out.temperature - kClimate[i].temperature, dh = out.humidity - kClimate[i].humidity;
        score[i] = dt * dt + dh * dh + (1.0f - amount) * 0.16f;
        if (i == static_cast<int>(TerrainBiome::Highland)) score[i] += 0.05f - mountain * 0.16f;
        if (amount < 0.01f) score[i] = 1e8f;
        best = std::min(best, score[i]);
    }
    float sum = 0.0f;
    for (int i = 0; i < kTerrainBiomeCount; ++i) {
        const float w = (best > 1e7f) ? (i == 0 ? 1.0f : 0.0f) : std::exp(-(score[i] - best) * 95.0f);
        out.biome[static_cast<size_t>(i)] = w;
        sum += w;
    }
    for (auto& w : out.biome) w /= sum;
}

float TerrainGenerator::BaseHeight(const glm::vec2& p, const Context& ctx, TerrainSample& out) const {
    const float macro = Macro(p);
    const float mountain = MountainMask(p);
    Climate(p, macro, mountain, out);
    float hillMul = 0.0f;
    for (int i = 0; i < kTerrainBiomeCount; ++i) hillMul += out.biome[static_cast<size_t>(i)] * kClimate[i].hills;

    const float rs = s_.reliefScale;
    float h = macro;
    h += FbmEroded(p / (190.0f * rs), 4, seed_ + 41u) * s_.hillHeight * 1.5f * hillMul;
    h += Fbm(p / 23.0f, 2, seed_ + 43u) * 0.55f * (0.4f + hillMul);
    if (mountain > 0.001f) {
        const glm::vec2 warp(Noise(p / 260.0f, seed_ + 51u), Noise(p / 260.0f, seed_ + 52u));
        h += Ridged((p + warp * 55.0f) / (430.0f * rs), 4, seed_ + 53u) * s_.mountainHeight * 1.15f * mountain;
    }
    const float desert = out.biome[static_cast<size_t>(TerrainBiome::Desert)];
    if (desert > 0.02f) {
        const float d = 1.0f - std::abs(Noise(glm::vec2(p.x * 0.6f + p.y * 0.35f, p.y * 1.1f - p.x * 0.2f) / 62.0f, seed_ + 57u));
        h += d * d * 5.0f * desert;
    }
    for (const Hill& k : ctx.hills) {
        const glm::vec2 d = p - k.c;
        const float r = glm::length(glm::vec2(glm::dot(d, k.axis), (d.y * k.axis.x - d.x * k.axis.y) * k.stretch)) / k.radius;
        if (r >= 1.35f) continue;
        const float shape = 0.26f * Noise(p / (k.radius * 0.75f), k.seed) + 0.07f * Noise(p / 19.0f, k.seed + 3u);
        h += k.height * (1.0f - Smooth(k.flatTop, 1.0f, r + shape));
    }
    // Natural steps: ledges and small cliffs the player can read and walk around
    if (s_.cliffAmount > 0.01f) {
        const float zone = Smooth(0.14f, 0.5f, Noise(p / 210.0f, seed_ + 61u) + 0.12f * mountain) * s_.cliffAmount;
        if (zone > 0.001f) {
            constexpr float kStep = 11.0f;
            const float t = (h + 6.5f * Noise(p / 120.0f, seed_ + 63u) + 1.6f * Noise(p / 33.0f, seed_ + 64u)) / kStep;
            const float fr = t - std::floor(t);
            h += zone * (Smooth(0.36f, 0.64f, fr) - fr) * kStep * 0.92f;
        }
    }
    return Lerp(-0.04f, h, Smooth(s_.startFlatRadius, s_.startFlatRadius + 62.0f, glm::length(p)));
}

// --------------------------------------------------------------------------------------------------- Rivers and lakes
//
// A jittered triangular lattice of sites; each one drains to its lowest neighbour. Rivers therefore always run
// downhill, join on their way, never cross, and end in a lake or in the sea.

glm::vec2 TerrainGenerator::SitePos(int ix, int iy) const {
    const float s = siteSpacing_;
    // The origin sits in the middle of a triangle, far from every river
    const bool nearStart = (ix == 0 && iy == 0) || (ix == 1 && iy == 0) || (ix == 0 && iy == 1);
    const float j = (nearStart ? 0.04f : 0.21f) * s;
    const uint32_t seed = seed_ + 71u;
    return glm::vec2((static_cast<float>(ix) + 0.5f * static_cast<float>(iy) - 0.5f) * s,
                     (static_cast<float>(iy) - 1.0f / 3.0f) * s * kRow) +
           glm::vec2(Hash01(ix, iy, seed) * 2.0f - 1.0f, Hash01(ix, iy, seed + 1u) * 2.0f - 1.0f) * j;
}

float TerrainGenerator::SiteLevel(int ix, int iy) const {
    return Once(siteLevels_, Key(ix, iy), [&] { return Macro(SitePos(ix, iy)) - 3.0f + Hash01(ix, iy, seed_ + 73u) * 0.01f; });
}

int TerrainGenerator::SiteDown(int ix, int iy) const {
    float best = SiteLevel(ix, iy);
    if (best <= sea_) return -1;
    int dir = -1;
    for (int d = 0; d < 6; ++d) {
        const float l = SiteLevel(ix + kNx[d], iy + kNy[d]);
        if (l < best) {
            best = l;
            dir = d;
        }
    }
    return dir;
}

int TerrainGenerator::SiteFlow(int ix, int iy, int depth) const {
    int n = 1;
    if (depth <= 0) return n;
    for (int d = 0; d < 6; ++d) {
        const int nx = ix + kNx[d], ny = iy + kNy[d];
        if (SiteDown(nx, ny) == (d + 3) % 6) n += SiteFlow(nx, ny, depth - 1);
    }
    return n;
}

std::shared_ptr<const TerrainGenerator::RiverEdge> TerrainGenerator::Edge(int ix, int iy) const {
    return Once(edges_, Key(ix, iy), [&] { return BuildEdge(ix, iy); });
}

std::shared_ptr<const TerrainGenerator::RiverEdge> TerrainGenerator::BuildEdge(int ix, int iy) const {
    auto e = std::make_shared<RiverEdge>();
    const glm::vec2 a = SitePos(ix, iy);
    const float la = SiteLevel(ix, iy);
    const int down = SiteDown(ix, iy);
    const int minFlow = std::max(1, static_cast<int>(std::lround(Lerp(4.0f, 1.0f, s_.riverAmount))));
    const bool rivers = s_.riverAmount > 0.01f;
    const int flow = SiteFlow(ix, iy, 4);
    Rng rng(Hash(ix, iy, seed_ + 81u));
    e->lo = e->hi = a;
    if (down < 0) {
        const bool fed = rivers && flow > minFlow;
        if (la > sea_ + 0.5f && (s_.lakeSize > 0.02f || fed)) {
            e->lake = true;
            WaterBasin& b = e->basin;
            b.c = a;
            b.radius = std::max(s_.lakeSize * rng.Range(34.0f, 82.0f), 9.0f);
            b.level = la;
            b.seed = rng.Next();
            b.swim = b.radius * 1.5f >= s_.swimMinMeters;
            b.depth = b.swim ? Lerp(2.4f, 7.0f, Saturate(b.radius / 80.0f)) : 0.6f;
            e->lo = a - glm::vec2(b.radius * 1.5f);
            e->hi = a + glm::vec2(b.radius * 1.5f);
        }
        return e;
    }
    if (!rivers || flow < minFlow) return e;

    const int bx = ix + kNx[down], by = iy + kNy[down];
    const glm::vec2 ab = SitePos(bx, by) - a;
    const float drop = std::max(la - std::max(SiteLevel(bx, by), sea_), 0.0f);
    const float len = glm::length(ab);
    const glm::vec2 side(-ab.y / len, ab.x / len);
    const float w0 = s_.riverWidth * (1.5f + 0.95f * std::sqrt(static_cast<float>(flow)));
    const float w1 = s_.riverWidth * (1.5f + 0.95f * std::sqrt(static_cast<float>(flow + 1)));
    const uint32_t meander = rng.Next();

    // The drop gathers in waterfalls between calm stretches
    std::vector<float> ts, falls;
    constexpr int kPoints = 30;
    for (int i = 0; i <= kPoints; ++i) ts.push_back(static_cast<float>(i) / kPoints);
    const float fallDrop = (drop > 3.0f && s_.waterfallAmount > 0.01f) ? drop * s_.waterfallAmount * 0.9f : 0.0f;
    const int count = (fallDrop > 2.0f) ? std::clamp(static_cast<int>(std::lround(fallDrop / 6.5f)), 1, 6) : 0;
    const float half = 0.9f / len;
    for (int i = 0; i < count; ++i) {
        const float t = 0.16f + 0.68f * (static_cast<float>(i) + rng.Range(0.25f, 0.75f)) / static_cast<float>(count);
        falls.push_back(t);
        ts.push_back(t - half);
        ts.push_back(t + half);
    }
    std::sort(ts.begin(), ts.end());
    auto point = [&](float t) {
        const float bend = Noise(glm::vec2(t * 3.1f, 0.37f), meander) * 0.13f + Noise(glm::vec2(t * 8.3f, 5.1f), meander) * 0.035f;
        return a + ab * t + side * (std::sin(t * 3.14159265f) * bend * len);
    };
    auto level = [&](float t) {
        float l = la - (drop - (count ? fallDrop : 0.0f)) * t;
        for (float f : falls) l -= fallDrop / static_cast<float>(count) * Saturate((t - (f - half)) / (2.0f * half));
        return l;
    };
    auto width = [&](float t) {
        float w = Lerp(w0, w1, t);
        for (float f : falls) {
            if (t > f) w += 2.2f * (1.0f - Smooth(0.0f, 9.0f, (t - f) * len)); // Pool under the fall
        }
        return w;
    };
    e->lo = glm::vec2(1e9f);
    e->hi = glm::vec2(-1e9f);
    for (size_t i = 0; i + 1 < ts.size(); ++i) {
        if (ts[i + 1] - ts[i] < 1e-5f) continue;
        WaterSegment s;
        s.a = point(ts[i]);
        s.b = point(ts[i + 1]);
        s.la = level(ts[i]);
        s.lb = level(ts[i + 1]);
        s.ga = la - drop * ts[i];
        s.gb = la - drop * ts[i + 1];
        s.wa = width(ts[i]);
        s.wb = width(ts[i + 1]);
        s.swim = 2.0f * w0 >= s_.swimMinMeters;
        s.depth = s.swim ? std::clamp(1.1f + w0 * 0.32f, 2.0f, 3.6f) : 0.55f;
        s.speed = std::clamp(0.35f + (s.la - s.lb) / std::max(glm::length(s.b - s.a), 0.1f) * 9.0f, 0.35f, 3.0f);
        e->lo = glm::min(e->lo, glm::min(s.a, s.b) - glm::vec2(s.wa));
        e->hi = glm::max(e->hi, glm::max(s.a, s.b) + glm::vec2(s.wa));
        e->segments.push_back(s);
    }
    return e;
}

void TerrainGenerator::ApplyWater(const glm::vec2& p, const Context& ctx, TerrainSample& out) const {
    const float h0 = out.height;
    float nearLevel = 0.0f, depth = 1.0f, slope = 6.0f;
    float influence = 0.0f, sumW = 0.0f, sumL = 0.0f;
    auto add = [&](float sd, float level, float valley, float blend, float d, float edge, bool swim, const glm::vec2& flow) {
        const float inf = 1.0f - Smooth(0.0f, blend, sd);
        if (inf > 0.0f) {
            const float q = 1.0f / (1.0f + std::max(sd, 0.0f));
            const float w = inf * q * q * q;
            sumW += w;
            sumL += w * valley;
            influence = std::max(influence, inf);
        }
        if (sd < out.shore) {
            out.shore = sd;
            nearLevel = level;
            depth = d;
            slope = edge;
            out.swimmable = swim;
            out.flow = flow;
        }
    };
    for (const auto& s : ctx.rivers) {
        float t = 0.0f;
        const float d = SegmentDistance(p, s.a, s.b, t);
        const float w = Lerp(s.wa, s.wb, t);
        if (d > w + kValley) continue;
        const glm::vec2 dir = s.b - s.a;
        const float l = glm::length(dir);
        add(d - w, Lerp(s.la, s.lb, t), Lerp(s.ga, s.gb, t), kValley, s.depth, w, s.swim, l > 1e-4f ? dir / l * s.speed : glm::vec2(0.0f));
    }
    for (const auto& b : ctx.basins) add(BasinShore(p, b), b.level, b.level, b.blend, b.depth, std::min(b.radius, 11.0f), b.swim, glm::vec2(0.0f));

    float h = h0;
    if (influence > 0.0f && sumW > 0.0f) {
        const float level = Lerp(nearLevel, sumL / sumW, Smooth(1.5f, 20.0f, out.shore));
        if (out.shore >= 0.0f) {
            const float bank = level + out.shore * 0.11f;
            h = Lerp(h0, bank, influence);
            if (out.shore < 6.0f) h = std::max(h, bank - Smooth(3.0f, 6.0f, out.shore) * 4.0f); // The bank always holds the water
        } else {
            const float t = Saturate(-out.shore / slope);
            h = level - depth * (1.0f - (1.0f - t) * (1.0f - t)) + 0.12f * Noise(p / 3.1f, seed_ + 91u) * t;
        }
        out.waterLevel = level;
    }
    if (h < sea_ + 12.0f) {
        const float seaShore = (h - sea_) * 4.5f;
        const bool inOtherWater = out.shore < 0.0f && out.waterLevel > sea_ + 0.05f;
        if (!inOtherWater && seaShore < out.shore) {
            if (h >= sea_) h = sea_ + (h - sea_) * Lerp(0.45f, 1.0f, Smooth(0.0f, 6.0f, h - sea_)); // Beach
            out.shore = seaShore;
            out.waterLevel = sea_;
            out.swimmable = true;
            out.flow = glm::vec2(0.0f);
        }
    }
    out.height = h;
}

// -------------------------------------------------------------------------------------------------------------- Paths

glm::ivec2 TerrainGenerator::PathNeighbour(int ix, int iy, int dir) {
    return glm::ivec2(ix + kNx[dir], iy + kNy[dir]);
}

TerrainPathNode TerrainGenerator::PathNode(int ix, int iy) const {
    return Once(pathNodes_, Key(ix, iy), [&] {
        TerrainPathNode n;
        if (ix == 0 && iy == 0) { // The player starts next to a path
            n.pos = glm::vec2(0.0f, -0.45f * s_.startFlatRadius);
            n.valid = true;
            return n;
        }
        const float s = nodeSpacing_;
        const glm::vec2 base((static_cast<float>(ix) + 0.5f * static_cast<float>(iy)) * s, static_cast<float>(iy) * s * kRow);
        Rng rng(Hash(ix, iy, seed_ + 101u));
        const auto ctx = Gather(base - glm::vec2(0.25f * s + 4.0f), base + glm::vec2(0.25f * s + 4.0f), false);
        float best = 1e9f;
        for (int k = 0; k < 6; ++k) {
            const glm::vec2 p = base + glm::vec2(rng.Range(-1.0f, 1.0f), rng.Range(-1.0f, 1.0f)) * (0.24f * s);
            const TerrainSample a = Sample(p, *ctx);
            const float dx = Sample(p + glm::vec2(4.0f, 0.0f), *ctx).height - a.height;
            const float dy = Sample(p + glm::vec2(0.0f, 4.0f), *ctx).height - a.height;
            const float cost = std::abs(dx) + std::abs(dy) + (a.shore < 8.0f ? 50.0f : 0.0f) + (a.shore < 1.0f ? 500.0f : 0.0f);
            if (cost < best) {
                best = cost;
                n.pos = p;
                n.valid = cost < 400.0f;
            }
        }
        return n;
    });
}

float TerrainGenerator::PathCost(int ax, int ay, int bx, int by) const {
    int dir = 0;
    for (int d = 0; d < 6; ++d) {
        if (ax + kNx[d] == bx && ay + kNy[d] == by) dir = d;
    }
    if (dir >= 3) return PathCost(bx, by, ax, ay);
    return Once(pathCosts_, Key(ax, ay, dir), [&] {
        const TerrainPathNode a = PathNode(ax, ay), b = PathNode(bx, by);
        if (!a.valid || !b.valid) return 1e9f;
        const auto ctx = Gather(glm::min(a.pos, b.pos), glm::max(a.pos, b.pos), false);
        const float len = glm::length(b.pos - a.pos);
        float cost = len * (1.0f + 0.35f * Hash01(ax, ay, seed_ + 103u + static_cast<uint32_t>(dir)));
        float prev = Sample(a.pos, *ctx).height;
        constexpr int kSteps = 14;
        for (int i = 1; i <= kSteps; ++i) {
            const TerrainSample q = Sample(a.pos + (b.pos - a.pos) * (static_cast<float>(i) / kSteps), *ctx);
            cost += std::abs(q.height - prev) * 5.0f;
            if (q.UnderWater()) cost += len / kSteps * 7.0f;
            prev = q.height;
        }
        return cost;
    });
}

bool TerrainGenerator::PathKept(int ix, int iy, int dir) const {
    const glm::ivec2 b = PathNeighbour(ix, iy, dir);
    const float c = PathCost(ix, iy, b.x, b.y);
    if (c >= 1e8f) return false;
    // Dropping only the worst side of each triangle never disconnects the network
    for (int side : {1, 5}) {
        const glm::ivec2 t = PathNeighbour(ix, iy, (dir + side) % 6);
        const float c1 = PathCost(ix, iy, t.x, t.y), c2 = PathCost(b.x, b.y, t.x, t.y);
        if (c1 < 1e8f && c2 < 1e8f && c > c1 && c > c2) return false;
    }
    return true;
}

std::shared_ptr<const TerrainPathRoute> TerrainGenerator::PathEdge(int ix, int iy, int dir) const {
    if (!s_.paths) return nullptr;
    return Once(routes_, Key(ix, iy, dir), [&]() -> std::shared_ptr<const TerrainPathRoute> {
        if (!PathKept(ix, iy, dir)) return nullptr;
        const glm::ivec2 b = PathNeighbour(ix, iy, dir);
        return BuildRoute(PathNode(ix, iy).pos, PathNode(b.x, b.y).pos, Hash(ix, iy, seed_ + 107u + static_cast<uint32_t>(dir)));
    });
}

std::shared_ptr<const TerrainPathRoute> TerrainGenerator::BuildRoute(const glm::vec2& a, const glm::vec2& b, uint32_t seed) const {
    // Cheapest walk between both ends on a grid: avoids slopes and crosses water by the shortest place
    const float len = glm::length(b - a);
    const glm::vec2 u = (b - a) / len, v(-u.y, u.x);
    constexpr float kCell = 7.0f;
    const int nu = static_cast<int>(std::ceil(len / kCell)) + 1;
    const float cu = len / static_cast<float>(nu - 1);
    const int half = std::max(3, static_cast<int>(len * 0.36f / kCell));
    const int nv = 2 * half + 1;
    auto pos = [&](int i, int j) { return a + u * (cu * static_cast<float>(i)) + v * (kCell * static_cast<float>(j - half)); };
    glm::vec2 lo(1e9f), hi(-1e9f);
    for (int i : {0, nu - 1}) {
        for (int j : {0, nv - 1}) {
            lo = glm::min(lo, pos(i, j));
            hi = glm::max(hi, pos(i, j));
        }
    }
    const auto ctx = Gather(lo - glm::vec2(4.0f), hi + glm::vec2(4.0f), false);
    const size_t n = static_cast<size_t>(nu) * static_cast<size_t>(nv);
    std::vector<float> height(n), wet(n);
    for (int i = 0; i < nu; ++i) {
        for (int j = 0; j < nv; ++j) {
            const TerrainSample q = Sample(pos(i, j), *ctx);
            const size_t id = static_cast<size_t>(i * nv + j);
            height[id] = q.UnderWater() ? q.waterLevel : q.height;
            wet[id] = q.shore < 0.5f ? 9.0f : (q.shore < 4.0f ? 1.5f : 0.0f);
        }
    }
    std::vector<float> cost(n, 1e9f);
    std::vector<int> from(n, -1);
    std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>, std::greater<>> open;
    const int startId = half, goal = (nu - 1) * nv + half;
    cost[static_cast<size_t>(startId)] = 0.0f;
    open.emplace(0.0f, startId);
    while (!open.empty()) {
        const auto [c, id] = open.top();
        open.pop();
        if (id == goal) break;
        if (c > cost[static_cast<size_t>(id)]) continue;
        const int i = id / nv, j = id % nv;
        for (int di = -1; di <= 1; ++di) {
            for (int dj = -1; dj <= 1; ++dj) {
                const int ni = i + di, nj = j + dj;
                if ((di == 0 && dj == 0) || ni < 0 || nj < 0 || ni >= nu || nj >= nv) continue;
                const size_t nid = static_cast<size_t>(ni * nv + nj);
                const float d = std::sqrt(static_cast<float>(di * di) * cu * cu + static_cast<float>(dj * dj) * kCell * kCell);
                const float grade = std::abs(height[nid] - height[static_cast<size_t>(id)]) / d;
                const float nc = c + d * (1.0f + 0.35f * Hash01(ni, nj, seed) + grade * grade * 55.0f + wet[nid]);
                if (nc < cost[nid]) {
                    cost[nid] = nc;
                    from[nid] = id;
                    open.emplace(nc, static_cast<int>(nid));
                }
            }
        }
    }
    std::vector<glm::vec2> line;
    for (int id = goal; id >= 0; id = from[static_cast<size_t>(id)]) line.push_back(pos(id / nv, id % nv));
    std::reverse(line.begin(), line.end());
    for (int pass = 0; pass < 3; ++pass) { // Rounded bends
        std::vector<glm::vec2> next = line;
        for (size_t i = 1; i + 1 < line.size(); ++i) next[i] = line[i] * 0.5f + (line[i - 1] + line[i + 1]) * 0.25f;
        line.swap(next);
    }

    std::vector<glm::vec2> pts{line.front()};
    for (size_t i = 1; i < line.size(); ++i) {
        const int k = std::max(1, static_cast<int>(std::lround(glm::length(line[i] - line[i - 1]) / 3.5f)));
        for (int q = 1; q <= k; ++q) pts.push_back(line[i - 1] + (line[i] - line[i - 1]) * (static_cast<float>(q) / static_cast<float>(k)));
    }
    const size_t m = pts.size();
    std::vector<float> z(m), level(m, -1e9f);
    std::vector<uint8_t> water(m, 0), pinned(m, 0);
    for (size_t i = 0; i < m; ++i) {
        const TerrainSample q = Sample(pts[i], *ctx);
        z[i] = q.height;
        water[i] = (q.shore < 1.0f && q.waterLevel > -1e8f) ? 1 : 0;
        if (q.shore < 8.0f) level[i] = q.waterLevel;
    }
    water.front() = water.back() = 0;
    pinned.front() = pinned.back() = 1;
    for (size_t i = 1; i + 1 < m; ++i) {
        if (!water[i]) continue;
        size_t e = i;
        while (e + 2 < m && water[e + 1]) ++e;
        float top = -1e9f;
        for (size_t k = i - 1; k <= e + 1; ++k) top = std::max(top, level[k]);
        for (size_t k : {i - 1, e + 1}) { // Both banks lift the deck over the water
            z[k] = std::max(z[k], top + 0.55f);
            pinned[k] = 1;
        }
        for (size_t k = i; k <= e; ++k) {
            z[k] = Lerp(z[i - 1], z[e + 1], static_cast<float>(k - i + 1) / static_cast<float>(e - i + 2));
            pinned[k] = 1;
        }
        i = e;
    }
    for (int pass = 0; pass < 24; ++pass) {
        std::vector<float> next = z;
        for (size_t i = 1; i + 1 < m; ++i) {
            if (!pinned[i]) next[i] = z[i] * 0.4f + (z[i - 1] + z[i + 1]) * 0.3f;
        }
        z.swap(next);
    }
    auto r = std::make_shared<TerrainPathRoute>();
    r->lo = glm::vec2(1e9f);
    r->hi = glm::vec2(-1e9f);
    for (size_t i = 0; i < m; ++i) {
        r->points.emplace_back(pts[i], z[i]);
        r->overWater.push_back((i + 1 < m && (water[i] || water[i + 1])) ? 1 : 0);
        r->lo = glm::min(r->lo, pts[i]);
        r->hi = glm::max(r->hi, pts[i]);
    }
    for (size_t i = 0; i + 1 < m; ++i) {
        if (!r->overWater[i]) continue;
        size_t e = i;
        while (e + 1 < m && r->overWater[e]) ++e;
        r->bridges.push_back({r->points[i], r->points[e], std::max(2.2f, s_.pathWidth * 0.85f)});
        i = e;
    }
    for (const auto& br : r->bridges) {
        if (glm::length(br.b - br.a) > 80.0f) return nullptr; // No path across open sea
    }
    return r;
}

void TerrainGenerator::PathNodesIn(const glm::vec2& lo, const glm::vec2& hi, std::vector<glm::ivec2>& out) const {
    out.clear();
    const float s = nodeSpacing_, row = s * kRow;
    const int y0 = static_cast<int>(std::floor(lo.y / row)), y1 = static_cast<int>(std::ceil(hi.y / row));
    for (int y = y0; y <= y1; ++y) {
        const float off = 0.5f * static_cast<float>(y);
        const int x0 = static_cast<int>(std::floor(lo.x / s - off)), x1 = static_cast<int>(std::ceil(hi.x / s - off));
        for (int x = x0; x <= x1; ++x) out.emplace_back(x, y);
    }
}

void TerrainGenerator::ApplyPaths(const glm::vec2& p, const Context& ctx, TerrainSample& out) const {
    if (ctx.paths.empty() || out.shore < 0.0f) return;
    const float half = s_.pathWidth * 0.5f;
    float best = 1e9f, sumW = 0.0f, sumZ = 0.0f;
    for (const auto& s : ctx.paths) {
        float t = 0.0f;
        const float d = SegmentDistance(p, glm::vec2(s.a), glm::vec2(s.b), t);
        if (d > half + 7.0f) continue;
        best = std::min(best, d);
        const float q = 1.0f / (0.6f + d);
        const float w = q * q * q * q * (1.0f - Smooth(half + 5.0f, half + 7.0f, d));
        sumW += w;
        sumZ += w * Lerp(s.a.z, s.b.z, t);
    }
    if (sumW <= 0.0f) return;
    out.pathDist = best - half;
    float h = Lerp(sumZ / sumW, out.height, Smooth(half * 0.8f, half + 5.5f, best));
    if (out.shore < 8.0f && out.waterLevel > -1e8f) h = std::max(h, std::min(out.height, out.waterLevel + 0.15f));
    out.height = h;
    const float edge = 0.35f * Noise(p / 1.7f, seed_ + 111u) + 0.25f * Noise(p / 5.3f, seed_ + 112u);
    out.path = 1.0f - Smooth(half * 0.62f, half * 1.12f, best + edge);
}

// ----------------------------------------------------------------------------------------------------------- Sampling

std::shared_ptr<const TerrainGenerator::Context> TerrainGenerator::Gather(const glm::vec2& lo, const glm::vec2& hi, bool withPaths) const {
    auto c = std::make_shared<Context>();
    auto overlaps = [&](const glm::vec2& a, const glm::vec2& b, float m) {
        return a.x - m <= hi.x && a.y - m <= hi.y && b.x + m >= lo.x && b.y + m >= lo.y;
    };
    {
        const float s = siteSpacing_, row = s * kRow;
        const float reach = s * 1.35f + kWaterMargin;
        const int y0 = static_cast<int>(std::floor((lo.y - reach) / row)), y1 = static_cast<int>(std::ceil((hi.y + reach) / row)) + 1;
        for (int y = y0; y <= y1; ++y) {
            const float off = 0.5f * static_cast<float>(y) - 0.5f;
            const int x0 = static_cast<int>(std::floor((lo.x - reach) / s - off)), x1 = static_cast<int>(std::ceil((hi.x + reach) / s - off));
            for (int x = x0; x <= x1; ++x) {
                const auto e = Edge(x, y);
                if (!overlaps(e->lo, e->hi, kWaterMargin)) continue;
                if (e->lake) c->basins.push_back(e->basin);
                for (const auto& q : e->segments) {
                    if (overlaps(glm::min(q.a, q.b), glm::max(q.a, q.b), kWaterMargin)) c->rivers.push_back(q);
                }
            }
        }
    }

    // Isolated hills between the meeting points of the paths
    if (s_.landmarkHills > 0.01f) {
        const float s = nodeSpacing_, row = s * kRow;
        const float m = s * 0.57f + 34.0f;
        const int y0 = static_cast<int>(std::floor((lo.y - m) / row)) - 1, y1 = static_cast<int>(std::ceil((hi.y + m) / row));
        for (int y = y0; y <= y1; ++y) {
            const float off = 0.5f * static_cast<float>(y);
            const int x0 = static_cast<int>(std::floor((lo.x - m) / s - off)) - 1, x1 = static_cast<int>(std::ceil((hi.x + m) / s - off));
            for (int x = x0; x <= x1; ++x) {
                for (int k = 0; k < 2; ++k) {
                    Rng rng(Hash(x, y, seed_ + 121u + static_cast<uint32_t>(k)));
                    if (rng.F() > s_.landmarkHills * 0.45f) continue;
                    Hill q;
                    q.c = glm::vec2((static_cast<float>(x) + off + (k ? 1.0f : 0.5f)) * s, (static_cast<float>(y) + (k ? 2.0f : 1.0f) / 3.0f) * row);
                    q.radius = s * rng.Range(0.20f, 0.42f);
                    q.height = q.radius * rng.Range(0.12f, 0.42f);
                    q.flatTop = rng.Range(0.0f, 0.35f);
                    const float ang = rng.Range(0.0f, 3.14159265f);
                    q.axis = glm::vec2(std::cos(ang), std::sin(ang));
                    q.stretch = rng.Range(1.0f, 2.1f);
                    q.seed = rng.Next();
                    if (glm::length(q.c) < q.radius * 1.35f + s_.startFlatRadius + 12.0f) continue;
                    if (overlaps(q.c, q.c, q.radius * 1.35f + 34.0f)) c->hills.push_back(q);
                }
            }
        }
    }

    // Ponds: only on gentle ground away from rivers and lakes
    if (s_.pondAmount > 0.01f) {
        constexpr float kGrid = 150.0f;
        constexpr float kReach = 34.0f;
        std::vector<WaterBasin> ponds;
        auto cell = [](float v) { return static_cast<int>(std::floor(v / kGrid)); };
        for (int y = cell(lo.y - kReach); y <= cell(hi.y + kReach); ++y) {
            for (int x = cell(lo.x - kReach); x <= cell(hi.x + kReach); ++x) {
                Rng rng(Hash(x, y, seed_ + 131u));
                if (rng.F() > s_.pondAmount * 0.7f) continue;
                WaterBasin b;
                b.radius = rng.Range(5.0f, 14.0f);
                const float fx = rng.Range(0.2f, 0.8f), fy = rng.Range(0.2f, 0.8f);
                b.c = glm::vec2(static_cast<float>(x) + fx, static_cast<float>(y) + fy) * kGrid;
                b.seed = rng.Next();
                b.blend = 11.0f;
                if (!overlaps(b.c, b.c, kReach) || glm::length(b.c) < s_.startFlatRadius + 34.0f) continue;
                bool ok = true;
                for (size_t i = 0; ok && i < c->rivers.size(); ++i) {
                    float t = 0.0f;
                    ok = SegmentDistance(b.c, c->rivers[i].a, c->rivers[i].b, t) > c->rivers[i].wa + b.radius + 30.0f;
                }
                for (size_t i = 0; ok && i < c->basins.size(); ++i) ok = BasinShore(b.c, c->basins[i]) > b.radius + 30.0f;
                if (!ok) continue;
                TerrainSample q;
                float lowest = 1e9f, highest = -1e9f;
                for (int k = 0; k < 8; ++k) {
                    const float ang = static_cast<float>(k) * 0.7853982f;
                    const float h = BaseHeight(b.c + glm::vec2(std::cos(ang), std::sin(ang)) * (b.radius * 1.3f), *c, q);
                    lowest = std::min(lowest, h);
                    highest = std::max(highest, h);
                }
                if (highest - lowest > 3.2f || q.biome[static_cast<size_t>(TerrainBiome::Desert)] > 0.75f) continue;
                b.level = lowest - 0.25f;
                if (b.level < sea_ + 1.0f) continue;
                b.swim = b.radius * 1.5f >= s_.swimMinMeters;
                b.depth = b.swim ? Lerp(2.0f, 2.8f, b.radius / 14.0f) : 0.5f;
                ponds.push_back(b);
            }
        }
        c->basins.insert(c->basins.end(), ponds.begin(), ponds.end());
    }

    if (withPaths && s_.paths) {
        const float m = s_.pathWidth * 0.5f + 8.0f;
        std::vector<glm::ivec2> nodes;
        PathNodesIn(lo - glm::vec2(nodeSpacing_ * 1.5f), hi + glm::vec2(nodeSpacing_ * 1.5f), nodes);
        for (const auto& n : nodes) {
            const glm::vec2 a = PathNode(n.x, n.y).pos;
            for (int d = 0; d < 3; ++d) {
                const glm::ivec2 k = PathNeighbour(n.x, n.y, d);
                const glm::vec2 b = PathNode(k.x, k.y).pos;
                if (!overlaps(glm::min(a, b), glm::max(a, b), m + 8.0f + 0.37f * glm::length(b - a))) continue;
                const auto r = PathEdge(n.x, n.y, d);
                if (!r || !overlaps(r->lo, r->hi, m)) continue;
                for (size_t i = 0; i + 1 < r->points.size(); ++i) {
                    if (r->overWater[i]) continue;
                    const glm::vec3 &p = r->points[i], &q = r->points[i + 1];
                    if (overlaps(glm::min(glm::vec2(p), glm::vec2(q)), glm::max(glm::vec2(p), glm::vec2(q)), m)) c->paths.push_back({p, q});
                }
            }
        }
    }
    return c;
}

TerrainSample TerrainGenerator::Sample(const glm::vec2& p, const Context& ctx) const {
    TerrainSample out;
    const float city = city_ ? city_->Mask(p) : 0.0f;
    if (city < 1.0f) {
        out.height = BaseHeight(p, ctx, out);
        ApplyWater(p, ctx, out);
        ApplyPaths(p, ctx, out);
        if (city <= 0.0f) return out;
    } else {
        out.temperature = out.humidity = 0.5f;
        out.biome[0] = 1.0f;
    }
    out.height = Lerp(out.height, city_->StreetHeight(p), city);
    if (city > 0.3f) {
        out.waterLevel = -1e9f;
        out.shore = 1e9f;
        out.swimmable = false;
        out.flow = glm::vec2(0.0f);
    }
    float inside = 0.0f;
    if (city > 0.9f && city_->Covered(p, inside)) {
        out.path = 1.0f;
        out.pathDist = 0.0f;
        out.cityDrop = 0.9f;
    }
    return out;
}

TerrainSample TerrainGenerator::Sample(const glm::vec2& p) const {
    return Sample(p, *Gather(p, p));
}

} // namespace oge
