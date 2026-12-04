#include "procgen/terrain_assets.hpp"

#include "procgen/terrain_generator.hpp"
#include "procgen/terrain_noise.hpp"
#include <algorithm>
#include <cmath>

namespace oge {

using namespace procgen;

constexpr float kAtlasPad = 1.5f / 128.0f; // Keeps mipmaps from mixing neighbouring tiles

glm::vec2 TerrainAtlasUv(int tile, const glm::vec2& uv) {
    const float uu = Lerp(kAtlasPad, 1.0f - kAtlasPad, uv.x), vv = Lerp(kAtlasPad, 1.0f - kAtlasPad, uv.y);
    return (glm::vec2(static_cast<float>(tile % 4), static_cast<float>(tile / 4)) + glm::vec2(uu, vv)) * 0.25f;
}

int TerrainAtlasTile(const glm::vec2& atlasUv, glm::vec2& outUv) {
    const glm::vec2 t = glm::clamp(glm::floor(atlasUv * 4.0f), 0.0f, 3.0f);
    outUv = (atlasUv * 4.0f - t - kAtlasPad) / (1.0f - 2.0f * kAtlasPad);
    return static_cast<int>(t.y) * 4 + static_cast<int>(t.x);
}

namespace {

constexpr float kTau = 6.2831853f;

enum Tile : int {
    kBark = 0, kBirchBark, kBroadLeaves, kNeedles, kSmallLeaves, kBlades, kFern, kFlowers,
    kReeds, kRock, kCactus, kPlanks, kRuinStone, kLily, kMushroom, kTwigs
};

// --------------------------------------------------------------------------------------------------------------- Models

struct Builder {
    std::vector<TerrainAssetVertex>& out;

    static glm::vec2 Uv(int tile, float u, float v) { return TerrainAtlasUv(tile, {u, v}); }

    void Quad(const std::array<TerrainAssetVertex, 4>& v) {
        for (int i : {0, 1, 2, 0, 2, 3}) out.push_back(v[static_cast<size_t>(i)]);
    }

    void Tube(const std::vector<glm::vec3>& p, const std::vector<float>& r, int sides, int tile, float baseShade, float sway) {
        auto ring = [&](size_t i, int k, float v) {
            const glm::vec3 dir = glm::normalize(p[std::min(i + 1, p.size() - 1)] - p[i > 0 ? i - 1 : 0]);
            const glm::vec3 x = glm::normalize(glm::cross(dir, std::abs(dir.x) < 0.8f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0)));
            const glm::vec3 y = glm::cross(dir, x);
            const float a = kTau * static_cast<float>(k) / static_cast<float>(sides);
            TerrainAssetVertex q;
            q.normal = x * std::cos(a) + y * std::sin(a);
            q.pos = p[i] + q.normal * r[i];
            const float u = 2.0f * static_cast<float>(k) / static_cast<float>(sides);
            q.uv = Uv(tile, u <= 1.0f ? u : 2.0f - u, v);
            const float t = static_cast<float>(i) / static_cast<float>(p.size() - 1);
            q.shade = Lerp(baseShade, 1.0f, std::min(t * 2.0f, 1.0f));
            q.sway = sway * t * t;
            return q;
        };
        for (size_t i = 0; i + 1 < p.size(); ++i) {
            const float v0 = (i & 1) ? 1.0f : 0.0f;
            for (int k = 0; k < sides; ++k) Quad({ring(i, k, v0), ring(i, k + 1, v0), ring(i + 1, k + 1, 1.0f - v0), ring(i + 1, k, 1.0f - v0)});
        }
    }

    /// Leaf card: its normals point away from the crown centre, so the whole crown shades like a soft volume.
    void Card(const glm::vec3& c, const glm::vec3& right, const glm::vec3& up, int tile, const glm::vec3& crown, float crownRadius,
              float sway, TerrainSurface surface) {
        std::array<TerrainAssetVertex, 4> v;
        const float su[4] = {-1, 1, 1, -1}, sv[4] = {-1, -1, 1, 1};
        for (size_t i = 0; i < 4; ++i) {
            v[i].pos = c + right * su[i] + up * sv[i];
            const glm::vec3 d = v[i].pos - crown;
            v[i].normal = glm::normalize(d + glm::vec3(0, 0, 0.35f * crownRadius + 1e-3f));
            v[i].uv = Uv(tile, su[i] * 0.5f + 0.5f, 0.5f - sv[i] * 0.5f);
            v[i].shade = Lerp(0.52f, 1.08f, Saturate(0.5f + 0.5f * d.z / crownRadius)) * Lerp(0.8f, 1.0f, Saturate(glm::length(d) / crownRadius));
            v[i].sway = sway;
            v[i].surface = static_cast<float>(surface);
        }
        Quad(v);
    }

    int step = 1;

    void Crown(const glm::vec3& c, const glm::vec3& r, int cards, float size, int tile, TerrainSurface surface, Rng& rng) {
        for (int i = 0; i < cards; ++i) {
            const float z = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(cards);
            const float a = static_cast<float>(i) * 2.39996f + rng.Range(-0.3f, 0.3f);
            const float s = std::sqrt(1.0f - z * z);
            const glm::vec3 dir(std::cos(a) * s, std::sin(a) * s, z);
            const float tip = Smooth(0.6f, 1.0f, std::abs(z)); // Cards at the poles stay inside: no stray leaves sticking out
            const glm::vec3 p = c + dir * r * (rng.Range(0.52f, 0.82f) - 0.22f * tip);
            // Facing out, with some tilt: full crown from every side
            glm::vec3 n = glm::normalize(dir + glm::vec3(rng.Range(-0.3f, 0.3f), rng.Range(-0.3f, 0.3f), rng.Range(-0.2f, 0.3f)));
            if (std::abs(n.z) > 0.85f) n = glm::normalize(glm::vec3(n.x + 0.6f, n.y + 0.25f, n.z));
            const glm::vec3 right = glm::normalize(glm::cross(glm::vec3(0, 0, 1), n));
            const float k = size * rng.Range(0.85f, 1.15f) * (1.0f - 0.25f * tip);
            if (i % step != 0) continue; // The far version is the same crown with fewer, larger cards
            Card(p, right * k, glm::cross(n, right) * k, tile, c, std::max(r.x, r.z), 0.35f, surface);
        }
    }

