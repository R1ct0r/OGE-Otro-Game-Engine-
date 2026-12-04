#include "procgen/city_build.hpp"

#include "procgen/terrain_noise.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace oge {

using namespace procgen;
using V2 = glm::vec2;
using V3 = glm::vec3;
using D = CityDistrict;

namespace {

std::atomic<uint32_t> gNextCityId{1};

V2 Left(const V2& d) { return {-d.y, d.x}; }
float YawOf(const V2& d) { return std::atan2(d.y, d.x); }

/// Piece of land seen from its street: x to the right along the front, y towards the back, in metres.
struct Plot {
    V2 q[4];
    float W = 1.0f, H = 1.0f;
    Plot(const V2& a, const V2& b, const V2& c, const V2& d) : q{a, b, c, d} {
        W = std::max(0.5f * (glm::distance(a, b) + glm::distance(d, c)), 0.1f);
        H = std::max(0.5f * (glm::distance(a, d) + glm::distance(b, c)), 0.1f);
    }
    V2 At(float x, float y) const { return glm::mix(glm::mix(q[0], q[1], x / W), glm::mix(q[3], q[2], x / W), y / H); }
    Plot Sub(float x0, float y0, float x1, float y1) const { return {At(x0, y0), At(x1, y0), At(x1, y1), At(x0, y1)}; }
    V2 Right() const { return glm::normalize(q[1] - q[0]); }
    V2 In() const { return glm::normalize(q[3] - q[0]); }
    float Yaw() const { return YawOf(Right()); }
};

/// How a building is dressed.
struct Style {
    int wall = kCtFStucco;
    int plain = kCtStucco;
    V3 tint{1.0f};
    float floorH = 3.2f, bay = 3.4f;
    int ground = -1;                // Ground floor on the streets (-1: like the rest)
    float groundH = 4.2f, unit = 5.0f;
    CitySignGroup signs = CitySignGroup::Shop;
    bool sign = false, awning = false, cornice = false;
    float glow = 0.0f;
};

struct Builder {
    const CityPlan& plan;
    CityBlock b;
    CityCell& c;
    Rng rng;
    CityMesher g;
    float density;
    const AssetKit& kit;

    Builder(const CityPlan& p, CityCell& cell, const AssetKit& k) : plan(p), b(p.Block(cell.i, cell.j)), c(cell), rng(b.seed), density(p.Settings().furniture), kit(k) { Base(); }

    void Base() { g.out = &c.base; }
    void Detail() { g.out = &c.detail; }
    float Z(const V2& p) const { return plan.StreetHeight(p) + kCityCurb; }
    V3 G(const V2& p, float up = 0.0f) const { return V3(p, Z(p) + up); }
    void Set(int layer, const V3& tint = V3(1.0f), int kind = kCkWall, float glow = 0.0f) {
        g.layer = layer;
        g.tint = tint;
        g.kind = kind;
        g.glow = glow;
    }
    bool Chance(float p) { return rng.F() < p; }
    template <size_t N>
    V3 Pick(const V3 (&list)[N]) { return list[rng.Int(static_cast<int>(N))] * rng.Range(0.92f, 1.06f); }

    void SolidBox(const V3& m, const V3& h, float yaw) {
        std::vector<CityVertex> tmp;
        CityMesher s;
        s.out = &tmp;
        s.Box(m, h, yaw);
        Solid(tmp, 0);
    }
    void Solid(const std::vector<CityVertex>& v, size_t first) {
        for (size_t i = first; i + 3 < v.size(); i += 4) {
            for (size_t k : {0u, 1u, 2u, 0u, 2u, 3u}) c.solids.push_back(v[i + k].pos);
        }
    }
    void Plant(TerrainAsset a, const V2& p, float scale, const V3& tint, float up = 0.0f) {
        const auto& choice = kit.plants.city[static_cast<size_t>(a)];
        const int variant = choice[static_cast<size_t>(rng.Int(static_cast<int>(choice.size())))];
        TerrainPropGroup* group = nullptr;
        for (auto& q : c.plants) {
            if (q.asset == a && q.variant == variant) group = &q;
        }
        if (!group) group = &c.plants.emplace_back(TerrainPropGroup{a, variant, {}});
        const V3 pos = G(p, up);
        group->items.push_back({pos, scale, rng.Range(0.0f, 6.283f), tint});
        const auto& asset = kit.plants.Get(a, variant);
        c.hi.z = std::max(c.hi.z, pos.z + asset.height * scale);
        if (asset.trunkRadius > 0.0f) SolidBox(pos + V3(0, 0, 1.5f), V3(asset.trunkRadius * scale * 0.8f, asset.trunkRadius * scale * 0.8f, 2.0f), 0.0f);
    }
    void Tree(const V2& p, float scale = 0.8f) {
        if (rng.F() > plan.Settings().trees * 0.85f) return;
        const bool warm = b.district == D::Entertainment || (b.district == D::Shopping && (b.seed & 1u));
        if (warm) {
            Base();
            const uint32_t seed = rng.Next();
            const float tall = rng.Range(6.0f, 9.0f);
            if (OwnProp(CityProp::Palm, p, static_cast<float>(seed % 628u) * 0.01f, tall / 7.5f)) return;
            g.Palm(G(p, -0.1f), tall, seed);
            SolidBox(G(p, 1.5f), V3(0.2f, 0.2f, 2.0f), 0.0f);
            return;
        }
        const bool birch = (b.seed & 6u) == 0u;
        Plant(birch ? TerrainAsset::Birch : TerrainAsset::Oak, p, scale * rng.Range(0.8f, 1.15f), (birch ? V3(0.55f, 0.59f, 0.32f) : V3(0.42f, 0.50f, 0.26f)) * rng.Range(0.88f, 1.12f));
    }

    // ---------------------------------------------------------------------------------------------- Made by the user

    uint32_t Key(const V2& p) const { return Hash(static_cast<int32_t>(std::floor(p.x * 4.0f)), static_cast<int32_t>(std::floor(p.y * 4.0f)), b.seed); }

    static V3 Turned(const V3& p, float yaw) {
        const float cs = std::cos(yaw), sn = std::sin(yaw);
        return {cs * p.x - sn * p.y, sn * p.x + cs * p.y, p.z};
    }

    void Stamp(const std::vector<CityVertex>& mesh, std::vector<CityVertex>& out, const V3& at, float yaw, const V3& scale, int seed, int axis = 0) {
        out.reserve(out.size() + mesh.size());
        for (CityVertex q : mesh) {
            q.pos = at + Turned(q.pos * scale, yaw);
            const V3 n = Turned(V3(q.normal[0], q.normal[1], q.normal[2]), yaw);
            for (int k = 0; k < 3; ++k) q.normal[static_cast<size_t>(k)] = static_cast<int8_t>(std::clamp(n[k], -127.0f, 127.0f));
            if (q.misc[1] == kCkWall || q.misc[1] == kCkSignal) q.misc[2] = static_cast<uint8_t>(seed);
            if (q.misc[1] == kCkSignal) q.misc[3] = static_cast<uint8_t>(q.misc[3] + 8 * axis);
            out.push_back(q);
        }
    }

    /// Furniture made by the user. Null: the built-in one goes here.
    const CityOwnModel* OwnProp(CityProp what, const V2& p, float yaw, float scale = 1.0f, int seed = 0, int axis = 0) {
        const CityOwnModel* m = kit.props[static_cast<size_t>(what)].Pick(Key(p));
        if (!m) return nullptr;
        const V3 at = G(p), mid = (m->lo + m->hi) * 0.5f * scale, half = (m->hi - m->lo) * 0.5f * scale;
        const bool large = what == CityProp::Palm || what == CityProp::Fountain;
        Stamp(large && !c.full ? m->far_ : m->near_, large ? c.own : c.ownDetail, at, yaw, V3(scale), seed, axis);
        const bool post = what == CityProp::Lamp || what == CityProp::LampTall || what == CityProp::Signal || what == CityProp::Palm;
        if (post) SolidBox(at + V3(0, 0, mid.z), V3(0.12f, 0.12f, half.z), yaw);
        else SolidBox(at + Turned(mid, yaw), what == CityProp::Fountain ? half * V3(0.8f, 0.8f, 0.3f) : half, yaw);
        return m;
    }

    /// Building made by the user on a plot. attached: next to the street and as wide as the plot.
    bool OwnBuilding(CityBuilding what, const Plot& p, bool attached) {
        const CityOwnSlot& slot = kit.buildings[static_cast<size_t>(what)];
        const uint32_t key = Key(p.At(p.W * 0.5f, p.H * 0.5f));
        const CityOwnModel* m = slot.Pick(key);
        if (!m) return false;
        auto fit = [&](const CityOwnModel& o) { return std::min({1.0f, p.W / std::max(o.hi.x - o.lo.x, 0.5f), p.H / std::max(o.hi.y - o.lo.y, 0.5f)}); };
        if (fit(*m) < 0.8f) { // Another one may suit this plot better
            for (const auto& o : slot.own) {
                if (fit(o) > fit(*m)) m = &o;
            }
        }
        const float k = fit(*m);
        V3 size = (m->hi - m->lo) * k;
        const float wide = attached ? std::clamp(p.W / size.x, 1.0f, 1.15f) : 1.0f;
        size.x *= wide;
        const float front = attached ? 0.0f : std::clamp((p.H - size.y) * 0.35f, 0.0f, 6.0f), x = (p.W - size.x) * 0.5f;
        const Plot f = p.Sub(x, front, x + size.x, front + size.y);
        float drop = 0.0f;
        const float z = Level(f, &drop);
        const V3 at(f.At(f.W * 0.5f, f.H * 0.5f), z), scale(k * wide, k, k);
        const size_t first = c.own.size();
        Stamp(c.full ? m->near_ : m->far_, c.own, at, p.Yaw(), scale, static_cast<int>(key % 250u));
        if (c.full) {
            std::vector<CityVertex> simple;
            Stamp(m->far_, simple, at, p.Yaw(), scale, 0);
            Solid(simple, 0);
        }
        for (size_t i = first; i < c.own.size(); ++i) c.hi.z = std::max(c.hi.z, c.own[i].pos.z);
        Base();
        if (drop > 0.4f) { // Foundations on a slope, only under the walls
            V2 a(1e9f), z1(-1e9f);
            for (const CityVertex& q : m->far_) {
                if (q.pos.z > m->lo.z + 0.1f * (m->hi.z - m->lo.z)) continue;
                a = glm::min(a, V2(q.pos));
                z1 = glm::max(z1, V2(q.pos));
            }
            const V2 middle = V2(m->lo + m->hi) * 0.5f, s(k * wide, k), size2(f.W, f.H);
            a = glm::clamp((a - middle) * s + size2 * 0.5f + 0.03f, V2(0.0f), size2);
            z1 = glm::clamp((z1 - middle) * s + size2 * 0.5f - 0.03f, V2(0.0f), size2);
            const Plot w = f.Sub(a.x, a.y, z1.x, z1.y);
            for (int e = 0; e < 4 && z1.x > a.x && z1.y > a.y; ++e) Plain(w.q[e], w.q[(e + 1) & 3], z - drop, z - 0.02f, kCtConcrete, V3(0.8f));
        }
        if (front > 1.5f) Over(p.Sub(p.W * 0.5f - 0.7f, 0.0f, p.W * 0.5f + 0.7f, front + 0.3f), kCtPaving, 0.25f);
        c.lamps.push_back({V3(f.At(f.W * 0.5f, -0.5f), z + std::min(2.8f, size.z)), V3(1.0f, 0.85f, 0.6f), 3.4f, z});
        return true;
    }

    // ------------------------------------------------------------------------------------------------------- Ground

    /// Ground following the hills. uv in metres * scale.
    void Floor(const Plot& f, int layer, float scale, const V3& tint = V3(1.0f), int kind = kCkRoad, float up = 0.0f, bool unit = false) {
        Set(layer, tint, kind);
        const int nx = std::clamp(static_cast<int>(std::ceil(f.W / 11.0f)), 1, 12), ny = std::clamp(static_cast<int>(std::ceil(f.H / 11.0f)), 1, 12);
        for (int y = 0; y < ny; ++y) {
            for (int x = 0; x < nx; ++x) {
                const float x0 = f.W * static_cast<float>(x) / static_cast<float>(nx), x1 = f.W * static_cast<float>(x + 1) / static_cast<float>(nx);
                const float y0 = f.H * static_cast<float>(y) / static_cast<float>(ny), y1 = f.H * static_cast<float>(y + 1) / static_cast<float>(ny);
                auto uv = [&](float u, float v) { return unit ? V2(u / f.W, v / f.H) : V2(u, v) * scale; };
                g.Quad(G(f.At(x0, y0), up), G(f.At(x1, y0), up), G(f.At(x1, y1), up), G(f.At(x0, y1), up), uv(x0, y0), uv(x1, y0), uv(x1, y1), uv(x0, y1));
            }
        }
    }
    /// Thin layer over the ground, only nearby.
    void Over(const Plot& f, int layer, float scale, const V3& tint = V3(1.0f), int kind = kCkRoad, float up = 0.035f) {
        Detail();
        Floor(f, layer, scale, tint, kind, up);
        Base();
    }