    /// Crossed vertical cards standing on the ground.
    void Tuft(int planes, float width, float height, int tile, TerrainSurface surface, float sway, float lean, Rng& rng) {
        for (int i = 0; i < planes; ++i) {
            const float a = kTau * 0.5f * static_cast<float>(i) / static_cast<float>(planes) + rng.Range(-0.2f, 0.2f);
            const glm::vec3 x(std::cos(a), std::sin(a), 0.0f), y(-x.y, x.x, 0.0f);
            const glm::vec3 off = y * rng.Range(-0.25f, 0.25f) * width;
            const glm::vec3 top = y * lean * rng.Range(-1.0f, 1.0f);
            std::array<TerrainAssetVertex, 4> v;
            const float su[4] = {-1, 1, 1, -1}, sv[4] = {0, 0, 1, 1};
            for (size_t k = 0; k < 4; ++k) {
                v[k].pos = off + x * (su[k] * width * 0.5f) + (glm::vec3(0, 0, height) + top) * sv[k] - glm::vec3(0, 0, 0.05f * height);
                v[k].normal = glm::normalize(glm::vec3(x.x * su[k] * 0.25f, x.y * su[k] * 0.25f, 1.0f));
                v[k].uv = Uv(tile, su[k] * 0.5f + 0.5f, 1.0f - sv[k]);
                v[k].shade = sv[k] > 0.5f ? 1.1f : 0.62f;
                v[k].sway = sv[k] * sway;
                v[k].surface = static_cast<float>(surface);
            }
            Quad(v);
        }
    }

    void Box(const glm::vec3& c, const glm::vec3& h, float yaw, int tile, float shade) {
        const glm::vec3 x(std::cos(yaw), std::sin(yaw), 0.0f), y(-x.y, x.x, 0.0f), z(0, 0, 1);
        const glm::vec3 ax[3] = {x, y, z};
        for (int f = 0; f < 6; ++f) {
            const int a = f / 2, b = (a + 1) % 3, d = (a + 2) % 3;
            const float s = (f & 1) ? -1.0f : 1.0f;
            std::array<TerrainAssetVertex, 4> v;
            const float su[4] = {-1, 1, 1, -1}, sv[4] = {-1, -1, 1, 1};
            for (size_t k = 0; k < 4; ++k) {
                v[k].pos = c + ax[a] * (s * h[a]) + ax[b] * (su[k] * h[b] * s) + ax[d] * (sv[k] * h[d]);
                v[k].normal = ax[a] * s;
                v[k].uv = Uv(tile, su[k] * 0.5f + 0.5f, sv[k] * 0.5f + 0.5f);
                v[k].shade = shade * (v[k].pos.z > c.z ? 1.0f : 0.78f);
            }
            Quad(v);
        }
    }

    /// Faceted stone. Returns its corner points for the collision hull.
    std::vector<glm::vec3> Rock(const glm::vec3& size, int rings, int sides, uint32_t seed, int tile) {
        std::vector<glm::vec3> pts;
        auto point = [&](int i, int k) {
            const float t = static_cast<float>(i) / static_cast<float>(rings); // 0 top .. 1 bottom
            const float a = kTau * static_cast<float>(k % sides) / static_cast<float>(sides) + 0.35f * static_cast<float>(i & 1);
            const float s = std::sin(t * 2.35f + 0.18f);
            if (i == 0) return glm::vec3(0.0f, 0.0f, size.z); // Closed at the top
            glm::vec3 d(std::cos(a) * s, std::sin(a) * s, std::cos(t * 2.35f));
            const float n = Hash01(i, k % sides, seed) - 0.5f;
            return d * size * (1.0f + 0.42f * n);
        };
        auto face = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec2& ua, const glm::vec2& ub, const glm::vec2& uc) {
            glm::vec3 n = glm::cross(b - a, c - a);
            if (glm::dot(n, n) < 1e-9f) return;
            n = glm::normalize(n);
            const glm::vec3 p[3] = {a, b, c};
            const glm::vec2 u[3] = {ua, ub, uc};
            for (int i = 0; i < 3; ++i) {
                TerrainAssetVertex v;
                v.pos = p[i];
                v.normal = glm::normalize(n + 0.6f * glm::normalize(p[i] / size)); // Soft facets
                v.uv = Uv(tile, u[i].x, u[i].y);
                v.shade = Lerp(0.6f, 1.06f, Saturate(0.45f + 0.6f * p[i].z / size.z));
                out.push_back(v);
            }
        };
        for (int i = 0; i < rings; ++i) {
            for (int k = 0; k < sides; ++k) {
                const glm::vec3 a = point(i, k), b = point(i, k + 1), c = point(i + 1, k + 1), d = point(i + 1, k);
                const float u0 = (k & 1) ? 1.0f : 0.0f, v0 = static_cast<float>(i) / static_cast<float>(rings), v1 = static_cast<float>(i + 1) / static_cast<float>(rings);
                if (i == 0) { // Cap: painted from above, without a pinch at the tip
                    auto flat = [&](const glm::vec3& q) { return glm::clamp(glm::vec2(0.5f) + 0.5f * glm::vec2(q) / glm::vec2(size), 0.0f, 1.0f); };
                    face(a, d, c, flat(a), flat(d), flat(c));
                    pts.push_back(d);
                    continue;
                }
                face(a, d, c, {u0, v0}, {u0, v1}, {1.0f - u0, v1});
                face(a, c, b, {u0, v0}, {1.0f - u0, v1}, {1.0f - u0, v0});
                pts.push_back(d);
            }
        }
        pts.push_back(point(0, 0));
        return pts;
    }
};

void Branches(Builder& b, Rng& rng, int count, float z0, float z1, float length, float radius, float rise, int tile) {
    for (int i = 0; i < count; ++i) {
        const float a = kTau * (static_cast<float>(i) + rng.Range(0.0f, 0.5f)) / static_cast<float>(count);
        const glm::vec3 d(std::cos(a), std::sin(a), rise);
        const glm::vec3 p(0.0f, 0.0f, Lerp(z0, z1, rng.F()));
        b.Tube({p, p + d * (length * 0.5f), p + d * length + glm::vec3(0, 0, length * 0.2f)}, {radius, radius * 0.6f, radius * 0.15f}, 4, tile, 0.8f, 0.0f);
    }
}

void BuildTree(TerrainAsset kind, int variant, bool cheap, std::vector<TerrainAssetVertex>& out) {
    Rng rng(static_cast<uint32_t>(kind) * 97u + static_cast<uint32_t>(variant) * 13u + 5u);
    Builder b{out};
    b.step = cheap ? 2 : 1;
    std::vector<TerrainAssetVertex> unseen; // Far trees skip the inner branches, but must stay the same tree
    Builder hidden{unseen};
    Builder& inner = cheap ? hidden : b;
    const int sides = cheap ? 4 : 7;
    const float k = variant ? 1.18f : 1.0f;
    const float big = cheap ? 1.3f : 1.0f;
    const float bx = rng.Range(-0.35f, 0.35f), by = rng.Range(-0.35f, 0.35f);
    switch (kind) {
    case TerrainAsset::Oak:
        b.Tube({{0, 0, -0.5f}, {0, 0, 0.35f}, {bx * 0.5f, by * 0.5f, 1.8f}, {bx, by, 3.6f * k}}, {0.62f, 0.38f, 0.28f, 0.16f}, sides, kBark, 0.6f, 0.0f);
        Branches(inner, rng, 4, 2.0f, 2.9f, 1.8f, 0.14f, 0.75f, kBark);
        b.Crown({bx, by, 4.9f * k}, {1.9f, 1.9f, 1.5f * k}, 18, 1.05f * big, kBroadLeaves, TerrainSurface::Deciduous, rng);
        for (int i = 0; i < 4; ++i) { // Side masses: an uneven crown with gaps of light
            const float a = kTau * static_cast<float>(i) / 4.0f + rng.Range(-0.4f, 0.4f), r = rng.Range(1.6f, 2.3f);
            b.Crown({bx + std::cos(a) * r, by + std::sin(a) * r, rng.Range(3.3f, 4.5f) * k}, {1.2f, 1.2f, 0.8f}, 8, 0.85f * big, kBroadLeaves, TerrainSurface::Deciduous, rng);
        }
        break;
    case TerrainAsset::Birch:
        b.Tube({{0, 0, -0.5f}, {0, 0, 0.3f}, {bx, by, 3.0f}, {bx * 1.4f, by * 1.4f, 6.4f * k}}, {0.26f, 0.17f, 0.13f, 0.05f}, sides, kBirchBark, 0.75f, 0.0f);
        Branches(inner, rng, 4, 3.2f, 4.6f, 1.0f, 0.05f, 1.1f, kBirchBark);
        b.Crown({bx * 1.3f, by * 1.3f, 5.3f * k}, {1.35f, 1.35f, 2.2f}, 20, 0.85f * big, kSmallLeaves, TerrainSurface::Deciduous, rng);
        break;
    case TerrainAsset::Pine: {
        const float h = 8.6f * k;
        b.Tube({{0, 0, -0.5f}, {0, 0, 0.3f}, {0, 0, h * 0.5f}, {0, 0, h * 0.96f}}, {0.42f, 0.26f, 0.17f, 0.03f}, sides, kBark, 0.6f, 0.0f);
        const int tiers = 7;
        for (int t = 0; t < tiers; ++t) {
            const float f = static_cast<float>(t) / static_cast<float>(tiers - 1);
            const float z = Lerp(1.9f, h - 0.7f, f), r = Lerp(2.15f, 0.55f, f);
            const int n = 6;
            for (int i = cheap ? t & 1 : 0; i < n; i += b.step) {
                const float a = kTau * static_cast<float>(i) / static_cast<float>(n) + static_cast<float>(t) * 0.7f;
                const glm::vec3 d(std::cos(a), std::sin(a), 0.0f), s(-d.y, d.x, 0.0f);
                // Drooping boughs
                b.Card(d * (r * 0.5f) + glm::vec3(0, 0, z - r * 0.12f), s * (r * (cheap ? 0.92f : 0.62f)), -d * (r * 0.58f) + glm::vec3(0, 0, r * 0.36f), kNeedles,
                       {0, 0, z - r * 0.45f}, r, 0.22f, TerrainSurface::Evergreen);
            }
        }
        break;
    }
    case TerrainAsset::Willow: {
        b.Tube({{0, 0, -0.5f}, {0, 0, 0.5f}, {bx, by, 2.2f}, {bx * 1.8f, by * 1.8f, 4.0f * k}}, {0.95f, 0.45f, 0.34f, 0.2f}, sides, kBark, 0.5f, 0.0f);
        Branches(inner, rng, 5, 2.6f, 3.6f, 1.9f, 0.15f, 0.6f, kBark);
        const glm::vec3 c(bx * 1.5f, by * 1.5f, 4.4f * k);
        b.Crown(c, {2.7f, 2.7f, 1.2f}, 18, 1.1f * big, kSmallLeaves, TerrainSurface::Evergreen, rng);
        const int n = 12;
        for (int i = 0; i < n; i += b.step) { // Hanging curtains
            const float a = kTau * static_cast<float>(i) / static_cast<float>(n);
            const glm::vec3 d(std::cos(a), std::sin(a), 0.0f);
            b.Card(c + d * 2.35f - glm::vec3(0, 0, 1.0f), glm::vec3(-d.y, d.x, 0) * (cheap ? 1.4f : 0.8f), {0, 0, 1.3f}, kReeds, c - glm::vec3(0, 0, 1.0f), 2.6f, 0.6f, TerrainSurface::Evergreen);
        }
        break;
    }
    case TerrainAsset::Acacia:
        b.Tube({{0, 0, -0.5f}, {0, 0, 0.3f}, {bx * 2.0f, by * 2.0f, 2.4f}, {bx * 3.0f, by * 3.0f, 4.2f * k}}, {0.4f, 0.26f, 0.2f, 0.1f}, sides, kBark, 0.65f, 0.0f);
        if (!cheap) {
            for (int i = 0; i < 4; ++i) {
                const float a = kTau * static_cast<float>(i) / 4.0f + 0.4f;
                const glm::vec3 p(bx * 2.2f, by * 2.2f, 2.7f);
                b.Tube({p, p + glm::vec3(std::cos(a) * 1.1f, std::sin(a) * 1.1f, 1.1f), p + glm::vec3(std::cos(a) * 2.2f, std::sin(a) * 2.2f, 1.7f)}, {0.14f, 0.09f, 0.03f}, 4, kBark, 0.8f, 0.0f);
            }
        }
        b.Crown({bx * 2.6f, by * 2.6f, 4.6f * k}, {3.1f, 3.1f, 0.65f}, 26, 0.98f * big, kSmallLeaves, TerrainSurface::Evergreen, rng);
        break;
    case TerrainAsset::DeadTree:
        b.Tube({{0, 0, -0.5f}, {0, 0, 0.3f}, {bx, by, 2.0f}, {bx * 2.4f, by * 2.4f, 4.4f * k}}, {0.45f, 0.28f, 0.2f, 0.03f}, sides, kBark, 0.65f, 0.0f);
        Branches(b, rng, 5, 1.6f, 3.2f, 1.5f, 0.1f, 0.8f, kBark);
        break;
    case TerrainAsset::Cactus:
        b.Tube({{0, 0, -0.4f}, {0, 0, 1.4f}, {0, 0, 2.8f * k}, {0, 0, 3.05f * k}}, {0.3f, 0.34f, 0.28f, 0.05f}, cheap ? 5 : 9, kCactus, 0.7f, 0.0f);
        for (int i = 0; i < 1 + variant; ++i) {
            const float s = i ? -1.0f : 1.0f, z = 1.1f + 0.45f * static_cast<float>(i);
            b.Tube({{0.2f * s, 0, z}, {0.75f * s, 0, z + 0.1f}, {0.85f * s, 0, z + 0.9f}, {0.85f * s, 0, z + 1.05f}}, {0.17f, 0.2f, 0.17f, 0.03f}, cheap ? 4 : 7, kCactus, 0.8f, 0.0f);
        }
        break;
    default: break;
    }
}