    void Streets() {
        struct Side { V2 a, d, n; float L, t0, t1, h; };
        std::array<Side, 4> s;
        const glm::ivec3 at[4] = {{b.i, b.j, 0}, {b.i + 1, b.j, 1}, {b.i + 1, b.j + 1, 2}, {b.i, b.j + 1, 3}}; // Crossing and direction
        for (size_t k = 0; k < 4; ++k) {
            const V2 a = b.node[k], e = b.node[(k + 1) & 3];
            s[k].a = a;
            s[k].L = glm::distance(a, e);
            s[k].d = (e - a) / s[k].L;
            s[k].n = Left(s[k].d);
            s[k].h = b.half[k];
            s[k].t0 = plan.ArmStart(at[k].x, at[k].y, at[k].z);
            const glm::ivec3 o = at[(k + 1) & 3];
            s[k].t1 = s[k].L - plan.ArmStart(o.x, o.y, at[k].z + 2);
        }
        auto R = [&](const V2& p, float up = 0.0f) { return V3(p, plan.StreetHeight(p) + up); };
        std::vector<V2> loop[4]; // Curb line of each side, and the rounded corner before it
        std::vector<V2> bend[4];
        for (size_t k = 0; k < 4; ++k) {
            const size_t p = (k + 3) & 3;
            const bool round = b.road[k] && b.road[p];
            const V2 C = b.curb[k];
            if (round) {
                const V2 a = C - s[p].d * kCityCorner, e = C + s[k].d * kCityCorner;
                for (int i = 0; i <= 5; ++i) {
                    const float t = static_cast<float>(i) / 5.0f;
                    bend[k].push_back(glm::mix(glm::mix(a, C, t), glm::mix(C, e, t), t));
                }
            } else {
                bend[k].push_back(C);
            }
        }
        for (size_t k = 0; k < 4; ++k) {
            const size_t p = (k + 3) & 3, n = (k + 1) & 3;
            // Crossing: a fan from its centre
            if (b.road[k] || b.road[p]) {
                std::vector<V2> f;
                if (b.road[k]) {
                    f.push_back(s[k].a + s[k].d * s[k].t0);
                    f.push_back(f.back() + s[k].n * s[k].h);
                }
                for (auto it = bend[k].rbegin(); it != bend[k].rend(); ++it) f.push_back(*it);
                if (b.road[p]) {
                    f.push_back(s[p].a + s[p].d * s[p].t1 + s[p].n * s[p].h);
                    f.push_back(s[p].a + s[p].d * s[p].t1);
                }
                Set(kCtAsphalt, V3(1.0f), kCkRoad);
                for (size_t i = 0; i + 1 < f.size(); i += 2) {
                    const V2 q = f[std::min(i + 2, f.size() - 1)];
                    g.Quad(R(b.node[k]), R(f[i]), R(f[i + 1]), R(q), b.node[k] * 0.12f, f[i] * 0.12f, f[i + 1] * 0.12f, q * 0.12f);
                }
            }
            // Half of the street: from its centre to the curb
            const V2 c0 = bend[k].back(), c1 = bend[n].front();
            const int parts = std::max(1, static_cast<int>(glm::distance(c0, c1) / 10.0f));
            for (int i = 0; i <= parts; ++i) loop[k].push_back(glm::mix(c0, c1, static_cast<float>(i) / static_cast<float>(parts)));
            if (b.road[k]) {
                auto piece = [&](float t0, float t1, int layer, float v0, float v1) {
                    Set(layer, V3(1.0f), kCkRoad);
                    const V2 p0 = s[k].a + s[k].d * t0, p1 = s[k].a + s[k].d * t1, o = s[k].n * s[k].h;
                    g.Quad(R(p0), R(p1), R(p1 + o), R(p0 + o), {0, v0}, {0, v1}, {1, v1}, {1, v0});
                };
                const float a = s[k].t0, e = s[k].t1, mark = std::min(6.0f, (e - a) * 0.4f);
                piece(a, a + mark, kCtStopLine, 0.0f, 1.0f); // Traffic on this side arrives here
                piece(e - mark, e, kCtCrosswalk, 1.0f, 0.0f);
                const float from = a + mark, to = e - mark;
                const int m = std::max(1, static_cast<int>(std::round((to - from) / 9.0f)));
                for (int i = 0; i < m; ++i) {
                    piece(Lerp(from, to, static_cast<float>(i) / static_cast<float>(m)), Lerp(from, to, static_cast<float>(i + 1) / static_cast<float>(m)), b.avenue[k] ? kCtAvenue : kCtStreet,
                          static_cast<float>(i), static_cast<float>(i + 1));
                }
            }
        }
        // Outside of a bend of the ring road
        for (size_t k = 0; k < 4; ++k) {
            const size_t p = (k + 3) & 3;
            const glm::ivec3 o = at[k];
            if (b.road[k] || b.road[p] || !plan.HasRoad(o.x, o.y, o.z + 2) || !plan.HasRoad(o.x, o.y, o.z + 3)) continue;
            const V2 x = s[k].d * plan.HalfWidth(o.x, o.y, o.z + 3), y = -s[p].d * plan.HalfWidth(o.x, o.y, o.z + 2);
            Set(kCtAsphalt, V3(1.0f), kCkRoad);
            g.Quad(R(b.node[k]), R(b.node[k] + x), R(b.node[k] + (x + y) * 0.8f), R(b.node[k] + y));
        }
        // Pavement and its edge
        const bool active = plan.Active(b.i, b.j);
        const V3 stone = b.district == D::Humble || b.district == D::Industrial ? V3(0.88f, 0.86f, 0.82f) : V3(1.0f);
        for (size_t k = 0; k < 4; ++k) {
            const size_t n = (k + 1) & 3;
            const auto& l = loop[k];
            auto edge = [&](const V2& a, const V2& e, bool road) {
                if (!road) return;
                Set(kCtPlain, V3(0.66f, 0.65f, 0.62f), kCkRoad);
                g.Quad(R(a), R(e), R(e, kCityCurb), R(a, kCityCurb));
            };
            if (!active) { // Gravel shoulder where the countryside starts
                if (!b.road[k]) continue;
                Set(kCtDirt, V3(0.95f, 0.95f, 0.85f), kCkRoad);
                for (size_t i = 0; i + 1 < l.size(); ++i) {
                    const V2 o = s[k].n * 2.6f;
                    g.Quad(R(l[i]), R(l[i + 1]), R(l[i + 1] + o, -0.5f), R(l[i] + o, -0.5f), {0, 0}, {2, 0}, {2, 0.6f}, {0, 0.6f});
                }
                continue;
            }
            const int layer = b.road[k] ? kCtPavement : kCtPaving;
            const float uvs = b.road[k] ? 0.16f : 0.12f;
            for (size_t i = 0; i + 1 < l.size(); ++i) {
                edge(l[i], l[i + 1], b.road[k]);
                const float t0 = static_cast<float>(i) / static_cast<float>(l.size() - 1), t1 = static_cast<float>(i + 1) / static_cast<float>(l.size() - 1);
                const V2 a = glm::mix(b.lot[k], b.lot[n], t0), e = glm::mix(b.lot[k], b.lot[n], t1);
                Set(layer, stone, kCkRoad);
                auto uv = [&](const V2& p) { return V2(glm::dot(p - s[k].a, s[k].d), glm::dot(p - s[k].a, s[k].n)) * uvs; };
                g.Quad(G(l[i]), G(l[i + 1]), G(e), G(a), uv(l[i]), uv(l[i + 1]), uv(e), uv(a));
            }
            const auto& r = bend[k];
            for (size_t i = 0; i + 1 < r.size(); ++i) {
                edge(r[i], r[i + 1], true);
                Set(kCtPavement, stone, kCkRoad);
                g.Quad(G(b.lot[k]), G(r[i]), G(r[i + 1]), G(b.lot[k]), b.lot[k] * 0.16f, r[i] * 0.16f, r[i + 1] * 0.16f, b.lot[k] * 0.16f);
            }
        }
        if (!active) return;
        for (size_t k = 0; k < 4; ++k) StreetSide(k, s[k].a, s[k].d, s[k].n, s[k].L, s[k].t0, s[k].t1, at[k]);
    }

    // ----------------------------------------------------------------------------------------------------- Furniture

    void Lamp(const V2& p, const V2& toRoad, bool tall) {
        const float h = tall ? 8.2f : 6.0f, arm = tall ? 2.2f : 1.3f;
        const V3 f = G(p), top = f + V3(0, 0, h), head = top + V3(toRoad * arm, 0.25f);
        const float turn = YawOf(Left(toRoad));
        if (const auto* m = OwnProp(tall ? CityProp::LampTall : CityProp::Lamp, p, turn)) {
            c.lamps.push_back({m->light.z > 0.5f ? f + Turned(m->light, turn) : f + V3(0, 0, m->hi.z * 0.95f), V3(1.0f, 0.74f, 0.40f), tall ? 9.0f : 7.0f, plan.StreetHeight(p)});
            return;
        }
        Detail();
        const V3 metal = b.district == D::OldTown || b.district == D::Shopping ? V3(0.14f, 0.20f, 0.17f) : V3(0.42f, 0.43f, 0.43f);
        Set(kCtPlain, metal);
        g.Tube(f, top, 0.085f, 0.05f, 5, false);
        g.Tube(top, head, 0.045f, 0.04f, 4, false);
        g.Box(head, V3(0.36f, 0.13f, 0.06f), YawOf(toRoad), 0.0f, true);
        Set(kCtPlain, V3(1.0f, 0.86f, 0.62f), kCkNeon);
        g.Box(head - V3(0, 0, 0.075f), V3(0.26f, 0.09f, 0.025f), YawOf(toRoad), 0.0f, true);
        Base();
        SolidBox(f + V3(0, 0, h * 0.5f), V3(0.08f, 0.08f, h * 0.5f), 0.0f);
        c.lamps.push_back({head - V3(0, 0, 0.15f), V3(1.0f, 0.74f, 0.40f), tall ? 9.0f : 7.0f, plan.StreetHeight(V2(head))});
    }

    void Signal(size_t k, const V2& p, const V2& d, const V2& n, const glm::ivec3& node) {
        const V3 f = G(p), top = f + V3(0, 0, 5.9f), end = top - V3(n * (b.half[k] * 0.62f), -0.15f);
        if (OwnProp(CityProp::Signal, p, YawOf(Left(d)), 1.0f, plan.SignalOffset(node.x, node.y), node.z & 1)) return;
        Detail();
        Set(kCtPlain, V3(0.24f, 0.26f, 0.24f));
        g.Tube(f, top, 0.10f, 0.07f, 6, false);
        g.Tube(top, end, 0.06f, 0.05f, 5, false);
        const int offset = plan.SignalOffset(node.x, node.y), axis = node.z & 1;
        auto head = [&](const V3& m, const V2& face) {
            const float yaw = YawOf(face);
            Set(kCtPlain, V3(0.07f, 0.08f, 0.07f));
            g.Box(m, V3(0.12f, 0.19f, 0.52f), yaw, 0.0f, true);
            for (int l = 0; l < 3; ++l) {
                Set(kCtPlain, l == 0 ? V3(1.0f, 0.10f, 0.06f) : l == 1 ? V3(1.0f, 0.68f, 0.08f) : V3(0.12f, 0.95f, 0.36f), kCkSignal, static_cast<float>(l + 8 * axis));
                g.seed = offset;
                const V3 q = m + V3(face * 0.135f, 0.32f - 0.32f * static_cast<float>(l));
                g.Tube(q - V3(face * 0.02f, 0.0f), q, 0.12f, 0.12f, 8, true);
                g.seed = 0;
            }
        };
        head(end - V3(0, 0, 0.5f), d);
        if (b.avenue[k]) head(glm::mix(top, end, 0.45f) - V3(0, 0, 0.5f), d);
        head(f + V3(d * 0.2f, 3.0f), d);
        Base();
        SolidBox(f + V3(0, 0, 3.0f), V3(0.1f, 0.1f, 3.0f), 0.0f);
    }

    void Bench(const V2& p, float yaw) {
        if (OwnProp(CityProp::Bench, p, yaw)) return;
        const V3 f = G(p);
        Detail();
        Set(kCtWood, V3(0.9f, 0.75f, 0.6f));
        const V2 u(-std::sin(yaw), std::cos(yaw));
        g.Box(f + V3(0, 0, 0.45f), V3(0.85f, 0.22f, 0.03f), yaw, 0.0f, true);
        g.Box(f + V3(u * 0.24f, 0.72f), V3(0.85f, 0.03f, 0.16f), yaw, 0.0f, true);
        Set(kCtPlain, V3(0.18f));
        for (float s : {-0.7f, 0.7f}) g.Box(f + V3(V2(std::cos(yaw), std::sin(yaw)) * s, 0.22f), V3(0.04f, 0.20f, 0.22f), yaw);
        Base();
        SolidBox(f + V3(0, 0, 0.24f), V3(0.85f, 0.24f, 0.24f), yaw);
    }

    void SmallThing(const V2& p, float yaw, int what) {
        if (OwnProp(static_cast<CityProp>(static_cast<int>(CityProp::Bin) + std::min(what, 6)), p, yaw)) return;
        const V3 f = G(p);
        Detail();
        V3 half(0.2f, 0.2f, 0.45f);
        switch (what) {
        case 0: // Bin
            Set(kCtPlain, V3(0.16f, 0.30f, 0.20f));
            g.Tube(f, f + V3(0, 0, 0.9f), 0.24f, 0.28f, 7);
            break;
        case 1: // Hydrant
            Set(kCtPlain, V3(0.80f, 0.14f, 0.08f));
            g.Tube(f, f + V3(0, 0, 0.6f), 0.13f, 0.12f, 6, false);
            g.Tube(f + V3(0, 0, 0.6f), f + V3(0, 0, 0.78f), 0.15f, 0.04f, 6);
            g.Box(f + V3(0, 0, 0.45f), V3(0.2f, 0.06f, 0.06f), yaw);
            half = V3(0.14f, 0.14f, 0.4f);
            break;
        case 2: // Letter box
            Set(kCtPlain, V3(0.10f, 0.20f, 0.50f));
            g.Box(f + V3(0, 0, 0.72f), V3(0.28f, 0.26f, 0.5f), yaw);
            g.Box(f + V3(0, 0, 0.12f), V3(0.22f, 0.2f, 0.12f), yaw);
            half = V3(0.28f, 0.26f, 0.6f);
            break;
        case 3: // Phone box
            Set(kCtPlain, V3(0.62f, 0.10f, 0.08f));
            g.Box(f + V3(0, 0, 2.2f), V3(0.46f, 0.46f, 0.16f), yaw, 0.0f, true);
            g.Box(f + V3(0, 0, 0.12f), V3(0.46f, 0.46f, 0.12f), yaw);
            for (int k = 0; k < 4; ++k) {
                const float a = yaw + 0.7854f + 1.5708f * static_cast<float>(k);
                g.Box(f + V3(V2(std::cos(a), std::sin(a)) * 0.59f, 1.1f), V3(0.045f, 0.045f, 1.0f), yaw);
            }
            Set(kCtPlain, V3(0.18f));
            g.Box(f + V3(V2(std::cos(yaw), std::sin(yaw)) * 0.3f, 1.35f), V3(0.1f, 0.2f, 0.28f), yaw);
            half = V3(0.46f, 0.46f, 1.1f);
            break;
        case 4: // Newspapers
            Set(kCtPlain, (rng.Next() & 1u) ? V3(0.85f, 0.62f, 0.10f) : V3(0.16f, 0.36f, 0.66f));
            g.Box(f + V3(0, 0, 0.55f), V3(0.24f, 0.2f, 0.42f), yaw);
            half = V3(0.24f, 0.2f, 0.5f);
            break;
        case 5: // Planter
            Set(kCtConcrete, V3(1.1f));
            g.Box(f + V3(0, 0, 0.25f), V3(0.9f, 0.45f, 0.25f), yaw, 0.5f);
            Set(kCtHedge, V3(1.2f), kCkGrass);
            g.Box(f + V3(0, 0, 0.62f), V3(0.8f, 0.36f, 0.22f), yaw, 0.7f);
            half = V3(0.9f, 0.45f, 0.4f);
            break;
        default: // Rubbish bags
            Set(kCtPlain, V3(0.09f, 0.09f, 0.10f));
            for (int k = 0; k < 3; ++k) {
                const V3 q = f + V3(rng.Range(-0.5f, 0.5f), rng.Range(-0.3f, 0.3f), 0.0f);
                g.Tube(q, q + V3(0, 0, 0.32f), 0.30f, 0.22f, 6, false);
                g.Tube(q + V3(0, 0, 0.32f), q + V3(0, 0, 0.56f), 0.22f, 0.04f, 6);
            }
            half = V3(0.4f, 0.3f, 0.2f);
            break;
        }
        Base();
        SolidBox(f + V3(0, 0, half.z), half, yaw);
    }