void BuildAsset(TerrainAsset kind, int variant, TerrainAssetMesh& m) {
    Rng rng(static_cast<uint32_t>(kind) * 197u + static_cast<uint32_t>(variant) * 31u + 11u);
    Builder b{m.near_};
    const uint32_t seed = rng.Next();
    const float k = variant ? 1.2f : 1.0f;
    switch (kind) {
    case TerrainAsset::Oak: m.trunkRadius = 0.36f; m.trunkHeight = 3.4f; break;
    case TerrainAsset::Birch: m.trunkRadius = 0.18f; m.trunkHeight = 4.5f; break;
    case TerrainAsset::Pine: m.trunkRadius = 0.28f; m.trunkHeight = 5.0f; break;
    case TerrainAsset::Willow: m.trunkRadius = 0.5f; m.trunkHeight = 3.4f; break;
    case TerrainAsset::Acacia: m.trunkRadius = 0.28f; m.trunkHeight = 2.6f; break;
    case TerrainAsset::DeadTree: m.trunkRadius = 0.28f; m.trunkHeight = 2.8f; break;
    case TerrainAsset::Cactus: m.trunkRadius = 0.36f; m.trunkHeight = 2.9f; break;
    case TerrainAsset::Boulder: m.hull = b.Rock({1.5f * k, 1.25f, 1.05f * k}, 4, 8, seed, kRock); break;
    case TerrainAsset::RockSmall: m.hull = b.Rock({0.42f, 0.36f * k, 0.28f}, 3, 6, seed, kRock); break;
    case TerrainAsset::RockTall: m.hull = b.Rock({1.35f, 1.1f * k, 3.4f * k}, 5, 7, seed, kRock); break;
    case TerrainAsset::Log:
        b.Tube({{-1.7f * k, 0, 0.24f}, {0, 0.06f, 0.27f}, {1.7f * k, 0, 0.22f}}, {0.3f, 0.28f, 0.25f}, 7, kBark, 0.9f, 0.0f);
        for (const auto& v : m.near_) m.hull.push_back(v.pos);
        break;
    case TerrainAsset::Ruin:
        b.Box({0, 0, 0.2f}, {0.75f, 0.75f, 0.35f}, 0.0f, kRuinStone, 0.95f);
        b.Tube({{0, 0, 0.5f}, {0, 0, 1.6f}, {0.03f, 0, variant ? 2.1f : 3.2f}}, {0.48f, 0.44f, 0.43f}, 8, kRuinStone, 0.8f, 0.0f);
        if (!variant) b.Box({0.03f, 0, 3.35f}, {0.62f, 0.62f, 0.18f}, 0.1f, kRuinStone, 1.0f);
        else b.Box({0.0f, 0, 2.05f}, {0.4f, 0.4f, 0.08f}, 0.4f, kRuinStone, 1.0f);
        for (const auto& v : m.near_) m.hull.push_back(v.pos);
        break;
    case TerrainAsset::Signpost:
        b.Box({0, 0, 1.0f}, {0.07f, 0.07f, 1.2f}, 0.0f, kPlanks, 0.9f);
        b.Box({0.36f, 0, 1.9f}, {0.5f, 0.04f, 0.14f}, 0.0f, kPlanks, 1.05f);
        b.Box({-0.22f, 0.1f, 1.55f}, {0.45f, 0.04f, 0.13f}, 0.9f, kPlanks, 1.0f);
        m.trunkRadius = 0.1f;
        m.trunkHeight = 2.2f;
        break;
    case TerrainAsset::Bush:
        b.Crown({0, 0, 0.55f}, {0.85f * k, 0.8f, 0.55f}, 12, 0.55f, kSmallLeaves, TerrainSurface::Deciduous, rng);
        break;
    case TerrainAsset::Fern:
        for (int i = 0; i < 6; ++i) {
            const float a = kTau * static_cast<float>(i) / 6.0f + rng.Range(-0.2f, 0.2f);
            const glm::vec3 d(std::cos(a), std::sin(a), 0.0f);
            b.Card(d * 0.36f + glm::vec3(0, 0, 0.3f), glm::vec3(-d.y, d.x, 0) * 0.24f, d * 0.38f + glm::vec3(0, 0, 0.18f), kFern, {0, 0, -0.1f}, 0.9f, 0.2f, TerrainSurface::GroundTinted);
        }
        break;
    case TerrainAsset::Flower: b.Tuft(2, 0.62f, 0.5f * k, kFlowers, TerrainSurface::Fixed, 0.25f, 0.06f, rng); break;
    case TerrainAsset::Reed: b.Tuft(3, 0.8f, 1.5f * k, kReeds, TerrainSurface::GroundTinted, 0.35f, 0.15f, rng); break;
    case TerrainAsset::Mushroom: b.Tuft(2, 0.42f, 0.36f * k, kMushroom, TerrainSurface::Fixed, 0.0f, 0.0f, rng); break;
    case TerrainAsset::DryBush: b.Tuft(3, 0.95f, 0.75f * k, kTwigs, TerrainSurface::Fixed, 0.1f, 0.1f, rng); break;
    case TerrainAsset::Lily:
        for (int i = 0; i < 3; ++i) {
            const float a = kTau * static_cast<float>(i) / 3.0f;
            b.Card({std::cos(a) * 0.42f, std::sin(a) * 0.42f, 0.03f}, {0.34f, 0, 0}, {0, 0.34f, 0}, kLily, {0, 0, -0.6f}, 0.6f, 0.0f, TerrainSurface::Fixed);
        }
        break;
    case TerrainAsset::Grass: b.Tuft(3, 0.95f, 0.46f, kBlades, TerrainSurface::GroundTinted, 0.3f, 0.12f, rng); break;
    default: break;
    }
    if (static_cast<int>(kind) <= static_cast<int>(TerrainAsset::Cactus)) {
        BuildTree(kind, variant, false, m.near_);
        BuildTree(kind, variant, true, m.far_);
    }
    m.radius = m.height = 0.1f;
    for (const auto& v : m.near_) {
        m.radius = std::max(m.radius, glm::length(glm::vec2(v.pos)));
        m.height = std::max(m.height, v.pos.z);
    }
}