    void BusStop(const V2& p, const V2& d, const V2& n) {
        const V3 f = G(p);
        const float yaw = YawOf(d);
        if (OwnProp(CityProp::BusStop, p, yaw)) return;
        Detail();
        Set(kCtPlain, V3(0.26f, 0.30f, 0.32f));
        g.Box(f + V3(0, 0, 2.5f), V3(2.0f, 0.75f, 0.06f), yaw, 0.0f, true);
        for (float s : {-1.9f, 1.9f}) g.Box(f + V3(d * s + n * 0.65f, 1.25f), V3(0.05f, 0.05f, 1.25f), yaw);
        Set(kCtFGlass, V3(1.0f));
        g.Box(f + V3(n * 0.68f, 1.4f), V3(1.85f, 0.03f, 0.9f), yaw, 0.12f);
        glm::vec4 uv;
        Set(CityBillboard(rng.Next(), uv), V3(1.0f), kCkSign);
        const V3 a = f + V3(d * -1.95f - n * 0.6f, 0.4f), e = f + V3(d * -1.95f + n * 0.6f, 0.4f), up(0, 0, 1.8f);
        g.Quad(e, a, a + up, e + up, {uv.x, uv.w}, {uv.z, uv.w}, {uv.z, uv.y}, {uv.x, uv.y});
        g.Quad(a, e, e + up, a + up, {uv.x, uv.w}, {uv.z, uv.w}, {uv.z, uv.y}, {uv.x, uv.y});
        Base();
        Bench(p + n * 0.3f, yaw);
        SolidBox(f + V3(n * 0.68f, 1.2f), V3(1.9f, 0.05f, 1.2f), yaw);
    }

    void StreetSide(size_t k, const V2& a, const V2& d, const V2& n, float L, float t0, float t1, const glm::ivec3& node) {
        const bool green = b.district == D::Suburb || b.district == D::Humble;
        if (!b.road[k]) { // Pedestrian walk: this half of it
            const float off = 3.2f;
            for (float t = 14.0f; t < L - 14.0f; t += 13.0f) {
                const V2 p = a + d * t + n * off;
                const int w = static_cast<int>(t / 13.0f) % 3;
                if (w == 0) Tree(p, 0.75f);
                else if (w == 1 && density > 0.1f) Bench(p, YawOf(d) + 3.1416f);
                else if (density > 0.1f) SmallThing(p, YawOf(d), 5);
            }
            if (k < 2) Lamp(a + d * (L * 0.5f) + n * 0.4f, n, false);
            return;
        }
        const float edge = b.half[k];
        if (plan.HasSignals(node.x, node.y)) Signal(k, a + d * (t0 + 0.6f) + n * (edge + 0.7f), d, n, node);
        const float step = b.avenue[k] ? 27.0f : green ? 34.0f : 29.0f;
        const int lamps = std::max(1, static_cast<int>((t1 - t0 - 10.0f) / step));
        for (int i = 0; i <= lamps; ++i) Lamp(a + d * (t0 + 7.0f + (t1 - t0 - 14.0f) * static_cast<float>(i) / static_cast<float>(lamps)) + n * (edge + 0.6f), -n, b.avenue[k]);
        const float treeEvery = b.district == D::Industrial ? 99.0f : b.district == D::OldTown ? 22.0f : 13.5f;
        for (float t = t0 + 11.0f; t < t1 - 9.0f; t += treeEvery) {
            const V2 p = a + d * t + n * (edge + 0.95f);
            if (!green) {
                Detail();
                Set(kCtDirt, V3(0.8f), kCkRoad);
                g.Box(G(p, 0.005f), V3(0.6f, 0.6f, 0.02f), YawOf(d));
                Base();
            }
            Tree(p, green ? 0.8f : 0.68f);
        }
        const float yaw = YawOf(d);
        for (float t = t0 + 15.0f; t < t1 - 10.0f; t += 8.5f) {
            if (rng.F() > 0.42f * density) continue;
            const V2 p = a + d * (t + 1.6f) + n * (edge + 0.75f);
            const int r = rng.Int(10);
            if (green) SmallThing(p, yaw, r < 3 ? 1 : r < 6 ? 2 : b.district == D::Humble ? 6 : 0);
            else SmallThing(p, yaw, r < 3 ? 0 : r < 5 ? 1 : r < 6 ? 2 : r < 7 ? 3 : r < 8 ? 4 : b.district == D::OldTown || b.district == D::Industrial ? 6 : 5);
        }
        if (b.avenue[k] && !green && b.district != D::Industrial && Chance(0.6f * density)) BusStop(a + d * (0.5f * (t0 + t1) + 5.0f) + n * (edge + 1.8f), d, n);
        if (!b.avenue[k]) { // Parked cars, facing the traffic of this side
            for (float t = t0 + 10.0f; t < t1 - 10.0f; t += 6.4f) {
                if (rng.F() > plan.Settings().parkedCars * (b.district == D::Suburb ? 0.4f : 0.72f)) continue;
                Park(a + d * t + n * (edge - 1.12f), -d);
            }
        }
    }

    void Park(const V2& p, const V2& d, float up = 0.0f) {
        static const CityVehicle kRich[8] = {CityVehicle::Coupe, CityVehicle::Suv, CityVehicle::Sedan, CityVehicle::Taxi, CityVehicle::Sedan, CityVehicle::Hatchback, CityVehicle::Suv, CityVehicle::Muscle};
        static const CityVehicle kPoor[8] = {CityVehicle::Classic, CityVehicle::Pickup, CityVehicle::Hatchback, CityVehicle::Van, CityVehicle::Classic, CityVehicle::Muscle, CityVehicle::Sedan, CityVehicle::Pickup};
        const bool poor = b.district == D::Humble || b.district == D::Industrial || b.district == D::OldTown;
        const CityVehicle type = (poor ? kPoor : kRich)[rng.Int(8)];
        auto h = [&](const V2& q) { return plan.StreetHeight(q) + up; };
        CityParkedCar car{V3(p, h(p)), YawOf(d) + rng.Range(-0.03f, 0.03f), 0.0f, type, rng.Next()};
        car.pitch = std::atan2(h(p + d * 1.4f) - h(p - d * 1.4f), 2.8f);
        c.parked.push_back(car);
        const V3 half = kit.Vehicle(type, car.seed).half;
        SolidBox(car.pos + V3(0, 0, half.z * 0.62f + 0.12f), V3(half.x, half.y, half.z * 0.62f), car.yaw);
        SolidBox(car.pos + V3(0, 0, half.z * 1.5f), V3(half.x * 0.42f, half.y * 0.72f, half.z * 0.5f), car.yaw);
    }

    // ----------------------------------------------------------------------------------------------------- Buildings

    /// Level of a floor and how deep its foundations go.
    float Level(const Plot& f, float* outDrop = nullptr) const {
        float lo = 1e9f, hi = -1e9f;
        for (const V2& p : f.q) {
            lo = std::min(lo, Z(p));
            hi = std::max(hi, Z(p));
        }
        if (outDrop) *outDrop = hi - lo + 0.3f;
        return hi + 0.04f;
    }

    void Facade(const V2& a, const V2& e, float z0, float z1, const Style& s) {
        const float len = glm::distance(a, e), bays = std::max(1.0f, std::round(len / s.bay)), floors = std::max(1.0f, std::round((z1 - z0) / s.floorH));
        Set(s.wall, s.tint, kCkWall, s.glow);
        g.Wall(V3(a, z0), V3(e, z0), z1 - z0, V2(bays, floors) * 0.5f, z0 - Z(a) < 1.0f ? 0.74f : 0.94f, 1.0f);
    }

    void Plain(const V2& a, const V2& e, float z0, float z1, int layer, const V3& tint, float scale = 0.25f) {
        Set(layer, tint);
        g.Wall(V3(a, z0), V3(e, z0), z1 - z0, V2(glm::distance(a, e), z1 - z0) * scale, 0.78f, 1.0f);
    }

    /// Sign on a wall seen from the right of a -> e.
    void Sign(const V2& a, const V2& e, float z0, float z1, int layer, const glm::vec4& uv, float out = 0.14f, int kind = kCkSign) {
        const V2 d = glm::normalize(e - a), o = -Left(d) * out;
        if (z1 - z0 < 3.0f) Detail(); // Billboards are seen from far away
        Set(kCtPlain, V3(0.2f));
        const V2 m = (a + e) * 0.5f + o * 0.5f;
        g.Box(V3(m, (z0 + z1) * 0.5f), V3(glm::distance(a, e) * 0.5f, out * 0.48f, (z1 - z0) * 0.5f), YawOf(d), 0.0f, true);
        Set(layer, V3(1.0f), kind);
        const V3 p(a + o, z0), q(e + o, z0), up(0, 0, z1 - z0);
        g.Quad(p, q, q + up, p + up, {uv.x, uv.w}, {uv.z, uv.w}, {uv.z, uv.y}, {uv.x, uv.y});
        Base();
    }

    void Neon(const V3& a, const V3& e, const V3& color, float r = 0.06f) {
        Set(kCtPlain, color, kCkNeon);
        g.Tube(a, e, r, r, 4, false);
    }

    void RoofFlat(const Plot& f, float z, float parapet, int layer, const V3& tint, const Style& s) {
        Set(layer, tint);
        g.Quad(V3(f.q[0], z), V3(f.q[1], z), V3(f.q[2], z), V3(f.q[3], z), {0, 0}, V2(f.W, 0) * 0.12f, V2(f.W, f.H) * 0.12f, V2(0, f.H) * 0.12f);
        if (parapet <= 0.0f) return;
        for (int k = 0; k < 4; ++k) Plain(f.q[(k + 1) & 3], f.q[k], z, z + parapet, s.plain, s.tint * 0.85f);
        if (s.cornice) {
            Detail();
            Set(kCtPlain, s.tint * V3(0.95f));
            for (int k = 0; k < 4; ++k) {
                const V2 a = f.q[k], e = f.q[(k + 1) & 3], d = glm::normalize(e - a);
                g.Box(V3((a + e) * 0.5f - Left(d) * 0.12f, z + parapet - 0.14f), V3(glm::distance(a, e) * 0.5f + 0.25f, 0.22f, 0.16f), YawOf(d), 0.0f, true);
            }
            Base();
        }
    }

    void RoofThings(const Plot& f, float z, int floors) {
        if (f.W < 7.0f || f.H < 7.0f) return;
        Detail();
        const float yaw = f.Yaw();
        auto spot = [&] { return V3(f.At(rng.Range(0.2f, 0.8f) * f.W, rng.Range(0.25f, 0.75f) * f.H), z); };
        const int n = 1 + rng.Int(3);
        for (int i = 0; i < n; ++i) { // Air conditioning
            const V3 p = spot();
            Set(kCtMetal, V3(0.85f));
            g.Box(p + V3(0, 0, 0.55f), V3(rng.Range(0.7f, 1.3f), 0.7f, 0.55f), yaw, 0.3f);
        }
        if (floors >= 3) { // Stairs
            const V3 p = spot();
            Base();
            Set(kCtConcrete, V3(1.05f));
            g.Box(p + V3(0, 0, 1.3f), V3(1.7f, 2.2f, 1.3f), yaw, 0.3f);
            Detail();
        }
        if (b.district == D::OldTown && floors >= 4 && Chance(0.6f)) { // Water tank
            const V3 p = spot();
            Base();
            Set(kCtWood, V3(0.75f, 0.62f, 0.5f));
            g.Tube(p + V3(0, 0, 2.2f), p + V3(0, 0, 5.2f), 1.5f, 1.4f, 9, false);
            Set(kCtMetal, V3(0.5f));
            g.Tube(p + V3(0, 0, 5.2f), p + V3(0, 0, 6.3f), 1.6f, 0.05f, 9, false);
            for (int k = 0; k < 4; ++k) g.Box(p + V3((k & 1) ? 1.0f : -1.0f, (k & 2) ? 1.0f : -1.0f, 1.1f), V3(0.09f, 0.09f, 1.1f), 0.0f);
        } else if (floors >= 2 && floors <= 5 && (b.district == D::Shopping || b.district == D::Entertainment || b.district == D::OldTown) && Chance(0.22f)) { // Billboard
            const V2 a = f.At(f.W * 0.5f - 4.0f, 1.0f), e = f.At(f.W * 0.5f + 4.0f, 1.0f);
            glm::vec4 uv;
            const int layer = CityBillboard(rng.Next(), uv);
            Sign(a, e, z + 1.6f, z + 5.6f, layer, uv, 0.2f);
            Detail();
            Set(kCtPlain, V3(0.25f));
            for (float s : {0.2f, 0.8f}) g.Box(V3(glm::mix(a, e, s), z + 0.9f), V3(0.08f, 0.08f, 0.9f), yaw);
        }
        Base();
    }

    void Awning(const V2& a, const V2& e, float z, const V3& tint) {
        const V2 d = glm::normalize(e - a), o = -Left(d) * 1.3f;
        Detail();
        Set(kCtAwning, tint);
        const float r = std::round(glm::distance(a, e) / 1.6f) * 0.5f;
        const V3 up(0, 0, 0.75f);
        g.Quad(V3(a + o, z), V3(e + o, z), V3(e, z) + up, V3(a, z) + up, {0, 1}, {r, 1}, {r, 0}, {0, 0});
        g.Quad(V3(a, z) + up, V3(e, z) + up, V3(e + o, z), V3(a + o, z), {0, 0}, {r, 0}, {r, 1}, {0, 1});
        g.Wall(V3(a + o, z - 0.22f), V3(e + o, z - 0.22f), 0.22f, {r, 0.2f}, 0.9f, 1.0f);
        Base();
    }