// ------------------------------------------------------------------------------------------------------------- Painting

struct Canvas {
    int size;               // Width of the image
    int x0, y0, w;          // Tile being painted
    bool wrap;              // Seamless
    std::vector<glm::vec4> px;

    glm::vec4* At(int x, int y) {
        if (wrap) {
            x = ((x % w) + w) % w;
            y = ((y % w) + w) % w;
        } else if (x < 0 || y < 0 || x >= w || y >= w) {
            return nullptr;
        }
        return &px[static_cast<size_t>((y0 + y) * size + x0 + x)];
    }

    /// Tapered brush stroke: lighter on one side, like a painted leaf or blade.
    void Stroke(const glm::vec2& a, const glm::vec2& b, float width, const glm::vec3& col, float relief, float opacity = 1.0f, bool leaf = true) {
        const glm::vec2 d = b - a;
        const float len = std::max(glm::length(d), 1e-3f);
        const glm::vec2 u = d / len, v(-u.y, u.x);
        const glm::vec2 lo = glm::min(a, b) - glm::vec2(width + 1.0f), hi = glm::max(a, b) + glm::vec2(width + 1.0f);
        for (int y = static_cast<int>(std::floor(lo.y)); y <= static_cast<int>(hi.y); ++y) {
            for (int x = static_cast<int>(std::floor(lo.x)); x <= static_cast<int>(hi.x); ++x) {
                const glm::vec2 q = glm::vec2(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f) - a;
                const float t = glm::dot(q, u) / len, s = glm::dot(q, v);
                if (t < 0.0f || t > 1.0f) continue;
                const float half = width * (leaf ? std::sqrt(std::max(std::sin(t * 3.14159f), 0.0f)) * (1.15f - 0.4f * t) : 1.0f - 0.85f * t);
                const float cover = Saturate(half - std::abs(s) + 0.5f) * opacity;
                if (cover <= 0.0f) continue;
                glm::vec4* p = At(x, y);
                if (!p) continue;
                const float light = 1.0f + relief * (s > 0.0f ? 0.5f : -0.5f) + relief * 0.5f * (t - 0.4f);
                *p = glm::vec4(glm::mix(glm::vec3(*p), col * light, cover), std::max(p->a, cover));
            }
        }
    }

    void Disc(const glm::vec2& c, float r, const glm::vec3& col, float relief) {
        for (int y = static_cast<int>(c.y - r - 1); y <= static_cast<int>(c.y + r + 1); ++y) {
            for (int x = static_cast<int>(c.x - r - 1); x <= static_cast<int>(c.x + r + 1); ++x) {
                const glm::vec2 q = glm::vec2(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f) - c;
                const float cover = Saturate(r - glm::length(q) + 0.5f);
                glm::vec4* p = cover > 0.0f ? At(x, y) : nullptr;
                if (p) *p = glm::vec4(glm::mix(glm::vec3(*p), col * (1.0f - relief * (q.x + q.y) / (2.0f * r)), cover), std::max(p->a, cover));
            }
        }
    }
};

/// Smooth seamless noise in [0, 1].
float Tileable(float x, float y, int period, uint32_t seed) {
    const float fx = std::floor(x), fy = std::floor(y);
    const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
    auto h = [&](int a, int b) { return Hash01(((a % period) + period) % period, ((b % period) + period) % period, seed); };
    const float tx = Smooth(0.0f, 1.0f, x - fx), ty = Smooth(0.0f, 1.0f, y - fy);
    return Lerp(Lerp(h(ix, iy), h(ix + 1, iy), tx), Lerp(h(ix, iy + 1), h(ix + 1, iy + 1), tx), ty);
}

/// Clouds of colour: base of every painted surface.
void Wash(Canvas& c, const glm::vec3& a, const glm::vec3& b, uint32_t seed, float stretchY = 1.0f) {
    const float w = static_cast<float>(c.w);
    for (int y = 0; y < c.w; ++y) {
        for (int x = 0; x < c.w; ++x) {
            float n = 0.0f, amp = 0.55f;
            for (int o = 0, p = 4; o < 4; ++o, p *= 2, amp *= 0.55f) {
                const int py = std::max(1, static_cast<int>(static_cast<float>(p) * stretchY));
                const float f = static_cast<float>(p);
                n += amp * Tileable(static_cast<float>(x) / w * f, static_cast<float>(y) / w * static_cast<float>(py), stretchY == 1.0f ? p : 4096, seed + static_cast<uint32_t>(o));
            }
            *c.At(x, y) = glm::vec4(glm::mix(a, b, Smooth(0.25f, 0.95f, n)), 1.0f);
        }
    }
}

/// Cells with dark joints (cracked rock, pebbles, stone blocks).
void Cells(Canvas& c, int grid, float joint, float shade, uint32_t seed) {
    const float s = static_cast<float>(c.w) / static_cast<float>(grid);
    for (int y = 0; y < c.w; ++y) {
        for (int x = 0; x < c.w; ++x) {
            const glm::vec2 p(static_cast<float>(x) / s, static_cast<float>(y) / s);
            float d1 = 9.0f, d2 = 9.0f, id = 0.0f;
            glm::vec2 to(0.0f);
            for (int j = -1; j <= 1; ++j) {
                for (int i = -1; i <= 1; ++i) {
                    const int cx = static_cast<int>(p.x) + i, cy = static_cast<int>(p.y) + j;
                    const int wx = (cx + grid) % grid, wy = (cy + grid) % grid;
                    const glm::vec2 q = glm::vec2(static_cast<float>(cx) + Hash01(wx, wy, seed), static_cast<float>(cy) + Hash01(wx, wy, seed + 1u)) - p;
                    const float d = glm::length(q);
                    if (d < d1) {
                        d2 = d1;
                        d1 = d;
                        id = Hash01(wx, wy, seed + 2u);
                        to = q;
                    } else {
                        d2 = std::min(d2, d);
                    }
                }
            }
            glm::vec4& q = *c.At(x, y);
            const float light = (1.0f + shade * (id - 0.5f) + shade * 0.45f * (to.x + to.y)) * Lerp(0.62f, 1.0f, Smooth(0.0f, joint, d2 - d1));
            q = glm::vec4(glm::vec3(q) * light, q.a);
        }
    }
}

} // namespace

const TerrainAssetLibrary& TerrainAssetLibrary::Instance() {
    static const TerrainAssetLibrary lib = [] {
        TerrainAssetLibrary l;
        for (int a = 0; a < kTerrainAssetCount; ++a) {
            const size_t k = static_cast<size_t>(a);
            l.meshes[k].resize(static_cast<size_t>(kTerrainAssetVariants));
            for (int v = 0; v < kTerrainAssetVariants; ++v) {
                BuildAsset(static_cast<TerrainAsset>(a), v, l.meshes[k][static_cast<size_t>(v)]);
                l.land[k].push_back(v);
                l.city[k].push_back(v);
            }
        }
        return l;
    }();
    return lib;
}

void BuildTerrainBridge(const TerrainBridge& br, std::vector<TerrainAssetVertex>& out) {
    Builder b{out};
    const glm::vec3 d = br.b - br.a;
    const float len = std::max(glm::length(glm::vec2(d)), 0.5f), yaw = std::atan2(d.y, d.x);
    const glm::vec3 side(-std::sin(yaw), std::cos(yaw), 0.0f);
    const int planks = std::max(3, static_cast<int>(len / 0.42f));
    for (int i = 0; i < planks; ++i) {
        const float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(planks);
        const float wob = Hash01(i, static_cast<int>(br.a.x), 5u) - 0.5f;
        b.Box(br.a + d * t - glm::vec3(0, 0, 0.06f), {len / static_cast<float>(planks) * 0.47f, br.width * 0.5f + 0.08f * wob, 0.06f}, yaw + 0.03f * wob, kPlanks, 0.92f + 0.2f * wob);
    }
    const int posts = std::max(2, static_cast<int>(len / 2.6f) + 1);
    for (float s : {-1.0f, 1.0f}) {
        const glm::vec3 off = side * (s * br.width * 0.5f);
        b.Tube({br.a + off - glm::vec3(0, 0, 0.2f), br.b + off - glm::vec3(0, 0, 0.2f)}, {0.13f, 0.13f}, 5, kBark, 0.9f, 0.0f);
        b.Tube({br.a + off + glm::vec3(0, 0, 0.85f), br.b + off + glm::vec3(0, 0, 0.85f)}, {0.05f, 0.05f}, 4, kBark, 1.0f, 0.0f);
        for (int i = 0; i < posts; ++i) {
            const glm::vec3 p = br.a + d * (static_cast<float>(i) / static_cast<float>(posts - 1)) + off;
            b.Tube({p - glm::vec3(0, 0, 2.6f), p + glm::vec3(0, 0, 1.0f)}, {0.12f, 0.09f}, 5, kBark, 0.7f, 0.0f);
        }
    }
}