    /// Ground floor of shops on one street.
    void Shops(const V2& a, const V2& e, float z, const Style& s) {
        const float len = glm::distance(a, e);
        const int n = std::max(1, static_cast<int>(std::round(len / s.unit)));
        static const V3 kCloth[6] = {{0.75f, 0.16f, 0.14f}, {0.16f, 0.40f, 0.28f}, {0.18f, 0.28f, 0.52f}, {0.80f, 0.58f, 0.16f}, {0.46f, 0.20f, 0.36f}, {0.85f, 0.80f, 0.70f}};
        for (int i = 0; i < n; ++i) {
            const V2 p = glm::mix(a, e, static_cast<float>(i) / static_cast<float>(n)), q = glm::mix(a, e, static_cast<float>(i + 1) / static_cast<float>(n));
            const bool closed = s.ground == kCtShop && rng.F() < (b.district == D::Humble ? 0.4f : 0.1f);
            const int layer = closed ? kCtShutter : s.ground;
            Set(layer, s.ground == kCtLobby ? V3(1.0f) : glm::mix(s.tint, V3(1.0f), 0.4f), kCkWall, closed ? 0.0f : 0.9f);
            g.seed = rng.Int(250);
            g.Wall(V3(p, z), V3(q, z), s.groundH, {1, 1}, 0.8f, 0.96f);
            if (!s.sign || s.ground == kCtLobby) continue;
            glm::vec4 uv;
            const int sl = CitySign(rng.F() < 0.4f ? CitySignGroup::Food : s.signs, rng.Next(), uv);
            const V2 m = (p + q) * 0.5f, h = (q - p) * 0.46f;
            Sign(m - h, m + h, z + s.groundH - 0.95f, z + s.groundH - 0.1f, sl, uv);
            if (s.awning && !closed && Chance(0.6f)) Awning(m - h, m + h, z + s.groundH - 1.85f, Pick(kCloth));
            c.lamps.push_back({V3(m - Left(glm::normalize(q - p)) * 0.8f, z + 3.0f), closed ? V3(0.2f) : V3(1.0f, 0.82f, 0.55f), closed ? 0.0f : 3.6f, z});
        }
    }

    /// Body of a building. streets: bit k = the side k of the plot faces a street.
    float Mass(const Plot& f, int floors, const Style& s, int streets, float parapet = 0.9f, float from = -1e9f) {
        float drop = 0.0f;
        const bool onGround = from < -1e8f;
        const float z = onGround ? Level(f, &drop) : from;
        g.seed = rng.Int(250);
        const bool special = onGround && s.ground >= 0;
        const float first = special ? z + s.groundH : z, top = first + static_cast<float>(special ? floors - 1 : floors) * s.floorH;
        for (int k = 0; k < 4; ++k) {
            const V2 a = f.q[k], e = f.q[(k + 1) & 3];
            if (onGround) Plain(a, e, z - drop, z, kCtConcrete, V3(0.8f));
            if (special && ((streets >> k) & 1)) {
                Shops(a, e, z, s);
            } else if (special) {
                Plain(a, e, z, first, s.plain, s.tint);
            }
            if (top > first + 0.1f) Facade(a, e, first, top, s);
            if (parapet > 0.0f) Plain(a, e, top, top + parapet, s.plain, s.tint * 0.96f);
        }
        RoofFlat(f, top, parapet, kCtRoofTar, V3(1.0f), s);
        c.hi.z = std::max(c.hi.z, top + 7.0f);
        return top;
    }

    /// Sloped roof: hip = 0 leaves vertical gables, 1 slopes on the four sides.
    void RoofSloped(const Plot& f, float z, float rise, float hip, int layer, const V3& tint, const Style& s) {
        const float o = 0.55f, over = -0.55f * rise / (f.H * 0.5f);
        const V3 a(f.At(-o, -o), z + over), e(f.At(f.W + o, -o), z + over), h(f.At(f.W + o, f.H + o), z + over), d(f.At(-o, f.H + o), z + over);
        const float in = hip * f.H * 0.5f - (hip > 0.0f ? 0.0f : o);
        const V3 r0(f.At(in, f.H * 0.5f), z + rise), r1(f.At(f.W - in, f.H * 0.5f), z + rise);
        const float u = f.W * 0.22f, v = f.H * 0.14f;
        Set(layer, tint);
        g.Quad(a, e, r1, r0, {0, v}, {u, v}, {u, 0}, {0, 0});
        g.Quad(h, d, r0, r1, {0, v}, {u, v}, {u, 0}, {0, 0});
        if (hip > 0.0f) {
            g.Quad(e, h, r1, r1, {0, v}, {v * 2, v}, {v, 0}, {v, 0});
            g.Quad(d, a, r0, r0, {0, v}, {v * 2, v}, {v, 0}, {v, 0});
        } else {
            Set(s.plain, s.tint);
            const V3 g0(f.q[0], z), g1(f.q[1], z), g2(f.q[2], z), g3(f.q[3], z), t0(f.At(0, f.H * 0.5f), z + rise), t1(f.At(f.W, f.H * 0.5f), z + rise);
            g.Quad(g1, g2, t1, t1, {0, 1}, {2, 1}, {1, 0}, {1, 0});
            g.Quad(g3, g0, t0, t0, {0, 1}, {2, 1}, {1, 0}, {1, 0});
        }
        Set(kCtPlain, V3(0.5f)); // Underside of the eaves
        g.Quad(a, d, h, e);
        c.hi.z = std::max(c.hi.z, z + rise + 1.5f);
    }

    void Fence(const V2& a, const V2& e, float h, int layer, const V3& tint = V3(1.0f)) {
        Detail();
        Set(layer, tint, kCkCutout);
        const int n = std::max(1, static_cast<int>(glm::distance(a, e) / 12.0f));
        for (int i = 0; i < n; ++i) {
            const V3 p = G(glm::mix(a, e, static_cast<float>(i) / static_cast<float>(n))), q = G(glm::mix(a, e, static_cast<float>(i + 1) / static_cast<float>(n))), up(0, 0, h);
            const float u = std::round(glm::distance(p, q) / (layer == kCtPicket ? 1.6f : 2.5f));
            g.Quad(p, q, q + up, p + up, {0, 1}, {u, 1}, {u, 0}, {0, 0});
            for (const V3& t : {p, q, q + up, p, q + up, p + up, q, p, p + up, q, p + up, q + up}) c.solids.push_back(t); // From both sides
        }
        Base();
    }

    void Hedge(const V2& a, const V2& e, float h) {
        Detail();
        Set(kCtHedge, V3(1.15f), kCkGrass);
        const V2 d = e - a;
        if (glm::length(d) < 0.5f) return;
        g.Box(G((a + e) * 0.5f, h * 0.45f), V3(glm::length(d) * 0.5f, 0.35f, h * 0.55f), YawOf(d), 0.6f);
        Base();
        SolidBox(G((a + e) * 0.5f, h * 0.45f), V3(glm::length(d) * 0.5f, 0.35f, h * 0.55f), YawOf(d));
    }

    void Door(const Plot& f, float x, float z, const V3& tint) {
        const V2 a = f.At(x - 0.55f, -0.06f), e = f.At(x + 0.55f, -0.06f);
        Detail();
        Set(kCtDoor, tint);
        g.Wall(V3(a, z), V3(e, z), 2.3f, {1, 1}, 0.9f, 1.0f);
        Set(kCtConcrete, V3(1.0f));
        g.Box(V3(f.At(x, -0.6f), z - 0.25f), V3(0.9f, 0.6f, 0.25f), f.Yaw(), 0.3f);
        Base();
    }

    // ------------------------------------------------------------------------------------------------------- Recipes

    void House(const Plot& p, bool humble) {
        if (OwnBuilding(humble ? CityBuilding::Humble : CityBuilding::House, p, false)) {
            Tree(p.At(p.W * 0.12f, p.H - 2.5f), 0.85f);
            return;
        }
        static const V3 kWalls[8] = {{1.12f, 1.08f, 0.96f}, {0.95f, 1.05f, 1.12f}, {1.16f, 1.02f, 0.82f}, {1.0f, 1.12f, 0.98f}, {1.18f, 1.18f, 1.15f}, {1.14f, 0.92f, 0.84f}, {0.86f, 0.94f, 1.02f}, {1.1f, 1.05f, 0.75f}};
        static const V3 kRoofs[4] = {{0.62f, 0.46f, 0.40f}, {0.55f, 0.57f, 0.60f}, {0.72f, 0.60f, 0.46f}, {0.48f, 0.54f, 0.48f}};
        Style s;
        s.tint = Pick(kWalls) * (humble ? 0.92f : 1.0f);
        const int type = rng.Int(3);
        s.wall = type == 0 ? kCtFHouse : kCtFStucco;
        s.plain = type == 0 ? kCtSiding : kCtStucco;
        s.floorH = 3.0f;
        s.bay = 3.6f;
        const float front = humble ? 4.0f : 6.5f;
        const float w = std::min(p.W - 6.4f, rng.Range(9.0f, 12.5f)), d = rng.Range(7.5f, 9.5f);
        const bool mirror = Chance(0.5f);
        const float x0 = mirror ? 1.6f : p.W - w - 1.6f;
        const Plot h = p.Sub(x0, front, x0 + w, front + d);
        const int floors = humble ? 1 : 1 + rng.Int(2);
        const float z = Level(h);
        const float top = Mass(h, floors, s, 1, 0.0f);
        const V3 roof = Pick(kRoofs);
        const int tile = type == 1 ? kCtRoofTile : kCtShingle;
        if (humble && Chance(0.5f)) RoofFlat(h, top + 0.02f, 0.5f, kCtRoofTar, V3(1.0f), s);
        else RoofSloped(h, top, d * rng.Range(0.24f, 0.34f), Chance(0.5f) ? 1.0f : 0.0f, tile, tile == kCtRoofTile ? V3(1.0f) : roof, s);
        const V3 doorTint(rng.Range(0.6f, 1.4f), rng.Range(0.7f, 1.2f), rng.Range(0.7f, 1.3f));
        Door(h, w * 0.5f, z, doorTint);
        // Garage and its drive
        const float gx0 = mirror ? x0 + w : x0 - 4.0f;
        if (!humble) {
            const Plot ga = p.Sub(gx0, front + 1.0f, gx0 + 4.0f, front + 7.5f);
            Style gs = s;
            gs.wall = s.plain;
            gs.bay = 4.0f;
            const float gz = Level(ga);
            for (int k = 0; k < 4; ++k) Plain(ga.q[k], ga.q[(k + 1) & 3], gz - 1.0f, gz + 2.9f, s.plain, s.tint);
            RoofFlat(ga, gz + 2.9f, 0.0f, kCtRoofTar, V3(1.0f), gs);
            Detail();
            Set(kCtGarage, V3(1.15f));
            g.Wall(V3(ga.At(0.6f, -0.05f), gz), V3(ga.At(3.4f, -0.05f), gz), 2.3f, {1, 1}, 0.9f, 1.0f);
            Base();
            c.lamps.push_back({V3(ga.At(2.0f, -0.4f), gz + 2.6f), V3(1.0f, 0.85f, 0.6f), 3.0f, gz});
        }
        Over(p.Sub(gx0 + 0.5f, 0.0f, gx0 + 3.5f, front + 1.0f), kCtConcrete, 0.25f);
        Over(p.Sub(x0 + w * 0.5f - 0.6f, 0.0f, x0 + w * 0.5f + 0.6f, front), kCtPaving, 0.25f, V3(1.0f), kCkRoad, 0.03f);
        if (Chance(plan.Settings().parkedCars * 0.7f)) Park(p.At(gx0 + 2.0f, front - 2.4f), Chance(0.5f) ? p.In() : -p.In(), kCityCurb + 0.04f);
        // Garden
        const int edge = humble ? kCtFence : kCtPicket;
        const float fh = humble ? 1.3f : 1.0f;
        if (humble || Chance(0.45f)) {
            const float cut0 = std::min(gx0 + 0.4f, x0 + w * 0.5f - 0.8f), cut1 = std::max(gx0 + 3.6f, x0 + w * 0.5f + 0.8f);
            const float m0 = std::min(gx0 + 3.6f, x0 + w * 0.5f + 0.8f), m1 = std::max(gx0 + 0.4f, x0 + w * 0.5f - 0.8f);
            for (const V2& r : {V2(0.1f, cut0), V2(m0, m1), V2(cut1, p.W - 0.1f)}) {
                if (r.y - r.x > 1.2f) Fence(p.At(r.x, 0.2f), p.At(r.y, 0.2f), fh, edge);
            }
        } else {
            for (int i = 0; i < 4; ++i) Plant(Chance(0.5f) ? TerrainAsset::Bush : TerrainAsset::Flower, p.At(x0 + (0.5f + static_cast<float>(i)) * w * 0.25f, front - 0.8f), rng.Range(0.45f, 0.7f), V3(0.42f, 0.48f, 0.28f));
        }
        Fence(p.At(0.05f, front + 1.0f), p.At(0.05f, p.H - 0.1f), 1.7f, humble ? kCtFence : kCtPicket, humble ? V3(1.0f) : V3(0.72f, 0.58f, 0.44f));
        Fence(p.At(0.1f, p.H - 0.1f), p.At(p.W, p.H - 0.1f), 1.7f, humble ? kCtFence : kCtPicket, humble ? V3(1.0f) : V3(0.72f, 0.58f, 0.44f));
        Tree(p.At(mirror ? p.W - 2.0f : 2.0f, p.H - rng.Range(3.0f, 5.0f)), 0.85f);
        if (!humble) Tree(p.At(x0 + w * 0.2f, front * 0.45f), 0.7f);
        const float back = front + d;
        if (!humble && p.H - back > 9.0f && Chance(0.35f)) { // Pool
            const Plot pool = p.Sub(x0 + 1.0f, back + 3.0f, x0 + w - 2.0f, back + 7.0f);
            Over(p.Sub(x0, back + 2.0f, x0 + w - 1.0f, back + 8.0f), kCtPaving, 0.25f);
            Over(pool, kCtWater, 0.2f, V3(1.2f, 1.5f, 1.6f), kCkWater, 0.06f);
        }
        if (humble && Chance(0.5f)) SmallThing(p.At(x0 + w * 0.5f + 2.5f, front - 1.2f), p.Yaw(), 6);
    }

    void Apartments(const Plot& p, int streets) {
        if (OwnBuilding(CityBuilding::Apartments, p, true)) return;
        static const V3 kA[8] = {{1.08f, 0.98f, 0.82f}, {0.92f, 0.96f, 1.02f}, {1.05f, 0.86f, 0.74f}, {0.88f, 0.98f, 0.88f}, {1.14f, 1.12f, 1.06f}, {0.98f, 0.82f, 0.78f}, {0.82f, 0.86f, 0.94f}, {1.12f, 1.04f, 0.80f}};
        Style s;
        s.tint = Pick(kA);
        const int type = rng.Int(4);
        s.wall = type == 0 ? kCtFVictorian : type == 1 ? kCtFBrick : kCtFApartment;
        s.plain = type == 0 ? kCtSiding : type == 1 ? kCtBrick : kCtPanel;
        if (type == 1) s.tint = V3(0.92f, 0.62f, 0.50f) * rng.Range(0.85f, 1.15f);
        s.cornice = type < 2;
        s.bay = type == 0 ? 2.8f : 3.6f;
        const float h = plan.Settings().buildingHeight;
        const int floors = std::max(2, static_cast<int>(std::round((type == 0 ? 3.0f : 3.0f + 4.0f * b.center + rng.Range(0.0f, 2.5f)) * h)));
        if (Chance(0.35f) && type != 0) {
            s.ground = kCtShop;
            s.sign = s.awning = true;
        }
        const float front = type == 0 ? 2.2f : s.ground >= 0 ? 0.0f : 1.6f;
        const Plot m = p.Sub(0.0f, front, p.W, p.H - 5.0f);
        const float z = Level(m), top = Mass(m, floors, s, streets);
        RoofThings(m, top, floors);
        if (s.ground < 0) Door(m, p.W * 0.5f, z, V3(0.9f));
        if (type == 0) { // Bay window and steps
            const Plot w = m.Sub(m.W * 0.62f, -1.1f, m.W * 0.94f, 0.0f);
            Style bs = s;
            bs.bay = 2.4f;
            Mass(w, floors, bs, 1, 0.5f);
            Detail();
            Set(kCtConcrete, V3(1.1f));
            for (int k = 0; k < 4; ++k) g.Box(V3(m.At(m.W * 0.5f, -0.3f - 0.3f * static_cast<float>(k)), z + 0.30f - 0.1f * static_cast<float>(k) - 0.5f), V3(0.9f, 0.16f, 0.5f), m.Yaw());
            Base();
        } else if (s.wall == kCtFApartment && Chance(0.6f)) { // Balconies
            Detail();
            const float first = s.ground >= 0 ? z + s.groundH : z;
            const int bays = std::max(1, static_cast<int>(std::round(m.W / s.bay)));
            for (int fl = s.ground >= 0 ? 0 : 1; fl < floors - (s.ground >= 0 ? 1 : 0); ++fl) {
                for (int k = 0; k < bays; k += 2) {
                    const float x = (static_cast<float>(k) + 0.5f) * m.W / static_cast<float>(bays), bz = first + static_cast<float>(fl) * s.floorH;
                    Set(kCtPlain, s.tint * 0.9f);
                    g.Box(V3(m.At(x, -0.5f), bz + 0.45f), V3(1.25f, 0.5f, 0.07f), m.Yaw(), 0.0f, true);
                    g.Box(V3(m.At(x, -0.97f), bz + 0.95f), V3(1.25f, 0.03f, 0.45f), m.Yaw());
                }
            }
            Base();
        }
        Tree(p.At(p.W * 0.5f, p.H - 2.0f), 0.8f);
    }

    void ShopBuilding(const Plot& p, int streets, bool old) {
        if (OwnBuilding(old ? CityBuilding::OldTown : CityBuilding::Shops, p, true)) return;
        static const V3 kB[6] = {{0.98f, 0.60f, 0.48f}, {0.86f, 0.54f, 0.44f}, {1.02f, 0.78f, 0.60f}, {0.80f, 0.66f, 0.60f}, {1.04f, 0.94f, 0.82f}, {0.74f, 0.50f, 0.44f}};
        static const V3 kS[6] = {{1.10f, 1.04f, 0.92f}, {1.02f, 0.90f, 0.76f}, {0.90f, 1.0f, 1.04f}, {1.12f, 0.94f, 0.88f}, {1.15f, 1.15f, 1.1f}, {1.1f, 1.05f, 0.78f}};
        Style s;
        s.tint = old ? Pick(kB) : Pick(kS);
        const int type = rng.Int(3);
        s.wall = old ? (type == 0 ? kCtFBrick : kCtFBrickOld) : (type == 0 ? kCtFStrip : type == 1 ? kCtFDeco : kCtFStucco);
        s.plain = old ? kCtBrick : kCtStucco;
        s.ground = Chance(0.3f) ? kCtShopWide : kCtShop;
        s.sign = true;
        s.awning = true;
        s.cornice = old || type == 1;
        s.signs = Chance(0.3f) ? CitySignGroup::Service : CitySignGroup::Shop;
        const float h = plan.Settings().buildingHeight;
        const int floors = std::max(1, static_cast<int>(std::round((old ? rng.Range(3.0f, 6.5f) : rng.Range(1.0f, 3.6f)) * h)));
        const Plot m = p.Sub(0.0f, 0.0f, p.W, p.H - rng.Range(3.0f, 8.0f));
        const float z = Level(m), top = Mass(m, floors, s, streets);
        RoofThings(m, top, floors);
        if (old && floors >= 3 && Chance(0.55f)) { // Fire escape
            Detail();
            const float x = m.W * 0.5f;
            for (int fl = 1; fl < floors; ++fl) {
                const float fz = z + s.groundH + static_cast<float>(fl - 1) * s.floorH + 0.3f;
                Set(kCtPlain, V3(0.15f));
                g.Box(V3(m.At(x, -0.55f), fz), V3(2.1f, 0.5f, 0.04f), m.Yaw(), 0.0f, true);
                g.Box(V3(m.At(x, -1.04f), fz + 0.9f), V3(2.1f, 0.02f, 0.03f), m.Yaw());
                g.Box(V3(m.At(x, -1.04f), fz + 0.45f), V3(2.1f, 0.02f, 0.02f), m.Yaw());
                for (float px : {-2.05f, 2.05f}) g.Box(V3(m.At(x + px, -1.0f), fz + 0.45f), V3(0.03f, 0.03f, 0.45f), m.Yaw());
                if (fl + 1 < floors) {
                    const float sgn = (fl & 1) ? 1.0f : -1.0f;
                    g.Tube(V3(m.At(x - 1.5f * sgn, -0.8f), fz), V3(m.At(x + 1.5f * sgn, -0.8f), fz + s.floorH), 0.12f, 0.12f, 4, false);
                }
            }
            Base();
        }
        if (Chance(0.3f) && floors >= 2) { // Hanging sign
            glm::vec4 uv;
            const int layer = CitySign(CitySignGroup::Food, rng.Next(), uv);
            const V2 a = m.At(0.3f, -0.2f), e = m.At(0.3f, -2.4f);
            Sign(a, e, z + s.groundH + 0.6f, z + s.groundH + 1.5f, layer, uv, 0.06f);
            Sign(e, a, z + s.groundH + 0.6f, z + s.groundH + 1.5f, layer, uv, 0.06f);
        }
    }

    void Tower(const Plot& p, int streets) {
        if (OwnBuilding(CityBuilding::Tower, p, false)) return;
        static const V3 kT[6] = {{1.0f, 0.98f, 0.94f}, {0.82f, 0.90f, 0.98f}, {1.06f, 0.92f, 0.78f}, {0.74f, 0.78f, 0.80f}, {0.90f, 1.0f, 0.98f}, {1.1f, 1.08f, 1.02f}};
        Style s;
        const int type = rng.Int(5);
        s.wall = type == 0 ? kCtFGlass : type == 1 ? kCtFGlassDark : type == 2 ? kCtFStrip : type == 3 ? kCtFDeco : kCtFOffice;
        s.plain = kCtPanel;
        s.tint = Pick(kT);
        s.floorH = 3.5f;
        s.bay = 3.2f;
        s.ground = Chance(0.65f) ? kCtLobby : kCtShopWide;
        s.groundH = 6.0f;
        s.unit = 6.0f;
        s.sign = s.ground != kCtLobby;
        const float h = plan.Settings().buildingHeight, core = Smooth(0.55f, 1.0f, b.center);
        const int floors = std::max(5, static_cast<int>(std::round((8.0f + 30.0f * core * rng.Range(0.45f, 1.15f)) * h)));
        const float in = rng.Range(0.0f, 4.0f);
        Plot m = p.Sub(in, in, p.W - in, p.H - in);
        if (floors > 12 && Chance(0.75f)) { // Podium and setbacks
            const int base = 2 + rng.Int(3);
            float z = Mass(m, base, s, streets, 0.9f);
            int left = floors - base;
            float k = 1.0f;
            while (left > 0) {
                const float cut = std::min(m.W, m.H) * rng.Range(0.08f, 0.15f);
                m = m.Sub(cut, cut, m.W - cut, m.H - cut);
                const int part = k > 2.5f || left < 8 ? left : static_cast<int>(static_cast<float>(left) * rng.Range(0.45f, 0.7f));
                z = Mass(m, part, s, 0, 1.0f, z);
                left -= part;
                k += 1.0f;
            }
            Crown(m, z, floors);
        } else {
            const float z = Mass(m, floors, s, streets, 1.2f);
            Crown(m, z, floors);
        }
        if (in > 2.0f) {
            for (float t = 4.0f; t < p.W - 3.0f; t += 9.0f) SmallThing(p.At(t, 1.0f), p.Yaw(), 5);
        }
    }

    void Crown(const Plot& m, float z, int floors) {
        RoofThings(m, z, floors);
        const V3 top(m.At(m.W * 0.5f, m.H * 0.5f), z);
        Base();
        Set(kCtPanel, V3(0.8f));
        g.Box(top + V3(0, 0, 2.2f), V3(m.W * 0.24f, m.H * 0.24f, 2.2f), m.Yaw(), 0.12f);
        if (floors > 16) {
            Set(kCtPlain, V3(0.6f));
            g.Tube(top + V3(0, 0, 4.4f), top + V3(0, 0, 4.4f + static_cast<float>(floors) * 0.45f), 0.28f, 0.06f, 5, false);
            const V3 tip = top + V3(0, 0, 4.6f + static_cast<float>(floors) * 0.45f);
            Neon(tip, tip + V3(0, 0, 0.4f), V3(1.0f, 0.12f, 0.08f), 0.22f);
            c.lamps.push_back({tip, V3(1.0f, 0.15f, 0.1f), 0.0f, 0.0f});
            c.hi.z = std::max(c.hi.z, tip.z + 2.0f);
        }
        if (Chance(0.45f)) {
            glm::vec4 uv;
            const int layer = CitySign(CitySignGroup::Office, rng.Next(), uv);
            const V2 a = m.At(m.W * 0.5f - 5.0f, 0.0f), e = m.At(m.W * 0.5f + 5.0f, 0.0f);
            if (m.W > 12.0f) Sign(a, e, z - 3.2f, z - 0.7f, layer, uv, 0.25f);
        }
    }

    void Hotel(const Plot& p, int streets) {
        if (OwnBuilding(CityBuilding::Hotel, p, false)) return;
        static const V3 kN[6] = {{1.0f, 0.22f, 0.62f}, {0.20f, 0.85f, 1.0f}, {1.0f, 0.72f, 0.14f}, {0.55f, 0.25f, 1.0f}, {0.20f, 1.0f, 0.50f}, {1.0f, 0.25f, 0.15f}};
        static const V3 kW[5] = {{1.16f, 1.0f, 0.94f}, {0.92f, 1.08f, 1.10f}, {1.15f, 1.10f, 0.90f}, {1.1f, 0.9f, 0.96f}, {1.15f, 1.15f, 1.15f}};
        Style s;
        const bool casino = Chance(0.5f);
        s.wall = Chance(0.6f) ? kCtFDeco : kCtFApartment;
        s.tint = Pick(kW);
        s.ground = casino ? kCtLobby : kCtShopWide;
        s.groundH = 5.5f;
        s.unit = 6.0f;
        s.glow = 0.25f;
        const int floors = std::max(2, static_cast<int>(std::round(rng.Range(3.0f, 6.0f + 12.0f * b.center) * plan.Settings().buildingHeight)));
        const float front = casino ? 7.0f : 3.0f;
        const Plot m = p.Sub(1.0f, front, p.W - 1.0f, p.H - 3.0f);
        const float z = Level(m), top = Mass(m, floors, s, streets);
        RoofThings(m, top, 2);
        const V3 col = Pick(kN), col2 = Pick(kN);
        for (float x : {0.0f, m.W}) Neon(V3(m.At(x, -0.12f), z + s.groundH), V3(m.At(x, -0.12f), top + 0.9f), col, 0.09f);
        Neon(V3(m.At(0, -0.12f), top + 0.9f), V3(m.At(m.W, -0.12f), top + 0.9f), col, 0.09f);
        for (int fl = 2; fl < floors; fl += 3) Neon(V3(m.At(0, -0.08f), z + s.groundH + static_cast<float>(fl) * s.floorH), V3(m.At(m.W, -0.08f), z + s.groundH + static_cast<float>(fl) * s.floorH), col2, 0.06f);
        // Canopy over the entrance
        const V3 cm(m.At(m.W * 0.5f, -front * 0.45f), z + 4.4f);
        Set(kCtPlain, s.tint);
        g.Box(cm, V3(m.W * 0.3f, front * 0.45f, 0.22f), m.Yaw(), 0.0f, true);
        Neon(V3(m.At(m.W * 0.2f, -front * 0.91f), z + 4.4f), V3(m.At(m.W * 0.8f, -front * 0.91f), z + 4.4f), col2, 0.12f);
        Set(kCtPlain, V3(0.9f, 0.8f, 0.5f));
        for (float x : {0.22f, 0.78f}) g.Box(V3(m.At(m.W * x, -front * 0.8f), z + 2.1f), V3(0.2f, 0.2f, 2.1f), m.Yaw());
        glm::vec4 uv;
        const int layer = CitySign(casino ? CitySignGroup::Casino : CitySignGroup::Hotel, rng.Next(), uv);
        Sign(m.At(m.W * 0.22f, -front * 0.92f), m.At(m.W * 0.78f, -front * 0.92f), z + 4.7f, z + 6.6f, layer, uv, 0.2f);
        if (floors > 3 && m.W > 12.0f) Sign(m.At(m.W * 0.5f - 5.0f, 0.0f), m.At(m.W * 0.5f + 5.0f, 0.0f), top - 3.0f, top - 0.5f, layer, uv, 0.2f);
        c.lamps.push_back({cm - V3(0, 0, 0.4f), glm::mix(col2, V3(1.0f), 0.3f), 8.0f, z});
        c.lamps.push_back({V3(m.At(0, -0.3f), top), col, 0.0f, 0.0f});
        c.lamps.push_back({V3(m.At(m.W, -0.3f), top), col, 0.0f, 0.0f});
        Over(p.Sub(0, 0, p.W, front), kCtPaving, 0.2f, V3(1.05f, 0.95f, 0.95f));
        for (float x : {1.5f, p.W - 1.5f}) Tree(p.At(x, 1.8f));
    }