std::vector<uint8_t> PaintTerrainAtlas() {
    Canvas c{kTerrainAtlasSize, 0, 0, 128, false, std::vector<glm::vec4>(static_cast<size_t>(kTerrainAtlasSize) * kTerrainAtlasSize, glm::vec4(0.0f))};
    for (int tile = 0; tile < 16; ++tile) {
        c.x0 = (tile % 4) * 128;
        c.y0 = (tile / 4) * 128;
        Rng r(static_cast<uint32_t>(tile) * 71u + 3u);
        auto fill = [&](const glm::vec3& col) { // Colour under the transparent pixels, so edges never turn black
            for (int y = 0; y < 128; ++y) for (int x = 0; x < 128; ++x) *c.At(x, y) = glm::vec4(col, 0.0f);
        };
        auto cluster = [&](int n, float len, float wid, const glm::vec3& dark, const glm::vec3& lit) {
            fill(dark);
            for (int i = 0; i < n; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(n);
                const float a = r.Range(0.0f, kTau), rad = std::sqrt(r.F()) * (58.0f - len * 0.75f);
                const glm::vec2 p = glm::vec2(64.0f) + glm::vec2(std::cos(a), std::sin(a)) * rad;
                const float dir = a + r.Range(-0.9f, 0.9f);
                c.Stroke(p, p + glm::vec2(std::cos(dir), std::sin(dir)) * (len * r.Range(0.75f, 1.2f)), wid, glm::mix(dark, lit, Saturate(t * 0.85f + r.Range(0.0f, 0.2f))), 0.35f);
            }
        };
        switch (tile) {
        case kBark:
            Wash(c, {0.22f, 0.17f, 0.12f}, {0.46f, 0.37f, 0.27f}, 5u, 0.25f);
            for (int i = 0; i < 60; ++i) {
                const glm::vec2 p(r.Range(0, 128), r.Range(-20, 110));
                c.Stroke(p, p + glm::vec2(r.Range(-5, 5), r.Range(18, 50)), r.Range(1.0f, 2.6f), (i & 1) ? glm::vec3(0.17f, 0.13f, 0.1f) : glm::vec3(0.5f, 0.42f, 0.31f), 0.3f, 0.6f);
            }
            break;
        case kBirchBark:
            Wash(c, {0.66f, 0.64f, 0.58f}, {0.86f, 0.85f, 0.79f}, 6u);
            for (int i = 0; i < 26; ++i) {
                const glm::vec2 p(r.Range(-10, 115), r.Range(0, 128));
                c.Stroke(p, p + glm::vec2(r.Range(10, 42), r.Range(-2, 2)), r.Range(0.8f, 2.8f), {0.2f, 0.18f, 0.16f}, 0.1f, 0.8f);
            }
            break;
        case kBroadLeaves: cluster(190, 19.0f, 5.6f, {0.25f, 0.27f, 0.22f}, {0.82f, 0.86f, 0.64f}); break;
        case kSmallLeaves: cluster(260, 12.0f, 3.6f, {0.27f, 0.29f, 0.23f}, {0.84f, 0.87f, 0.66f}); break;
        case kNeedles:
            fill({0.22f, 0.27f, 0.22f});
            for (int i = 0; i < 300; ++i) { // A bough: needles along side twigs
                const float t = std::pow(static_cast<float>(i) / 300.0f, 0.8f);
                const float side = (i & 1) ? 1.0f : -1.0f, y = Lerp(120.0f, 10.0f, t), reach = 56.0f * (1.0f - t * 0.85f) * r.F();
                const glm::vec2 p(64.0f + side * reach, y + reach * 0.35f);
                c.Stroke(p, p + glm::vec2(side * r.Range(3, 9), r.Range(-2, 12)), 1.9f, glm::mix(glm::vec3(0.28f, 0.34f, 0.28f), glm::vec3(0.72f, 0.82f, 0.66f), Saturate(r.F() * 0.7f + t * 0.35f)), 0.3f);
            }
            break;
        case kBlades:
            fill({0.4f, 0.42f, 0.32f});
            for (int i = 0; i < 46; ++i) {
                const float x = r.Range(12, 116), h = r.Range(45, 118) * (1.0f - std::abs(x - 64.0f) / 130.0f);
                c.Stroke({64.0f + (x - 64.0f) * 0.72f, 129.0f}, {x + r.Range(-16, 16), 128.0f - h}, r.Range(2.2f, 4.2f), glm::vec3(0.72f, 0.75f, 0.56f) * r.Range(0.65f, 1.15f), 0.35f, 1.0f, false);
            }
            break;
        case kFern:
            fill({0.4f, 0.44f, 0.32f});
            c.Stroke({64, 128}, {64, 4}, 2.0f, {0.5f, 0.5f, 0.34f}, 0.1f, 1.0f, false);
            for (int i = 0; i < 17; ++i) {
                const float t = static_cast<float>(i) / 17.0f, l = std::sin(Lerp(0.35f, 3.0f, t)) * 54.0f;
                for (float s : {-1.0f, 1.0f}) c.Stroke({64.0f, 120.0f - t * 108.0f}, {64.0f + s * l, 108.0f - t * 108.0f}, 4.6f, glm::vec3(0.7f, 0.78f, 0.54f) * r.Range(0.8f, 1.1f), 0.35f);
            }
            break;
        case kFlowers:
            fill({0.32f, 0.42f, 0.2f});
            for (int i = 0; i < 10; ++i) {
                const glm::vec2 top(r.Range(16, 112), r.Range(12, 70));
                c.Stroke({64.0f + (top.x - 64.0f) * 0.4f, 129.0f}, top, 1.8f, {0.3f, 0.42f, 0.18f}, 0.3f, 1.0f, false);
                const glm::vec3 cols[4] = {{0.92f, 0.86f, 0.56f}, {0.86f, 0.52f, 0.5f}, {0.62f, 0.56f, 0.84f}, {0.94f, 0.92f, 0.86f}};
                const glm::vec3 col = cols[r.Int(4)];
                for (int p = 0; p < 6; ++p) {
                    const float a = kTau * static_cast<float>(p) / 6.0f;
                    c.Stroke(top, top + glm::vec2(std::cos(a), std::sin(a)) * 11.0f, 3.6f, col, 0.2f);
                }
                c.Disc(top, 2.8f, {0.82f, 0.62f, 0.2f}, 0.3f);
            }
            break;
        case kReeds:
            fill({0.42f, 0.45f, 0.3f});
            for (int i = 0; i < 24; ++i) {
                const float x = r.Range(10, 118);
                c.Stroke({x, 129.0f}, {x + r.Range(-9, 9), r.Range(2, 45)}, r.Range(1.8f, 3.2f), glm::vec3(0.7f, 0.74f, 0.5f) * r.Range(0.7f, 1.1f), 0.35f, 1.0f, false);
            }
            break;
        case kRock:
            Wash(c, {0.40f, 0.39f, 0.36f}, {0.64f, 0.62f, 0.56f}, 9u);
            Cells(c, 5, 0.1f, 0.28f, 12u);
            break;
        case kCactus:
            Wash(c, {0.25f, 0.36f, 0.2f}, {0.42f, 0.54f, 0.3f}, 10u);
            for (int i = 0; i < 8; ++i) {
                const float x = 8.0f + 16.0f * static_cast<float>(i);
                c.Stroke({x, -10}, {x, 140}, 3.0f, {0.19f, 0.29f, 0.16f}, 0.2f, 0.8f, false);
                for (int k = 0; k < 9; ++k) c.Disc({x + 8.0f, 7.0f + 14.0f * static_cast<float>(k)}, 1.6f, {0.86f, 0.84f, 0.66f}, 0.0f);
            }
            break;
        case kPlanks:
            Wash(c, {0.34f, 0.25f, 0.17f}, {0.58f, 0.45f, 0.31f}, 11u, 4.0f);
            for (int i = 0; i < 5; ++i) c.Stroke({-12, 25.6f * static_cast<float>(i)}, {140, 25.6f * static_cast<float>(i)}, 1.8f, {0.15f, 0.11f, 0.08f}, 0.0f, 0.9f, false);
            break;
        case kRuinStone:
            Wash(c, {0.44f, 0.43f, 0.37f}, {0.66f, 0.64f, 0.55f}, 13u);
            Cells(c, 3, 0.07f, 0.2f, 14u);
            for (int i = 0; i < 30; ++i) {
                const glm::vec2 p(r.Range(0, 128), r.Range(70, 128));
                c.Stroke(p, p + glm::vec2(r.Range(-12, 12), r.Range(-18, 4)), 4.0f, {0.36f, 0.43f, 0.24f}, 0.3f, 0.5f);
            }
            break;
        case kLily:
            fill({0.26f, 0.4f, 0.2f});
            c.Disc({64, 64}, 58.0f, {0.32f, 0.5f, 0.24f}, 0.25f);
            for (int i = 0; i < 12; ++i) {
                const float a = kTau * static_cast<float>(i) / 12.0f;
                c.Stroke({64, 64}, glm::vec2(64.0f) + glm::vec2(std::cos(a), std::sin(a)) * 54.0f, 1.2f, {0.5f, 0.64f, 0.36f}, 0.0f, 0.6f, false);
            }
            break;
        case kMushroom:
            fill({0.6f, 0.4f, 0.3f});
            for (int i = 0; i < 4; ++i) {
                const glm::vec2 t(24.0f + 27.0f * static_cast<float>(i), r.Range(40, 80));
                c.Stroke({t.x, 130.0f}, {t.x, t.y - 30.0f}, 6.5f, {0.84f, 0.78f, 0.66f}, 0.2f, 1.0f, false);
                for (int y = 0; y < 14; ++y) c.Stroke({t.x - 19.0f, t.y + 8.0f - static_cast<float>(y)}, {t.x + 19.0f, t.y + 8.0f - static_cast<float>(y)}, 5.0f, glm::vec3(0.66f, 0.3f, 0.2f) * (0.8f + 0.03f * static_cast<float>(y)), 0.0f);
                c.Disc(t + glm::vec2(-6, 0), 2.6f, {0.92f, 0.86f, 0.74f}, 0.0f);
                c.Disc(t + glm::vec2(6, -2), 2.0f, {0.92f, 0.86f, 0.74f}, 0.0f);
            }
            break;
        default: // Dry twigs
            fill({0.42f, 0.32f, 0.2f});
            for (int i = 0; i < 34; ++i) {
                const glm::vec2 t(r.Range(6, 122), r.Range(6, 80));
                const glm::vec2 m = glm::mix(glm::vec2(64, 128), t, 0.5f) + glm::vec2(r.Range(-9, 9), 0.0f);
                c.Stroke({64, 130}, m, 2.4f, {0.42f, 0.33f, 0.21f}, 0.3f, 1.0f, false);
                c.Stroke(m, t, 1.8f, {0.54f, 0.43f, 0.28f}, 0.3f, 1.0f, false);
            }
            break;
        }
    }
    std::vector<uint8_t> out(c.px.size() * 4);
    for (size_t i = 0; i < c.px.size(); ++i) {
        for (int k = 0; k < 4; ++k) out[i * 4 + static_cast<size_t>(k)] = static_cast<uint8_t>(Saturate(c.px[i][k]) * 255.0f + 0.5f);
    }
    return out;
}