    void Warehouse(const Plot& p, int streets) {
        if (OwnBuilding(CityBuilding::Warehouse, p, false)) return;
        static const V3 kW[6] = {{0.80f, 0.86f, 0.88f}, {0.96f, 0.90f, 0.78f}, {0.70f, 0.80f, 0.74f}, {1.0f, 0.72f, 0.58f}, {0.76f, 0.80f, 0.92f}, {0.95f, 0.95f, 0.92f}};
        Style s;
        s.tint = Pick(kW);
        s.wall = Chance(0.7f) ? kCtFFactory : kCtFBrick;
        s.plain = s.wall == kCtFFactory ? kCtMetal : kCtBrick;
        s.ground = kCtDock;
        s.groundH = 4.6f;
        s.unit = 6.5f;
        s.floorH = 4.0f;
        s.bay = 5.0f;
        const int floors = 2 + rng.Int(2);
        const Plot m = p.Sub(1.5f, 7.0f, p.W - 1.5f, p.H - 2.0f);
        const float z = Level(m), top = Mass(m, floors, s, streets & 1, 0.4f);
        const int teeth = std::max(1, static_cast<int>(m.W / 8.0f));
        if (Chance(0.5f)) { // Sawtooth roof
            for (int k = 0; k < teeth; ++k) {
                const float a = m.W * static_cast<float>(k) / static_cast<float>(teeth), e = m.W * static_cast<float>(k + 1) / static_cast<float>(teeth);
                const V3 p0(m.At(a, 0), top), p1(m.At(e, 0), top), p2(m.At(e, m.H), top), p3(m.At(a, m.H), top), up(0, 0, 2.4f);
                Set(kCtMetal, V3(0.8f));
                g.Quad(p0, p1 + up, p2 + up, p3, {0, 0}, {1, 0}, {1, 2}, {0, 2});
                Set(kCtFFactory, V3(0.9f));
                g.Quad(p1, p2, p2 + up, p1 + up, {0, 0.5f}, {2, 0.5f}, {2, 0}, {0, 0});
                Set(s.plain, s.tint);
                g.Quad(p0, p1, p1 + up, p0, {0, 1}, {1, 1}, {1, 0}, {0, 1});
                g.Quad(p2, p3, p2 + up, p2 + up, {0, 1}, {1, 1}, {0, 0}, {0, 0});
            }
        }
        if (Chance(0.45f)) { // Chimney
            const V3 f(m.At(m.W * 0.8f, m.H * 0.75f), top);
            Set(kCtBrick, V3(0.95f, 0.60f, 0.48f));
            g.Tube(f, f + V3(0, 0, 14.0f), 1.3f, 0.9f, 10, false);
            c.hi.z = std::max(c.hi.z, f.z + 15.0f);
        }
        glm::vec4 uv;
        const int layer = CitySign(CitySignGroup::Factory, rng.Next(), uv);
        Sign(m.At(m.W * 0.5f - 4.0f, 0.0f), m.At(m.W * 0.5f + 4.0f, 0.0f), z + s.groundH + 0.4f, z + s.groundH + 2.4f, layer, uv);
        static const V3 kC[5] = {{0.70f, 0.22f, 0.14f}, {0.16f, 0.36f, 0.60f}, {0.22f, 0.46f, 0.30f}, {0.82f, 0.58f, 0.16f}, {0.62f, 0.64f, 0.64f}};
        for (float x = 4.0f; x < p.W - 8.0f; x += 8.5f) { // Containers
            if (Chance(0.5f)) continue;
            const int n = 1 + rng.Int(2);
            for (int k = 0; k < n; ++k) {
                Base();
                Set(kCtMetal, Pick(kC) * 1.2f);
                g.Box(G(p.At(x + 3.0f, 2.4f), 1.3f + 2.6f * static_cast<float>(k)), V3(3.0f, 1.2f, 1.3f), p.Yaw(), 0.2f);
            }
        }
        Fence(p.At(0.1f, 0.3f), p.At(p.W * 0.5f - 4.0f, 0.3f), 2.4f, kCtFence);
        c.lamps.push_back({V3(m.At(m.W * 0.5f, -0.4f), z + 5.0f), V3(1.0f, 0.88f, 0.66f), 8.0f, z});
    }

    // --------------------------------------------------------------------------------------------- Whole-block designs

    void Lawn(const Plot& p) { Floor(p, kCtLawn, 0.16f, V3(1.0f), kCkGrass); }

    void Fountain(const V2& m, float r) {
        if (OwnProp(CityProp::Fountain, m, 0.0f, r / 4.5f)) return;
        const V3 f = G(m);
        Base();
        Set(kCtConcrete, V3(1.2f));
        g.Tube(f, f + V3(0, 0, 0.6f), r, r, 14, false);
        g.Tube(f + V3(0, 0, 0.6f), f + V3(0, 0, 0.3f), r - 0.35f, r - 0.35f, 14, false);
        g.Tube(f, f + V3(0, 0, 1.7f), r * 0.16f, r * 0.10f, 8, false);
        g.Tube(f + V3(0, 0, 1.6f), f + V3(0, 0, 1.95f), r * 0.14f, r * 0.42f, 10, false);
        Set(kCtWater, V3(1.3f), kCkWater);
        g.Tube(f + V3(0, 0, 0.30f), f + V3(0, 0, 0.45f), r, r - 0.2f, 14, true);
        g.Tube(f + V3(0, 0, 1.8f), f + V3(0, 0, 1.9f), r * 0.36f, r * 0.36f, 10, true);
        SolidBox(f + V3(0, 0, 0.3f), V3(r * 0.72f, r * 0.72f, 0.3f), 0.0f);
    }

    void PlazaBlock(const Plot& p, bool start) {
        Floor(p, kCtPaving, 0.12f, V3(1.05f, 1.02f, 0.98f));
        const float cx = p.W * 0.5f, cy = p.H * 0.5f;
        for (int k = 0; k < 4; ++k) {
            const float sx = (k & 1) ? 1.0f : -1.0f, sy = (k & 2) ? 1.0f : -1.0f;
            const float x0 = cx + sx * (start ? 17.0f : 12.0f), x1 = cx + sx * (cx - 5.0f), y0 = cy + sy * (start ? 17.0f : 12.0f), y1 = cy + sy * (cy - 5.0f);
            const Plot bed = p.Sub(std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1));
            Over(bed, kCtLawn, 0.16f, V3(1.0f), kCkGrass, 0.06f);
            for (int i = 0; i < 4; ++i) Tree(bed.At(bed.W * ((i & 1) ? 0.78f : 0.22f), bed.H * ((i & 2) ? 0.78f : 0.22f)), 0.8f);
            for (int i = 0; i < 4; ++i) {
                const V2 a = bed.q[i], e = bed.q[(i + 1) & 3];
                if (i % 2 == 0) Hedge(glm::mix(a, e, 0.1f), glm::mix(a, e, 0.9f), 0.6f);
            }
            Bench(p.At(cx + sx * (start ? 20.0f : 15.0f), cy + sy * (start ? 14.8f : 9.8f)), p.Yaw() + (sy < 0 ? 3.1416f : 0.0f));
            Lamp(p.At(cx + sx * (start ? 15.2f : 10.5f), cy + sy * (start ? 15.2f : 10.5f)), p.Right() * -sx, false);
        }
        if (!start) {
            Fountain(p.At(cx, cy), 4.5f);
            return;
        }
        // The centre stays clear for the objects of the scene
        Fountain(p.At(cx, cy + std::min(29.0f, cy - 6.0f)), 3.2f);
    }

    void ParkBlock(const Plot& p) {
        Lawn(p);
        const V3 sand(1.35f, 1.28f, 1.12f);
        Over(p.Sub(p.W * 0.5f - 1.6f, 0, p.W * 0.5f + 1.6f, p.H), kCtDirt, 0.2f, sand);
        Over(p.Sub(0, p.H * 0.5f - 1.6f, p.W, p.H * 0.5f + 1.6f), kCtDirt, 0.2f, sand, kCkRoad, 0.045f);
        // Pond
        const V2 m = p.At(p.W * 0.27f, p.H * 0.73f);
        Detail();
        for (int ring = 0; ring < 2; ++ring) {
            Set(ring ? kCtWater : kCtDirt, ring ? V3(1.0f) : sand * 0.8f, ring ? kCkWater : kCkRoad);
            const float r = ring ? 9.0f : 9.8f, up = ring ? 0.08f : 0.05f;
            for (int k = 0; k < 16; k += 2) {
                auto q = [&](int i) {
                    const float a = 0.3927f * static_cast<float>(i);
                    return m + V2(std::cos(a), std::sin(a) * 0.8f) * r * (1.0f + 0.13f * std::sin(a * 3.0f));
                };
                g.Quad(G(m, up), G(q(k), up), G(q(k + 1), up), G(q(k + 2), up), m * 0.15f, q(k) * 0.15f, q(k + 1) * 0.15f, q(k + 2) * 0.15f);
            }
        }
        Base();
        for (int i = 0; i < 26; ++i) {
            const float x = rng.Range(3.0f, p.W - 3.0f), y = rng.Range(3.0f, p.H - 3.0f);
            if (std::abs(x - p.W * 0.5f) < 3.5f || std::abs(y - p.H * 0.5f) < 3.5f || glm::distance(p.At(x, y), m) < 12.5f || (x > p.W * 0.55f && y < p.H * 0.45f && i > 8)) continue;
            Tree(p.At(x, y), 1.0f);
        }
        for (int i = 0; i < 22; ++i) {
            const V2 q = p.At(rng.Range(2.0f, p.W - 2.0f), rng.Range(2.0f, p.H * 0.45f));
            Plant(Chance(0.4f) ? TerrainAsset::Bush : TerrainAsset::Flower, q, rng.Range(0.6f, 1.0f), V3(0.44f, 0.50f, 0.30f));
        }
        for (float t : {0.2f, 0.4f, 0.6f, 0.8f}) {
            Bench(p.At(p.W * 0.5f + 2.3f, p.H * t), p.Yaw() - 1.5708f);
            Lamp(p.At(p.W * t, p.H * 0.5f - 2.3f), p.In(), false);
        }
        // Playground
        const V3 f = G(p.At(p.W * 0.76f, p.H * 0.25f));
        const float yaw = p.Yaw();
        const V2 d = p.Right(), n = p.In();
        Over(p.Sub(p.W * 0.76f - 8.0f, p.H * 0.25f - 6.0f, p.W * 0.76f + 8.0f, p.H * 0.25f + 6.0f), kCtDirt, 0.2f, V3(1.6f, 1.4f, 1.05f), kCkRoad, 0.05f);
        Detail();
        Set(kCtPlain, V3(0.85f, 0.18f, 0.12f));
        for (float s : {-2.2f, 2.2f}) {
            g.Tube(f + V3(d * s - n * 1.0f, 0.0f), f + V3(d * s, 2.6f), 0.06f, 0.06f, 5, false);
            g.Tube(f + V3(d * s + n * 1.0f, 0.0f), f + V3(d * s, 2.6f), 0.06f, 0.06f, 5, false);
        }
        g.Tube(f + V3(d * -2.2f, 2.6f), f + V3(d * 2.2f, 2.6f), 0.06f, 0.06f, 5, false);
        Set(kCtPlain, V3(0.2f, 0.2f, 0.22f));
        for (float s : {-1.0f, 1.0f}) {
            for (float k : {-0.25f, 0.25f}) g.Tube(f + V3(d * (s + k), 2.6f), f + V3(d * (s + k), 0.55f), 0.015f, 0.015f, 3, false);
            g.Box(f + V3(d * s, 0.55f), V3(0.28f, 0.12f, 0.025f), yaw, 0.0f, true);
        }
        Set(kCtPlain, V3(0.95f, 0.72f, 0.12f)); // Slide
        const V3 t = f + V3(d * 5.0f, 0.0f);
        const V3 a = t + V3(n * -1.8f, 1.9f), e = t + V3(n * 2.0f, 0.25f), w(d * 0.35f, 0.0f);
        g.Quad(a + w, e + w, e - w, a - w);
        g.Quad(a - w, e - w, e + w, a + w);
        Set(kCtPlain, V3(0.2f, 0.45f, 0.75f));
        g.Box(t + V3(n * -2.2f, 0.95f), V3(0.35f, 0.4f, 0.95f), yaw);
        Base();
    }

    void ParkingBlock(const Plot& p) {
        Floor(p, kCtAsphalt, 0.12f);
        for (float y = 3.0f; y + 5.4f < p.H; y += 11.5f) {
            for (float x = 4.0f; x + 2.7f < p.W - 4.0f; x += 2.7f) {
                Detail();
                Floor(p.Sub(x, y, x + 2.7f, y + 5.2f), kCtParking, 1.0f, V3(1.0f), kCkRoad, 0.03f, true);
                Base();
                if (Chance(0.6f * plan.Settings().parkedCars)) Park(p.At(x + 1.35f, y + 2.6f), Chance(0.8f) ? p.In() : -p.In(), kCityCurb + 0.03f);
            }
        }
        for (float t : {0.2f, 0.5f, 0.8f}) Lamp(p.At(p.W * t, p.H * 0.52f), p.In(), true);
        for (int k = 0; k < 4; ++k) Hedge(glm::mix(p.q[k], p.q[(k + 1) & 3], 0.18f), glm::mix(p.q[k], p.q[(k + 1) & 3], 0.82f), 0.7f);
        glm::vec4 uv;
        const int layer = CityCivicSign(CityCivic::Parking, uv);
        Sign(p.At(1.0f, 1.0f), p.At(5.0f, 1.0f), Z(p.q[0]) + 2.6f, Z(p.q[0]) + 3.6f, layer, uv);
        Detail();
        Set(kCtPlain, V3(0.3f));
        g.Box(G(p.At(3.0f, 1.1f), 1.3f), V3(0.07f, 0.07f, 1.3f), p.Yaw());
        Base();
    }

    void CourtsBlock(const Plot& p) {
        Lawn(p);
        const float w = std::min(28.0f, p.W * 0.42f), h = std::min(34.0f, p.H * 0.45f);
        for (int k = 0; k < 4; ++k) {
            const float x = p.W * ((k & 1) ? 0.74f : 0.26f) - w * 0.5f, y = p.H * ((k & 2) ? 0.74f : 0.26f) - h * 0.5f;
            const Plot q = p.Sub(x, y, x + w, y + h);
            Base();
            Floor(q, kCtCourt, 1.0f, k & 1 ? V3(1.7f, 1.0f, 0.8f) : V3(1.2f), kCkRoad, 0.06f, true);
            for (int e = 0; e < 4; ++e) Fence(glm::mix(q.q[e], q.q[(e + 1) & 3], e == 0 ? 0.0f : 0.02f), glm::mix(q.q[e], q.q[(e + 1) & 3], e == 0 ? 0.42f : 0.98f), 3.2f, kCtFence);
            for (float s : {0.03f, 0.97f}) { // Baskets
                const V2 f = q.At(w * 0.5f, h * s);
                const V2 in = q.In() * (s < 0.5f ? 1.0f : -1.0f);
                Detail();
                Set(kCtPlain, V3(0.35f));
                g.Tube(G(f), G(f, 3.3f), 0.07f, 0.06f, 5, false);
                Set(kCtPlain, V3(0.95f));
                g.Box(G(f + in * 0.7f, 3.3f), V3(0.9f, 0.04f, 0.55f), q.Yaw(), 0.0f, true);
                Set(kCtPlain, V3(0.95f, 0.36f, 0.10f));
                g.Tube(G(f + in * 1.0f, 3.0f), G(f + in * 1.0f, 3.05f), 0.24f, 0.24f, 8, false);
                Base();
            }
        }
        for (float t : {0.08f, 0.5f, 0.92f}) {
            Lamp(p.At(p.W * 0.5f, p.H * t), p.Right(), true);
            Tree(p.At(p.W * 0.03f + 1.0f, p.H * t), 0.9f);
            Tree(p.At(p.W * 0.97f - 1.0f, p.H * t), 0.9f);
        }
    }

    void GasBlock(const Plot& p) {
        Floor(p, kCtConcrete, 0.12f);
        if (OwnBuilding(CityBuilding::GasStation, p, false)) return;
        const V2 m = p.At(p.W * 0.5f, p.H * 0.34f);
        const float z = Z(m), yaw = p.Yaw();
        Set(kCtPlain, V3(0.92f));
        g.Box(V3(m, z + 5.3f), V3(11.0f, 6.5f, 0.2f), yaw, 0.0f, true);
        Set(kCtPlain, V3(0.58f, 0.12f, 0.10f));
        g.Box(V3(m, z + 5.35f), V3(11.1f, 6.6f, 0.32f), yaw);
        for (int k = 0; k < 4; ++k) {
            const V2 q = m + p.Right() * ((k & 1) ? 6.0f : -6.0f) + p.In() * ((k & 2) ? 2.6f : -2.6f);
            Base();
            Set(kCtPlain, V3(0.8f));
            g.Box(V3(q, z + 2.55f), V3(0.16f, 0.16f, 2.55f), yaw);
            Detail();
            Set(kCtConcrete, V3(1.2f));
            g.Box(G(q, 0.08f), V3(2.4f, 0.6f, 0.1f), yaw);
            for (float s : {-1.2f, 1.2f}) {
                Set(kCtPlain, V3(0.58f, 0.12f, 0.10f));
                g.Box(G(q + p.Right() * s, 0.9f), V3(0.35f, 0.25f, 0.75f), yaw);
                Set(kCtPlain, V3(0.85f, 0.95f, 0.9f), kCkNeon);
                g.Box(G(q + p.Right() * s, 1.35f), V3(0.24f, 0.262f, 0.16f), yaw);
                SolidBox(G(q + p.Right() * s, 0.9f), V3(0.35f, 0.25f, 0.8f), yaw);
            }
            c.lamps.push_back({V3(q, z + 5.0f), V3(1.0f, 0.98f, 0.92f), 7.0f, z});
        }
        Base();
        glm::vec4 uv;
        const int layer = CityCivicSign(CityCivic::Gas, uv);
        const V2 f = p.At(p.W * 0.5f - 4.0f, p.H * 0.34f - 6.7f), e = p.At(p.W * 0.5f + 4.0f, p.H * 0.34f - 6.7f);
        Sign(f, e, z + 5.0f, z + 6.6f, layer, uv);
        Style s;
        s.wall = kCtFStrip;
        s.tint = V3(1.1f);
        s.ground = kCtShopWide;
        s.sign = true;
        s.signs = CitySignGroup::Food;
        const Plot shop = p.Sub(p.W * 0.5f - 12.0f, p.H * 0.68f, p.W * 0.5f + 12.0f, p.H * 0.88f);
        RoofThings(shop, Mass(shop, 1, s, 1), 1);
        for (int k = 0; k < 4; ++k) Tree(p.At(p.W * ((k & 1) ? 0.95f : 0.05f), p.H * ((k & 2) ? 0.95f : 0.05f)), 0.8f);
        for (int k = 0; k < 3; ++k) {
            if (Chance(0.6f)) Park(p.At(p.W * 0.16f + 4.0f * static_cast<float>(k), p.H * 0.62f), p.In(), kCityCurb);
        }
    }

    void CivicBlock(const Plot& p) {
        Style s;
        CityCivic what = CityCivic::School;
        int floors = 2;
        s.ground = kCtLobby;
        switch (b.use) {
        case CityUse::Hospital: what = CityCivic::Hospital; s.wall = kCtFOffice; s.tint = V3(1.18f); floors = 5; break;
        case CityUse::Police: what = CityCivic::Police; s.wall = kCtFStrip; s.tint = V3(0.86f, 0.94f, 1.06f); floors = 3; break;
        case CityUse::FireStation: what = CityCivic::Fire; s.wall = kCtFBrick; s.plain = kCtBrick; s.tint = V3(0.98f, 0.52f, 0.42f); s.ground = kCtGarage; s.groundH = 5.0f; s.unit = 5.5f; break;
        case CityUse::Market: what = CityCivic::Market; s.wall = kCtFStucco; s.tint = V3(1.1f, 1.0f, 0.8f); s.ground = kCtShopWide; s.sign = s.awning = true; floors = 1; break;
        default: s.wall = kCtFBrick; s.plain = kCtBrick; s.tint = V3(1.05f, 0.78f, 0.60f); floors = 3; break;
        }
        Lawn(p);
        const CityBuilding own = b.use == CityUse::Hospital ? CityBuilding::Hospital : b.use == CityUse::Police ? CityBuilding::Police : b.use == CityUse::FireStation ? CityBuilding::FireStation
                                 : b.use == CityUse::Market ? CityBuilding::Market : CityBuilding::School;
        if (OwnBuilding(own, p, false)) return;
        s.cornice = true;
        const bool yard = b.use == CityUse::School;
        const Plot m = p.Sub(p.W * 0.12f, p.H * 0.22f, p.W * 0.88f, p.H * (yard ? 0.52f : 0.72f));
        const float z = Level(m), top = Mass(m, floors, s, 1);
        RoofThings(m, top, floors);
        if (floors > 2) {
            const Plot w = m.Sub(m.W * 0.36f, -5.0f, m.W * 0.64f, 2.0f);
            Mass(w, std::max(1, floors - 2), s, 1);
        }
        glm::vec4 uv;
        const int layer = CityCivicSign(what, uv);
        const float sz = floors > 1 ? top - 2.4f : top + 0.9f;
        Sign(m.At(m.W * 0.5f - 6.0f, 0.0f), m.At(m.W * 0.5f + 6.0f, 0.0f), sz, sz + 2.6f, layer, uv, 0.25f);
        Over(p.Sub(p.W * 0.5f - 5.0f, 0, p.W * 0.5f + 5.0f, p.H * 0.22f), kCtPaving, 0.14f);
        Over(p.Sub(2.0f, p.H * 0.78f, p.W - 2.0f, p.H - 2.0f), kCtAsphalt, 0.12f);
        for (float x = 5.0f; x < p.W - 4.0f; x += 3.4f) {
            if (Chance(0.5f * plan.Settings().parkedCars)) Park(p.At(x, p.H * 0.78f + 5.0f), -p.In(), kCityCurb + 0.04f);
        }
        if (yard) {
            Detail();
            Floor(p.Sub(p.W * 0.2f, p.H * 0.56f, p.W * 0.8f, p.H * 0.76f), kCtCourt, 1.0f, V3(1.5f, 1.1f, 0.9f), kCkRoad, 0.05f, true);
            Base();
        }
        if (b.use == CityUse::Hospital) { // Red cross
            Detail();
            Set(kCtPlain, V3(1.0f, 0.12f, 0.10f), kCkNeon);
            const V3 q(m.At(m.W * 0.18f, -0.2f), top - 3.0f);
            g.Box(q, V3(1.5f, 0.15f, 0.45f), m.Yaw(), 0.0f, true);
            g.Box(q, V3(0.45f, 0.16f, 1.5f), m.Yaw(), 0.0f, true);
            Base();
        }
        Detail(); // Flag
        const V3 f = G(p.At(p.W * 0.5f + 7.0f, p.H * 0.12f));
        Set(kCtPlain, V3(0.7f));
        g.Tube(f, f + V3(0, 0, 9.0f), 0.07f, 0.04f, 5, false);
        Set(kCtAwning, V3(0.4f, 0.6f, 1.0f));
        const V3 w0 = f + V3(0, 0, 7.4f), w1 = w0 + V3(p.Right() * 2.4f, 0.0f), up(0, 0, 1.5f);
        g.Quad(w0, w1, w1 + up, w0 + up, {0, 1}, {0, 0}, {1, 0}, {1, 1});
        g.Quad(w1, w0, w0 + up, w1 + up, {0, 0}, {0, 1}, {1, 1}, {1, 0});
        Base();
        for (int k = 0; k < 6; ++k) Tree(p.At(p.W * (0.08f + 0.168f * static_cast<float>(k)), p.H * 0.07f), 0.8f);
        c.lamps.push_back({V3(m.At(m.W * 0.5f, -1.0f), z + 4.0f), V3(1.0f, 0.95f, 0.85f), 8.0f, z});
    }

    void ChurchBlock(const Plot& p) {
        Lawn(p);
        if (OwnBuilding(CityBuilding::Church, p, false)) return;
        Style s;
        s.wall = kCtFBrickOld;
        s.plain = kCtBrick;
        s.tint = V3(1.15f, 1.05f, 0.90f);
        s.floorH = 4.5f;
        s.bay = 4.0f;
        const float w = 14.0f, x = p.W * 0.5f - w * 0.5f, y = p.H * 0.3f;
        const Plot nave = p.Sub(x, y, x + w, std::min(y + 32.0f, p.H - 6.0f));
        const float top = Mass(nave, 2, s, 0, 0.0f), z = Level(nave);
        // The ridge runs away from the street
        const Plot turned(nave.q[1], nave.q[2], nave.q[3], nave.q[0]);
        RoofSloped(turned, top, 7.0f, 0.0f, kCtShingle, V3(0.62f, 0.50f, 0.46f), s);
        const Plot tower = p.Sub(p.W * 0.5f - 3.0f, y - 4.5f, p.W * 0.5f + 3.0f, y + 1.5f);
        const float tt = Mass(tower, 4, s, 0, 0.0f);
        const V3 tip(tower.At(3.0f, 3.0f), tt + 9.0f);
        Set(kCtShingle, V3(0.50f, 0.52f, 0.56f));
        for (int k = 0; k < 4; ++k) g.Quad(V3(tower.q[k], tt), V3(tower.q[(k + 1) & 3], tt), tip, tip, {0, 2}, {1.5f, 2}, {0.75f, 0}, {0.75f, 0});
        Set(kCtPlain, V3(0.95f, 0.85f, 0.5f));
        g.Box(tip + V3(0, 0, 0.9f), V3(0.07f, 0.07f, 0.9f), p.Yaw());
        g.Box(tip + V3(0, 0, 1.15f), V3(0.45f, 0.07f, 0.07f), p.Yaw());
        c.hi.z = std::max(c.hi.z, tip.z + 2.0f);
        Door(tower, 3.0f, Level(tower), V3(0.8f));
        glm::vec4 uv;
        const int layer = CityCivicSign(CityCivic::Church, uv);
        Sign(p.At(p.W * 0.5f + 6.0f, 3.0f), p.At(p.W * 0.5f + 9.5f, 3.0f), Z(p.At(p.W * 0.5f + 7.0f, 3.0f)) + 0.7f, Z(p.At(p.W * 0.5f + 7.0f, 3.0f)) + 1.6f, layer, uv);
        Over(p.Sub(p.W * 0.5f - 2.0f, 0, p.W * 0.5f + 2.0f, y - 4.5f), kCtPaving, 0.16f);
        for (int k = 0; k < 18; ++k) { // Graveyard
            const V2 q = p.At(p.W * 0.1f + static_cast<float>(k % 3) * 3.0f, p.H * 0.45f + static_cast<float>(k / 3) * 3.2f);
            Detail();
            Set(kCtConcrete, V3(rng.Range(0.8f, 1.1f)));
            g.Box(G(q, 0.4f), V3(0.35f, 0.09f, rng.Range(0.35f, 0.55f)), p.Yaw() + rng.Range(-0.1f, 0.1f));
            Base();
        }
        for (int k = 0; k < 8; ++k) Tree(p.At(p.W * ((k & 1) ? 0.93f : 0.07f), p.H * (0.1f + 0.26f * static_cast<float>(k / 2))), 0.95f);
        c.lamps.push_back({V3(tower.At(3.0f, -0.8f), z + 4.0f), V3(1.0f, 0.85f, 0.6f), 6.0f, z});
    }