std::vector<uint8_t> PaintTerrainGround(int layer) {
    constexpr int kN = kTerrainGroundSize;
    Canvas c{kN, 0, 0, kN, true, std::vector<glm::vec4>(static_cast<size_t>(kN) * kN, glm::vec4(0.5f, 0.5f, 0.5f, 1.0f))};
    Rng r(static_cast<uint32_t>(layer) * 53u + 19u);
    auto strokes = [&](int n, float len, float wid, const glm::vec3& a, const glm::vec3& b, float opacity, float ang, float spread) {
        for (int i = 0; i < n; ++i) {
            const glm::vec2 p(r.Range(0, kN), r.Range(0, kN));
            const float t = ang + r.Range(-spread, spread);
            c.Stroke(p, p + glm::vec2(std::cos(t), std::sin(t)) * (len * r.Range(0.6f, 1.3f)), wid, glm::mix(a, b, r.F()), 0.25f, opacity);
        }
    };
    // Grass and forest floor are neutral: the biome and the season colour them
    switch (layer) {
    case kLayerGrass:
        Wash(c, {0.40f, 0.42f, 0.34f}, {0.60f, 0.62f, 0.50f}, 1u);
        strokes(520, 13.0f, 1.7f, {0.36f, 0.39f, 0.30f}, {0.74f, 0.76f, 0.58f}, 0.6f, -1.57f, 0.7f);
        break;
    case kLayerForest:
        Wash(c, {0.36f, 0.34f, 0.26f}, {0.54f, 0.52f, 0.40f}, 2u);
        strokes(330, 9.0f, 2.8f, {0.30f, 0.30f, 0.22f}, {0.68f, 0.58f, 0.40f}, 0.65f, 0.0f, 3.14f);
        break;
    case kLayerDirt:
        Wash(c, {0.38f, 0.30f, 0.21f}, {0.56f, 0.45f, 0.32f}, 3u);
        strokes(150, 10.0f, 2.4f, {0.34f, 0.27f, 0.19f}, {0.62f, 0.51f, 0.37f}, 0.4f, 0.0f, 3.14f);
        break;
    case kLayerRock:
        Wash(c, {0.38f, 0.37f, 0.34f}, {0.62f, 0.60f, 0.54f}, 4u);
        Cells(c, 4, 0.09f, 0.30f, 41u);
        strokes(70, 20.0f, 1.6f, {0.34f, 0.33f, 0.30f}, {0.68f, 0.66f, 0.60f}, 0.4f, 0.5f, 0.5f);
        break;
    case kLayerSand:
        Wash(c, {0.70f, 0.60f, 0.42f}, {0.84f, 0.74f, 0.55f}, 5u);
        strokes(90, 34.0f, 1.8f, {0.66f, 0.56f, 0.39f}, {0.90f, 0.81f, 0.62f}, 0.4f, 0.1f, 0.2f);
        break;
    case kLayerSnow:
        Wash(c, {0.78f, 0.83f, 0.90f}, {0.95f, 0.96f, 0.97f}, 6u);
        strokes(50, 26.0f, 3.2f, {0.76f, 0.82f, 0.90f}, {0.98f, 0.98f, 0.98f}, 0.35f, 0.3f, 0.5f);
        break;
    case kLayerPath:
        Wash(c, {0.52f, 0.42f, 0.29f}, {0.70f, 0.58f, 0.41f}, 7u);
        for (int i = 0; i < 60; ++i) c.Disc({r.Range(0, kN), r.Range(0, kN)}, r.Range(1.2f, 3.6f), glm::vec3(0.64f, 0.56f, 0.44f) * r.Range(0.8f, 1.15f), 0.4f);
        break;
    default: // Mud
        Wash(c, {0.24f, 0.21f, 0.15f}, {0.40f, 0.36f, 0.25f}, 8u);
        strokes(90, 14.0f, 3.0f, {0.22f, 0.20f, 0.14f}, {0.44f, 0.42f, 0.28f}, 0.45f, 0.0f, 3.14f);
        break;
    }
    std::vector<uint8_t> out(c.px.size() * 3);
    for (size_t i = 0; i < c.px.size(); ++i) {
        for (int k = 0; k < 3; ++k) out[i * 3 + static_cast<size_t>(k)] = static_cast<uint8_t>(Saturate(c.px[i][k]) * 255.0f + 0.5f);
    }
    return out;
}

} // namespace oge