    void ConstructionBlock(const Plot& p) {
        Floor(p, kCtDirt, 0.14f, V3(1.15f));
        const Plot m = p.Sub(p.W * 0.2f, p.H * 0.2f, p.W * 0.6f, p.H * 0.65f);
        const float z = Level(m);
        const int floors = 4 + rng.Int(5);
        for (int fl = 0; fl <= floors; ++fl) {
            const float fz = z + 3.6f * static_cast<float>(fl);
            Set(kCtConcrete, V3(1.0f));
            const V2 c0 = m.At(m.W * 0.5f, m.H * 0.5f);
            g.Box(V3(c0, fz), V3(m.W * 0.5f, m.H * 0.5f, 0.16f), m.Yaw(), 0.15f, true);
            for (int k = 0; fl < floors && k < 12; ++k) {
                g.Box(V3(m.At(m.W * (0.04f + 0.3066f * static_cast<float>(k % 4)), m.H * (0.04f + 0.46f * static_cast<float>(k / 4))), fz + 1.8f), V3(0.28f, 0.28f, 1.7f), m.Yaw(), 0.3f);
            }
        }
        const V3 f = G(p.At(p.W * 0.76f, p.H * 0.45f)); // Crane
        const float h = 3.6f * static_cast<float>(floors) + 14.0f;
        Set(kCtPlain, V3(0.95f, 0.68f, 0.10f));
        const V3 t = f + V3(0, 0, h);
        const V2 d = -p.Right(), n = Left(d);
        auto beam = [&](const V3& from, const V3& to, float r) { g.Tube(from, to, r, r, 4, false); };
        auto lattice = [&](const V3& from, const V3& to, const V3& u, const V3& v, float step) { // Four bars and their diagonals
            for (int k = 0; k < 4; ++k) {
                const V3 o = ((k & 1) ? u : -u) + ((k & 2) ? v : -v);
                beam(from + o, to + o, 0.11f);
            }
            const int parts = std::max(1, static_cast<int>(glm::distance(from, to) / step));
            for (int i = 0; i < parts; ++i) {
                const V3 s0 = glm::mix(from, to, static_cast<float>(i) / static_cast<float>(parts)), s1 = glm::mix(from, to, static_cast<float>(i + 1) / static_cast<float>(parts));
                const float side = (i & 1) ? 1.0f : -1.0f;
                for (float w : {-1.0f, 1.0f}) {
                    beam(s0 + u * side + v * w, s1 - u * side + v * w, 0.07f);
                    beam(s0 + v * side + u * w, s1 - v * side + u * w, 0.07f);
                }
            }
        };
        lattice(f, t, V3(d * 0.75f, 0), V3(n * 0.75f, 0), 2.6f);
        lattice(t + V3(d * -8.0f, 1.8f), t + V3(d * 32.0f, 1.8f), V3(n * 0.6f, 0), V3(0, 0, 0.6f), 2.6f);
        beam(t + V3(0, 0, 2.4f), t + V3(0, 0, 7.0f), 0.2f);
        beam(t + V3(0, 0, 7.0f), t + V3(d * 22.0f, 2.4f), 0.06f);
        beam(t + V3(0, 0, 7.0f), t + V3(d * -7.5f, 2.4f), 0.06f);
        g.Box(t + V3(0, 0, 0.2f), V3(1.1f, 1.1f, 1.0f), p.Yaw(), 0.0f, true);
        g.Tube(t + V3(d * 20.0f, 0.0f), t + V3(d * 20.0f, -10.0f), 0.04f, 0.04f, 3, false);
        Set(kCtConcrete, V3(0.8f));
        g.Box(t - V3(d * 7.0f, 0.6f), V3(1.4f, 0.8f, 0.9f), p.Yaw(), 0.2f, true);
        c.hi.z = std::max(c.hi.z, t.z + 8.0f);
        SolidBox(f + V3(0, 0, 5.0f), V3(0.8f, 0.8f, 5.0f), p.Yaw());
        for (int k = 0; k < 4; ++k) {
            const V2 a = p.q[k], e = p.q[(k + 1) & 3];
            Fence(a, glm::mix(a, e, k == 0 ? 0.6f : 1.0f), 2.2f, kCtFence);
        }
        for (int k = 0; k < 5; ++k) {
            const V3 q = G(p.At(p.W * rng.Range(0.66f, 0.92f), p.H * rng.Range(0.7f, 0.92f)));
            Set(kCtDirt, V3(1.0f), kCkRoad);
            g.Tube(q, q + V3(0, 0, 1.6f), 2.2f, 0.2f, 7, false);
        }
    }

    // ------------------------------------------------------------------------------------------------------ Buildings

    /// Plots around the block. fn(plot, streets): bit k of streets = that side faces a street.
    template <typename F>
    void Ring(const Plot& p, float depth, float wide, F&& fn) {
        depth = std::min(depth, p.H * 0.5f);
        auto row = [&](const Plot& r, bool corners) {
            const int n = std::max(1, static_cast<int>(std::round(r.W / wide)));
            std::vector<float> cut{0.0f};
            for (int i = 1; i < n; ++i) cut.push_back((static_cast<float>(i) + rng.Range(-0.18f, 0.18f)) * r.W / static_cast<float>(n));
            cut.push_back(r.W);
            for (int i = 0; i < n; ++i) {
                const size_t k = static_cast<size_t>(i);
                fn(r.Sub(cut[k], 0, cut[k + 1], r.H), 1 | (corners && i == 0 ? 8 : 0) | (corners && i == n - 1 ? 2 : 0));
            }
        };
        row(p.Sub(0, 0, p.W, depth), true);
        row(Plot(p.q[2], p.q[3], p.At(0, p.H - depth), p.At(p.W, p.H - depth)), true);
        const float mid = p.H - 2.0f * depth;
        if (mid < wide * 0.7f) return;
        const float side = std::min(depth, p.W * 0.5f);
        row(Plot(p.At(p.W, depth), p.At(p.W, p.H - depth), p.At(p.W - side, p.H - depth), p.At(p.W - side, depth)), false);
        row(Plot(p.At(0, p.H - depth), p.At(0, depth), p.At(side, depth), p.At(side, p.H - depth)), false);
    }

    void Buildings(const Plot& p) {
        switch (b.district) {
        case D::Suburb:
            Lawn(p);
            Ring(p, p.H * 0.5f, 19.5f, [&](const Plot& q, int) { House(q, false); });
            break;
        case D::Humble:
            Floor(p, kCtLawn, 0.16f, V3(1.15f, 0.98f, 0.80f), kCkGrass);
            Ring(p, 26.0f, 15.5f, [&](const Plot& q, int s) {
                if ((s & 10) && Chance(0.55f)) ShopBuilding(q.Sub(0, 0, q.W, std::min(q.H, 16.0f)), s, false);
                else House(q, true);
            });
            break;
        case D::Residential:
            Lawn(p);
            Ring(p, 23.0f, 14.0f, [&](const Plot& q, int s) { Apartments(q, s); });
            break;
        case D::Shopping:
            Floor(p, kCtConcrete, 0.12f);
            Ring(p, 25.0f, 15.0f, [&](const Plot& q, int s) { ShopBuilding(q, s, false); });
            for (int i = 0; i < 5; ++i) SmallThing(p.At(p.W * rng.Range(0.4f, 0.6f), p.H * rng.Range(0.4f, 0.6f)), rng.F() * 6.0f, 6);
            break;
        case D::OldTown:
            Floor(p, kCtConcrete, 0.12f, V3(0.85f));
            Ring(p, 24.0f, 13.0f, [&](const Plot& q, int s) { ShopBuilding(q, s, true); });
            for (int i = 0; i < 5; ++i) SmallThing(p.At(p.W * rng.Range(0.4f, 0.6f), p.H * rng.Range(0.4f, 0.6f)), rng.F() * 6.0f, 6);
            break;
        case D::Downtown: {
            Floor(p, kCtPaving, 0.10f, V3(0.95f, 0.96f, 1.0f));
            const int shape = b.center > 0.9f ? 1 + rng.Int(2) : rng.Int(3);
            if (shape == 0) {
                Ring(p, 30.0f, 25.0f, [&](const Plot& q, int s) { Tower(q, s); });
            } else if (shape == 1) { // Four towers
                for (int k = 0; k < 4; ++k) {
                    const Plot h = k < 2 ? p.Sub(0, 0, p.W, p.H * 0.5f - 1.5f) : Plot(p.q[2], p.q[3], p.At(0, p.H * 0.5f + 1.5f), p.At(p.W, p.H * 0.5f + 1.5f));
                    Tower((k & 1) ? h.Sub(h.W * 0.5f + 1.5f, 0, h.W, h.H) : h.Sub(0, 0, h.W * 0.5f - 1.5f, h.H), (k & 1) ? 3 : 9);
                }
            } else { // Two large towers with a square in between
                Tower(p.Sub(2, 2, p.W * 0.40f, p.H - 2), 13);
                Tower(p.Sub(p.W * 0.60f, 2, p.W - 2, p.H - 2), 7);
                Fountain(p.At(p.W * 0.5f, p.H * 0.5f), 3.0f);
                for (float t : {0.15f, 0.3f, 0.7f, 0.85f}) Tree(p.At(p.W * 0.5f, p.H * t), 0.75f);
            }
            break;
        }
        case D::Industrial:
            Floor(p, kCtConcrete, 0.10f, V3(0.82f, 0.80f, 0.76f));
            Ring(p, p.H * 0.5f, 38.0f, [&](const Plot& q, int s) { Warehouse(q, s); });
            break;
        case D::Entertainment:
            Floor(p, kCtPaving, 0.12f, V3(0.92f, 0.86f, 0.92f));
            Ring(p, 32.0f, 25.0f, [&](const Plot& q, int s) { Hotel(q, s); });
            break;
        }
    }

    void Run() {
        Streets();
        if (plan.Active(b.i, b.j)) {
            // Some blocks face another street, so the same design never repeats in the same direction
            const size_t t = b.use == CityUse::StartPlaza ? 0 : (b.seed >> 7) & 3u;
            const Plot p(b.lot[t], b.lot[(t + 1) & 3], b.lot[(t + 2) & 3], b.lot[(t + 3) & 3]);
            switch (b.use) {
            case CityUse::StartPlaza: PlazaBlock(p, true); break;
            case CityUse::Plaza: PlazaBlock(p, false); break;
            case CityUse::Park: ParkBlock(p); break;
            case CityUse::Parking: ParkingBlock(p); break;
            case CityUse::SportCourt: CourtsBlock(p); break;
            case CityUse::GasStation: GasBlock(p); break;
            case CityUse::Church: ChurchBlock(p); break;
            case CityUse::School:
            case CityUse::Hospital:
            case CityUse::Police:
            case CityUse::FireStation:
            case CityUse::Market: CivicBlock(p); break;
            case CityUse::Construction: ConstructionBlock(p); break;
            default: Buildings(p); break;
            }
        }
        Solid(c.base, 0);
        for (const auto* mesh : {&c.base, &c.own}) {
            for (const auto& v : *mesh) {
                c.lo = glm::min(c.lo, v.pos);
                c.hi = glm::max(c.hi, v.pos);
            }
        }
    }
};

} // namespace

/// Runs a recipe on its own, on flat land.
template <typename F>
static std::vector<CityVertex> Sample(uint32_t seed, F&& build) {
    static const CityPlan plan([] {
        CitySettings s;
        s.hills = s.trees = s.parkedCars = 0.0f;
        return s;
    }());
    CityCell c;
    c.full = true;
    Builder b(plan, c, DefaultAssetKit());
    b.rng = Rng(seed * 7919u + 17u);
    b.b.district = D::Residential;
    b.b.center = 0.5f;
    build(b);
    std::vector<CityVertex> out;
    for (const auto* mesh : {&c.base, &c.detail}) {
        for (size_t i = 0; i + 3 < mesh->size(); i += 4) {
            const CityVertex* q = &(*mesh)[i];
            const int kind = q->misc[1];
            const bool soil = (kind == kCkRoad || kind == kCkGrass || kind == kCkWater) && std::max({q[0].pos.z, q[1].pos.z, q[2].pos.z, q[3].pos.z}) < 0.12f;
            if (!soil) out.insert(out.end(), q, q + 4);
        }
    }
    return out;
}

std::vector<CityVertex> CityPropSample(CityProp what) {
    return Sample(static_cast<uint32_t>(what), [&](Builder& b) {
        const V2 o(0.0f);
        switch (what) {
        case CityProp::Lamp: b.Lamp(o, {0, -1}, false); break;
        case CityProp::LampTall: b.Lamp(o, {0, -1}, true); break;
        case CityProp::Signal:
            b.b.half[0] = 5.0f;
            b.b.avenue[0] = false;
            b.Signal(0, o, {0, -1}, {1, 0}, {0, 0, 0});
            break;
        case CityProp::Bench: b.Bench(o, 0.0f); break;
        case CityProp::BusStop: b.BusStop(o, {1, 0}, {0, 1}); break;
        case CityProp::Fountain: b.Fountain(o, 4.5f); break;
        case CityProp::Palm: b.g.Palm(V3(0, 0, -0.1f), 7.5f, 3u); break;
        default: b.SmallThing(o, 0.0f, static_cast<int>(what) - static_cast<int>(CityProp::Bin)); break;
        }
    });
}

std::vector<CityVertex> CityBuildingSample(CityBuilding what, int variant) {
    using B = CityBuilding;
    return Sample(static_cast<uint32_t>(what) * 16u + static_cast<uint32_t>(variant), [&](Builder& b) {
        auto plot = [](float w, float d) { return Plot({0, 0}, {w, 0}, {w, d}, {0, d}); };
        auto civic = [&](CityUse use) {
            b.b.use = use;
            b.CivicBlock(plot(66, 66));
        };
        switch (what) {
        case B::House: b.b.district = D::Suburb; b.House(plot(19.5f, 30.0f), false); break;
        case B::Humble: b.b.district = D::Humble; b.House(plot(15.5f, 24.0f), true); break;
        case B::Apartments: b.Apartments(plot(14.0f, 23.0f), 1); break;
        case B::Shops: b.b.district = D::Shopping; b.ShopBuilding(plot(15.0f, 25.0f), 1, false); break;
        case B::OldTown: b.b.district = D::OldTown; b.ShopBuilding(plot(13.0f, 24.0f), 1, true); break;
        case B::Tower: b.b.district = D::Downtown; b.b.center = 0.6f + 0.15f * static_cast<float>(variant); b.Tower(plot(25.0f, 30.0f), 1); break;
        case B::Hotel: b.b.district = D::Entertainment; b.Hotel(plot(25.0f, 32.0f), 1); break;
        case B::Warehouse: b.b.district = D::Industrial; b.Warehouse(plot(38.0f, 38.0f), 1); break;
        case B::School: civic(CityUse::School); break;
        case B::Hospital: civic(CityUse::Hospital); break;
        case B::Police: civic(CityUse::Police); break;
        case B::FireStation: civic(CityUse::FireStation); break;
        case B::Market: civic(CityUse::Market); break;
        case B::Church: b.ChurchBlock(plot(66, 66)); break;
        case B::GasStation: b.GasBlock(plot(66, 66)); break;
        default: break;
        }
    });
}

std::shared_ptr<CityCell> BuildCityCell(const CityPlan& plan, int i, int j, bool full, const AssetKit& kit) {
    auto c = std::make_shared<CityCell>();
    c->id = gNextCityId++;
    c->i = i;
    c->j = j;
    c->full = full;
    Builder(plan, *c, kit).Run();
    if (!full) {
        c->detail = {};
        c->ownDetail = {};
        c->solids = {};
        c->parked = {};
    }
    return c;
}

} // namespace oge
