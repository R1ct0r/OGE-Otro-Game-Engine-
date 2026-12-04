// Geometry helpers of the city, cars and pedestrians.

#include "procgen/city_assets.hpp"

#include "procgen/terrain_noise.hpp"
#include <algorithm>
#include <cmath>

namespace oge {

using namespace procgen;
using V2 = glm::vec2;
using V3 = glm::vec3;

// -------------------------------------------------------------------------------------------------------------- Mesher

void CityMesher::Quad(const V3& a, const V3& b, const V3& c, const V3& d, const V2& ua, const V2& ub, const V2& uc, const V2& ud) {
    V3 n = glm::cross(c - a, d - b);
    const float l = glm::length(n);
    n = l > 1e-9f ? n / l : V3(0, 0, 1);
    const V3 p[4] = {a, b, c, d};
    const V2 uv[4] = {ua, ub, uc, ud};
    CityVertex v;
    for (size_t k = 0; k < 3; ++k) {
        v.normal[k] = static_cast<int8_t>(n[static_cast<int>(k)] * 127.0f);
        v.color[k] = static_cast<uint8_t>(std::clamp(tint[static_cast<int>(k)] * 128.0f, 0.0f, 255.0f));
    }
    v.color[3] = static_cast<uint8_t>(Saturate(shade) * 255.0f);
    v.misc = {static_cast<uint8_t>(layer), static_cast<uint8_t>(kind), static_cast<uint8_t>(seed),
              static_cast<uint8_t>(kind == kCkSignal ? glow : std::clamp(glow, 0.0f, 1.0f) * 255.0f)};
    for (int k = 0; k < 4; ++k) {
        v.pos = p[k];
        v.uv = uv[k];
        out->push_back(v);
    }
    if (kind == kCkCutout || kind == kCkLeaf) { // Seen from both sides
        const size_t n4 = out->size();
        for (size_t k : {1u, 2u, 3u, 4u}) {
            CityVertex back = (*out)[n4 - k];
            if (kind == kCkCutout) for (size_t i = 0; i < 3; ++i) back.normal[i] = static_cast<int8_t>(-back.normal[i]);
            out->push_back(back);
        }
    }
}

void CityMesher::Wall(const V3& a, const V3& b, float height, const V2& uv, float low, float high, const V2& uv0) {
    const V3 up(0, 0, height);
    const float keep = shade;
    shade = keep * low;
    Quad(a, b, b + up, a + up, uv0 + V2(0, uv.y), uv0 + uv, uv0 + V2(uv.x, 0), uv0);
    const uint8_t top = static_cast<uint8_t>(Saturate(keep * high) * 255.0f);
    (*out)[out->size() - 1].color[3] = top;
    (*out)[out->size() - 2].color[3] = top;
    shade = keep;
}

void CityMesher::Box(const V3& c, const V3& h, float yaw, float uvScale, bool bottom) {
    const float cs = std::cos(yaw), sn = std::sin(yaw);
    auto p = [&](float x, float y, float z) { return c + V3(cs * x * h.x - sn * y * h.y, sn * x * h.x + cs * y * h.y, z * h.z); };
    const V3 q[4] = {p(-1, -1, -1), p(1, -1, -1), p(1, 1, -1), p(-1, 1, -1)};
    const V3 up(0, 0, 2.0f * h.z);
    for (int k = 0; k < 4; ++k) {
        const V2 uv = uvScale > 0.0f ? V2(2.0f * ((k & 1) ? h.y : h.x), 2.0f * h.z) * uvScale : V2(1.0f);
        Wall(q[k], q[(k + 1) & 3], 2.0f * h.z, uv, 0.8f, 1.0f);
    }
    const V2 t = uvScale > 0.0f ? V2(h.x, h.y) * 2.0f * uvScale : V2(1.0f);
    Quad(q[0] + up, q[1] + up, q[2] + up, q[3] + up, {0, 0}, {t.x, 0}, t, {0, t.y});
    if (bottom) Quad(q[0], q[3], q[2], q[1]);
}

void CityMesher::Tube(const V3& a, const V3& b, float ra, float rb, int sides, bool cap) {
    const V3 d = glm::normalize(b - a);
    const V3 u = std::abs(d.z) < 0.9f ? glm::normalize(glm::cross(d, V3(0, 0, 1))) : glm::normalize(V3(1, 0, 0) - d * d.x), v = glm::cross(d, u);
    auto ring = [&](const V3& c, float r, int k) {
        const float t = 6.28318f * static_cast<float>(k) / static_cast<float>(sides);
        return c + (u * std::cos(t) + v * std::sin(t)) * r;
    };
    const size_t first = out->size();
    const float n = static_cast<float>(sides);
    for (int k = 0; k < sides; ++k) {
        const float s = static_cast<float>(k);
        Quad(ring(a, ra, k), ring(a, ra, k + 1), ring(b, rb, k + 1), ring(b, rb, k), {s / n, 1}, {(s + 1) / n, 1}, {(s + 1) / n, 0}, {s / n, 0});
        for (int c = 0; c < 4; ++c) { // Round shading
            const V3 m = ring(V3(0), 1.0f, c == 1 || c == 2 ? k + 1 : k);
            auto& q = (*out)[first + static_cast<size_t>(k * 4 + c)].normal;
            for (int i = 0; i < 3; ++i) q[static_cast<size_t>(i)] = static_cast<int8_t>(m[i] * 127.0f);
        }
    }
    for (int k = 1; cap && k + 1 < sides; k += 2) Quad(ring(b, rb, 0), ring(b, rb, k), ring(b, rb, k + 1), ring(b, rb, std::min(k + 2, sides)));
}

void CityMesher::Palm(const V3& foot, float height, uint32_t s) {
    const CityMesher keep = *this;
    Rng rng(s | 1u);
    const float lean = rng.Range(0.0f, 6.28f);
    const V3 bend = V3(std::cos(lean), std::sin(lean), 0.0f) * rng.Range(0.1f, 0.9f);
    tint = V3(0.85f, 0.80f, 0.74f);
    layer = kCtDirt;
    kind = kCkWall;
    V3 a = foot;
    for (int k = 1; k <= 3; ++k) {
        const float t = static_cast<float>(k) / 3.0f;
        const V3 b = foot + V3(0, 0, height * t) + bend * t * t;
        Tube(a, b, 0.24f - 0.07f * (t - 0.333f), 0.24f - 0.07f * t, 5, false);
        a = b;
    }
    layer = kCtPalm;
    kind = kCkLeaf;
    for (int k = 0; k < 9; ++k) {
        const float yaw = lean + 0.698f * static_cast<float>(k) + rng.Range(-0.2f, 0.2f), rise = k % 3 == 0 ? 0.9f : k % 3 == 1 ? 0.45f : 0.05f;
        const V3 d(std::cos(yaw), std::sin(yaw), 0.0f), side = V3(-d.y, d.x, 0.0f) * 0.75f;
        tint = V3(rng.Range(0.95f, 1.25f));
        V3 p = a;
        for (int i = 0; i < 3; ++i) {
            const float t = static_cast<float>(i), u0 = t / 3.0f, u1 = (t + 1.0f) / 3.0f;
            const V3 q = p + d * (1.05f - 0.14f * t) + V3(0, 0, rise - 0.52f * t);
            Quad(p - side, q - side, q + side, p + side, {u0, 1}, {u1, 1}, {u1, 0}, {u0, 0});
            p = q;
        }
    }
    *this = keep;
}

// ------------------------------------------------------------------------------------------------------------ Vehicles

namespace {

struct CarShape {
    float length, width, height;   // Overall
    float belt;                    // Bottom of the windows
    float hood, trunk;             // Heights at the nose and at the tail
    float roof0, roof1;            // Rear and front of the roof, from the rear (0..1)
    float base0, base1;            // Rear and front of the windows at the belt
    float wheelR, axleR, axleF;    // Axles from the rear (0..1)
    float round;                   // Narrower at both ends
};

struct CarBuilder {
    CityVehicleModel& m;
    CityMesher g;
    explicit CarBuilder(CityVehicleModel& model) : m(model) { g.out = &m.mesh; }

    void Use(int kind, const V3& tint = V3(1.0f)) {
        g.kind = kind;
        g.tint = tint;
    }

    /// Quad of the right (-1) or left (+1) side, always facing out.
    void Sided(float side, const V3& a, const V3& b, const V3& c, const V3& d) {
        if (side < 0) g.Quad(a, b, c, d);
        else g.Quad(b, a, d, c);
    }

    void Patch(const V3& a, const V3& b, const V3& c, const V3& d, float s0, float s1, float t0, float t1) {
        auto p = [&](float s, float t) { return glm::mix(glm::mix(a, b, s), glm::mix(d, c, s), t); };
        g.Quad(p(s0, t0), p(s1, t0), p(s1, t1), p(s0, t1));
    }

    /// Window with its painted frame.
    void Pane(const V3& a, const V3& b, const V3& c, const V3& d, float side, float low, float high) {
        Use(kCkPaint);
        Patch(a, b, c, d, 0, side, 0, 1);
        Patch(a, b, c, d, 1 - side, 1, 0, 1);
        Patch(a, b, c, d, side, 1 - side, 0, low);
        Patch(a, b, c, d, side, 1 - side, 1 - high, 1);
        Use(kCkTinted);
        Patch(a, b, c, d, side, 1 - side, low, 1 - high);
    }

    void Wheels(float r, float xRear, float xFront, float w, float thick) {
        for (int f = 0; f < 2; ++f) {
            for (float s : {-1.0f, 1.0f}) {
                const V3 c(f ? xFront : xRear, s * (w - thick * 0.5f), r);
                const size_t first = m.mesh.size();
                Use(f ? kCkWheelFront : kCkWheelRear, V3(0.10f));
                g.Tube(c - V3(0, s * thick * 0.5f, 0), c + V3(0, s * thick * 0.5f, 0), r, r, 12, true);
                g.tint = V3(0.62f);
                const V3 face = c + V3(0, s * (thick * 0.5f + 0.012f), 0);
                for (int k = 0; k < 5; ++k) { // Rim with five spokes
                    const float a = 1.2566f * static_cast<float>(k);
                    auto p = [&](float q, float l) { return face + V3(std::cos(q) * l * r, 0.0f, std::sin(q) * l * r); };
                    Sided(s, p(a - 0.45f, 0.10f), p(a - 0.30f, 0.64f), p(a + 0.30f, 0.64f), p(a + 0.45f, 0.10f));
                }
                for (size_t i = first; i < m.mesh.size(); ++i) { // Centre of the wheel
                    m.mesh[i].uv = V2(c.x, c.z);
                    m.mesh[i].normal[3] = static_cast<int8_t>(c.y * 63.0f);
                }
            }
        }
        m.wheelRadius = r;
        m.wheelBase = xFront - xRear;
    }

    /// Body lofted along the car. The sill rises over the wheels, which cuts real wheel arches.
    void Body(const CarShape& q, float bedTo) {
        const float L = q.length, half = L * 0.5f, w = q.width * 0.5f;
        auto x = [&](float t) { return -half + t * L; };
        const float r = q.wheelR * 1.18f, sill = q.wheelR * 0.62f;
        auto under = [&](float px) {
            for (float axle : {q.axleR, q.axleF}) {
                const float k = (px - x(axle)) / r;
                if (std::abs(k) < 0.98f) return q.wheelR + r * std::sqrt(1.0f - k * k) * 0.98f;
            }
            const float e = std::abs(px) / half;
            return sill * (1.0f + 0.25f * Smooth(0.95f, 1.0f, e));
        };
        std::vector<float> st{x(0.0f), x(0.02f), x(0.98f), x(1.0f), x(q.base0), x(q.base1), x(0.5f)};
        for (float axle : {q.axleR, q.axleF}) {
            for (float k : {-0.985f, -0.97f, -0.72f, -0.3f, 0.3f, 0.72f, 0.97f, 0.985f}) st.push_back(x(axle) + k * r);
        }
        std::sort(st.begin(), st.end());
        auto top = [&](float px) { // Height of the shoulder
            const float t = (px + half) / L;
            if (t < q.base0) return Lerp(q.trunk, q.belt, Smooth(0.0f, 1.0f, t / std::max(q.base0, 0.01f)));
            if (t > q.base1) return Lerp(q.belt, q.hood, Smooth(0.0f, 1.0f, (t - q.base1) / std::max(1.0f - q.base1, 0.01f)));
            return q.belt;
        };
        auto ring = [&](float px, float side) {
            const float e = std::abs(px) / half, k = w * (1.0f - q.round * e * e * e * e), z0 = under(px), z2 = top(px);
            return std::array<V3, 5>{V3(px, side * k * 0.95f, z0), V3(px, side * k, std::max(Lerp(sill, z2, 0.55f), z0)), V3(px, side * k * 0.965f, std::max(z2 - 0.07f, z0)),
                                     V3(px, side * k * 0.88f, std::max(z2, z0)), V3(px, 0.0f, std::max(z2, z0) + 0.035f)};
        };
        for (size_t i = 0; i + 1 < st.size(); ++i) {
            if (st[i + 1] - st[i] < 1e-4f) continue;
            const bool bed = st[i] >= x(0.02f) - 0.001f && st[i + 1] <= x(bedTo) + 0.001f;
            for (float s : {-1.0f, 1.0f}) {
                const auto a = ring(st[i], s), b = ring(st[i + 1], s);
                Use(kCkPaint);
                for (size_t k = 0; k < (bed ? 3u : 4u); ++k) Sided(s, a[k], b[k], b[k + 1], a[k + 1]);
                Use(kCkTrim, V3(0.05f)); // Wheel wells and underside
                Sided(s, a[0], V3(a[0].x, 0.0f, a[0].z), V3(b[0].x, 0.0f, b[0].z), b[0]);
            }
        }
        for (float e : {-1.0f, 1.0f}) { // Nose and tail
            const auto l = ring(e * half, 1.0f), n = ring(e * half, -1.0f);
            Use(kCkPaint);
            for (size_t k = 0; k < 4; ++k) {
                if (e > 0) g.Quad(n[k], l[k], l[k + 1], n[k + 1]);
                else g.Quad(l[k], n[k], n[k + 1], l[k + 1]);
            }
        }
    }

    void Cabin(const CarShape& q, int sideWindows) {
        const float half = q.length * 0.5f, wb = q.width * 0.5f * 0.885f, wr = q.width * 0.5f * 0.70f, zb = q.belt - 0.01f, zr = q.height;
        auto x = [&](float t) { return -half + t * q.length; };
        const V3 b[4] = {V3(x(q.base0), -wb, zb), V3(x(q.base1), -wb, zb), V3(x(q.base1), wb, zb), V3(x(q.base0), wb, zb)};
        const V3 t[4] = {V3(x(q.roof0), -wr, zr), V3(x(q.roof1), -wr, zr), V3(x(q.roof1), wr, zr), V3(x(q.roof0), wr, zr)};
        Use(kCkPaint);
        const V3 m0(x(q.roof0), 0, zr + 0.035f), m1(x(q.roof1), 0, zr + 0.035f);
        g.Quad(t[0], t[1], m1, m0);
        g.Quad(m0, m1, t[2], t[3]);
        Pane(b[1], b[2], t[2], t[1], 0.06f, 0.04f, 0.07f); // Windscreen
        Pane(b[3], b[0], t[0], t[3], 0.07f, 0.06f, 0.09f);
        for (int s = 0; s < 2; ++s) {
            const V3 a0 = s ? b[2] : b[0], a1 = s ? b[3] : b[1], a2 = s ? t[3] : t[1], a3 = s ? t[2] : t[0];
            auto at = [&](float u, float v) { return glm::mix(glm::mix(a0, a1, u), glm::mix(a3, a2, u), v); };
            for (int k = 0; k < sideWindows; ++k) {
                const float u0 = static_cast<float>(k) / static_cast<float>(sideWindows), u1 = static_cast<float>(k + 1) / static_cast<float>(sideWindows);
                Pane(at(u0, 0), at(u1, 0), at(u1, 1), at(u0, 1), 0.055f, 0.03f, 0.10f);
            }
        }
    }

    void Lights(const CarShape& q) {
        const float half = q.length * 0.5f, w = q.width * 0.5f * (1.0f - q.round);
        auto face = [&](float x, float y0, float y1, float z0, float z1) {
            if (x > 0) g.Quad(V3(x, y0, z0), V3(x, y1, z0), V3(x, y1, z1), V3(x, y0, z1));
            else g.Quad(V3(x, y1, z0), V3(x, y0, z0), V3(x, y0, z1), V3(x, y1, z1));
        };
        const float zf = q.hood - 0.09f, zt = q.trunk - 0.09f, lw = 0.32f, in = w * 0.90f - lw;
        for (float s : {-1.0f, 1.0f}) {
            const float y0 = std::min(s * w * 0.90f, s * in), y1 = std::max(s * w * 0.90f, s * in);
            g.seed = s > 0 ? 1 : 0;
            Use(kCkHeadlight, V3(0.95f, 0.94f, 0.88f));
            face(half + 0.012f, y0, y1, zf - 0.17f, zf);
            Use(kCkTaillight, V3(0.72f, 0.06f, 0.05f));
            face(-half - 0.012f, y0, y1, zt - 0.16f, zt);
        }
        g.seed = 0;
        Use(kCkTrim, V3(0.07f));
        face(half + 0.010f, -in + 0.05f, in - 0.05f, zf - 0.16f, zf - 0.01f); // Grille
        Use(kCkChrome, V3(0.55f));
        for (int k = 0; k < 3; ++k) face(half + 0.016f, -in + 0.07f, in - 0.07f, zf - 0.14f + 0.045f * static_cast<float>(k), zf - 0.125f + 0.045f * static_cast<float>(k));
        Use(kCkTrim, V3(0.80f, 0.80f, 0.74f)); // Plates
        for (float e : {-1.0f, 1.0f}) face(e * (half + 0.075f), -0.22f, 0.22f, q.wheelR * 0.92f, q.wheelR * 0.92f + 0.11f);
        Use(kCkTrim, V3(0.16f)); // Bumpers
        for (float e : {-1.0f, 1.0f}) g.Box(V3(e * (half - 0.02f), 0.0f, q.wheelR * 1.05f), V3(0.09f, w * 0.97f, 0.10f), 0.0f, 0.0f, true);
    }

    void Doors(const CarShape& q) {
        const float half = q.length * 0.5f, mid = -half + 0.5f * (q.base0 + q.base1) * q.length;
        for (float s : {-1.0f, 1.0f}) {
            const float y = s * q.width * 0.5f;
            Use(kCkPaint);
            g.Box(V3(-half + q.base1 * q.length - 0.30f, y * 1.03f, q.belt + 0.06f), V3(0.06f, 0.09f, 0.06f), 0.0f, 0.0f, true); // Mirror
            for (float dx : {-0.04f, 0.93f}) {
                Use(kCkTrim, V3(0.05f));
                const V3 a(mid + dx, y * 1.004f, q.wheelR * 0.95f), b = a + V3(0.018f, 0, 0), up(0, -y * 0.034f, q.belt - 0.09f - a.z);
                Sided(s, a, b, b + up, a + up);
            }
            Use(kCkChrome, V3(0.7f));
            g.Box(V3(mid + 0.10f, y * 0.995f, q.belt - 0.14f), V3(0.07f, 0.018f, 0.014f), 0.0f);
        }
    }

    void Hull(float x0, float x1, float w, float z0, float z1) {
        g.Box(V3((x0 + x1) * 0.5f, 0.0f, (z0 + z1) * 0.5f), V3((x1 - x0) * 0.5f, w, (z1 - z0) * 0.5f), 0.0f, 0.0f, true);
    }

    /// Gouraud shading: corners shared by almost parallel faces use one normal.
    void Smoothen() {
        auto& v = m.mesh;
        std::vector<V3> n(v.size());
        for (size_t i = 0; i < v.size(); ++i) n[i] = V3(v[i].normal[0], v[i].normal[1], v[i].normal[2]) / 127.0f;
        for (size_t i = 0; i < v.size(); ++i) {
            if (v[i].misc[1] != kCkPaint) continue;
            V3 s(0.0f);
            for (size_t k = 0; k < v.size(); ++k) {
                if (v[k].misc[1] == kCkPaint && glm::distance(v[k].pos, v[i].pos) < 0.004f && glm::dot(n[i], n[k]) > 0.62f) s += n[k];
            }
            s = glm::length(s) > 0.01f ? glm::normalize(s) : n[i];
            for (int c = 0; c < 3; ++c) v[i].normal[static_cast<size_t>(c)] = static_cast<int8_t>(s[c] * 127.0f);
        }
    }
};

CityVehicleModel BuildVehicle(CityVehicle type) {
    CityVehicleModel m;
    CarBuilder b(m);
    //                         len    wid    hei    belt   hood   trunk  roof0  roof1  base0   base1  wheel  axR    axF    round
    static const CarShape kShape[kCityVehicleCount] = {
        /* Sedan     */ {4.60f, 1.82f, 1.42f, 0.95f, 0.78f, 0.92f, 0.30f, 0.56f, 0.17f, 0.71f, 0.32f, 0.20f, 0.81f, 0.16f},
        /* Hatchback */ {3.90f, 1.72f, 1.45f, 0.95f, 0.78f, 0.92f, 0.12f, 0.57f, 0.02f, 0.74f, 0.30f, 0.18f, 0.82f, 0.16f},
        /* Coupe     */ {4.30f, 1.84f, 1.24f, 0.86f, 0.70f, 0.88f, 0.33f, 0.50f, 0.10f, 0.68f, 0.33f, 0.19f, 0.81f, 0.22f},
        /* Muscle    */ {4.75f, 1.92f, 1.33f, 0.94f, 0.84f, 0.95f, 0.28f, 0.48f, 0.13f, 0.60f, 0.35f, 0.21f, 0.82f, 0.08f},
        /* Suv       */ {4.70f, 1.94f, 1.82f, 1.14f, 1.02f, 1.10f, 0.06f, 0.60f, 0.015f, 0.72f, 0.39f, 0.19f, 0.82f, 0.10f},
        /* Pickup    */ {5.20f, 1.92f, 1.76f, 1.08f, 1.00f, 1.06f, 0.45f, 0.63f, 0.42f, 0.74f, 0.39f, 0.21f, 0.83f, 0.07f},
        /* Van       */ {4.90f, 1.94f, 2.06f, 1.18f, 0.98f, 1.18f, 0.03f, 0.76f, 0.010f, 0.90f, 0.34f, 0.18f, 0.84f, 0.08f},
        /* Taxi      */ {4.80f, 1.88f, 1.46f, 0.96f, 0.82f, 0.93f, 0.30f, 0.56f, 0.18f, 0.70f, 0.33f, 0.20f, 0.81f, 0.08f},
        /* Police    */ {4.80f, 1.88f, 1.46f, 0.96f, 0.82f, 0.93f, 0.30f, 0.56f, 0.18f, 0.70f, 0.33f, 0.20f, 0.81f, 0.08f},
        /* Bus       */ {10.4f, 2.50f, 3.05f, 1.35f, 0.98f, 0.98f, 0.0f, 1.0f, 0.0f, 1.0f, 0.48f, 0.24f, 0.80f, 0.0f},
        /* Truck     */ {7.40f, 2.30f, 3.05f, 1.35f, 1.05f, 1.02f, 0.78f, 0.90f, 0.74f, 0.96f, 0.46f, 0.22f, 0.84f, 0.0f},
        /* Classic   */ {4.90f, 1.90f, 1.46f, 0.98f, 0.86f, 0.90f, 0.32f, 0.54f, 0.21f, 0.64f, 0.34f, 0.21f, 0.80f, 0.30f}};
    const CarShape q = kShape[static_cast<size_t>(type)];
    const float half = q.length * 0.5f, w = q.width * 0.5f;
    auto x = [&](float t) { return -half + t * q.length; };
    m.half = V3(half, w, q.height * 0.5f);

    if (type == CityVehicle::Bus) {
        b.Use(kCkPaint);
        b.Hull(-half, half, w, 0.36f, 1.30f);
        b.Hull(-half, half, w, 2.45f, 3.0f);
        b.Use(kCkTinted);
        b.Hull(-half + 0.03f, half - 0.03f, w - 0.03f, 1.28f, 2.47f);
        for (float s : {-1.0f, 1.0f}) {
            b.Use(kCkTrim, V3(0.08f));
            for (int k = 0; k <= 7; ++k) b.g.Box(V3(-half + 0.06f + static_cast<float>(k) * (q.length - 0.12f) / 7.0f, s * (w - 0.02f), 1.87f), V3(0.05f, 0.025f, 0.58f), 0.0f);
            for (float a : {q.axleR, q.axleF}) b.g.Box(V3(x(a), s * (w - 0.10f), 0.66f), V3(0.60f, 0.104f, 0.36f), 0.0f); // Arches
            b.Use(kCkTrim, V3(0.80f, 0.80f, 0.78f));
            b.g.Box(V3(0.0f, s * (w + 0.004f), 1.16f), V3(half - 0.1f, 0.006f, 0.07f), 0.0f);
        }
        b.Use(kCkNeon, V3(1.0f, 0.55f, 0.12f)); // Route board
        b.g.Box(V3(half, 0.0f, 2.70f), V3(0.02f, 0.75f, 0.14f), 0.0f);
        b.Lights(q);
        b.Wheels(q.wheelR, x(q.axleR), x(q.axleF), w + 0.01f, 0.30f);
    } else if (type == CityVehicle::Truck) {
        b.Use(kCkTrim, V3(0.12f));
        b.Hull(-half + 0.1f, half - 0.4f, 0.48f, 0.60f, 0.94f);
        b.Use(kCkPaint);
        const float c0 = x(0.73f), cw = w * 0.94f, rw = w * 0.88f;
        b.Hull(c0, half, cw, 0.52f, 1.35f);
        const V3 p[4] = {V3(c0, -cw, 1.35f), V3(half, -cw, 1.35f), V3(half, cw, 1.35f), V3(c0, cw, 1.35f)};
        const V3 t[4] = {V3(c0, -rw, 2.35f), V3(half - 0.42f, -rw, 2.35f), V3(half - 0.42f, rw, 2.35f), V3(c0, rw, 2.35f)};
        for (int k = 0; k < 4; ++k) b.Pane(p[k], p[(k + 1) & 3], t[(k + 1) & 3], t[k], k == 3 ? 0.3f : 0.08f, k == 3 ? 0.3f : 0.05f, 0.12f);
        b.Use(kCkPaint);
        b.g.Quad(t[0], t[1], t[2], t[3]);
        b.Use(kCkTrim, V3(0.82f, 0.82f, 0.80f)); // Cargo box
        b.Hull(-half, c0 - 0.15f, w, 0.95f, 3.05f);
        b.Use(kCkTrim, V3(0.45f));
        for (int k = 0; k < 6; ++k) {
            for (float s : {-1.0f, 1.0f}) b.g.Box(V3(-half + 0.3f + static_cast<float>(k) * 0.92f, s * (w + 0.004f), 2.0f), V3(0.022f, 0.008f, 1.03f), 0.0f);
        }
        b.Lights(q);
        b.Wheels(q.wheelR, x(q.axleR), x(q.axleF), w, 0.30f);
    } else {
        const bool pickup = type == CityVehicle::Pickup;
        b.Body(q, pickup ? q.base0 : -1.0f);
        b.Cabin(q, type == CityVehicle::Suv || type == CityVehicle::Van ? 3 : (type == CityVehicle::Coupe || pickup || type == CityVehicle::Muscle) ? 1 : 2);
        if (pickup) { // Inside of the bed
            const float x0 = x(0.02f), x1 = x(q.base0), in = w * 0.86f, z0 = 0.86f, z1 = q.belt - 0.02f;
            b.Use(kCkTrim, V3(0.14f));
            b.g.Quad(V3(x0, -in, z0), V3(x1, -in, z0), V3(x1, in, z0), V3(x0, in, z0));
            b.g.Quad(V3(x1, -in, z0), V3(x0, -in, z0), V3(x0, -in, z1), V3(x1, -in, z1));
            b.g.Quad(V3(x0, in, z0), V3(x1, in, z0), V3(x1, in, z1), V3(x0, in, z1));
            b.g.Quad(V3(x0, -in, z0), V3(x0, in, z0), V3(x0, in, z1), V3(x0, -in, z1));
            b.g.Quad(V3(x1, in, z0), V3(x1, -in, z0), V3(x1, -in, z1), V3(x1, in, z1));
            b.Use(kCkPaint);
            for (float s : {-1.0f, 1.0f}) b.g.Box(V3((x0 + x1) * 0.5f, s * w * 0.90f, q.belt - 0.015f), V3((x1 - x0) * 0.5f, 0.07f, 0.02f), 0.0f);
            b.g.Box(V3(x0, 0.0f, q.belt - 0.03f), V3(0.04f, w * 0.9f, 0.03f), 0.0f);
        }
        b.Lights(q);
        b.Doors(q);
        b.Wheels(q.wheelR, x(q.axleR), x(q.axleF), w - 0.015f, 0.22f);
        if (type == CityVehicle::Taxi) {
            b.Use(kCkNeon, V3(1.0f, 0.86f, 0.40f));
            b.g.Box(V3(x(0.45f), 0.0f, q.height + 0.12f), V3(0.10f, 0.28f, 0.08f), 0.0f);
            b.Use(kCkTrim, V3(0.06f));
            for (int k = 0; k < 12; ++k) { // Checkers
                for (float s : {-1.0f, 1.0f}) b.g.Box(V3(x(0.30f) + static_cast<float>(k) * 0.18f, s * w * 0.992f, 0.74f + ((k & 1) ? 0.045f : -0.045f)), V3(0.09f, 0.012f, 0.045f), 0.0f);
            }
        } else if (type == CityVehicle::Police) {
            b.Use(kCkTrim, V3(0.10f));
            b.g.Box(V3(x(0.44f), 0.0f, q.height + 0.05f), V3(0.10f, 0.52f, 0.03f), 0.0f);
            for (float s : {-1.0f, 1.0f}) {
                b.Use(kCkSiren, s > 0 ? V3(0.10f, 0.20f, 1.0f) : V3(1.0f, 0.08f, 0.06f));
                b.g.seed = s > 0 ? 1 : 0;
                b.g.Box(V3(x(0.44f), s * 0.30f, q.height + 0.13f), V3(0.09f, 0.21f, 0.06f), 0.0f);
                b.g.seed = 0;
                b.Use(kCkTrim, V3(0.92f)); // White doors
                const V3 a(x(0.33f), s * w * 1.003f, 0.38f), c(x(0.66f), s * w * 1.003f, 0.38f), up(0, 0, 0.34f);
                b.Sided(s, a, c, c + up, a + up);
            }
        } else if (type == CityVehicle::Coupe) {
            b.Use(kCkPaint); // Spoiler
            b.g.Box(V3(-half + 0.16f, 0.0f, q.trunk + 0.17f), V3(0.13f, w * 0.78f, 0.022f), 0.0f, 0.0f, true);
            for (float s : {-1.0f, 1.0f}) b.g.Box(V3(-half + 0.18f, s * w * 0.6f, q.trunk + 0.08f), V3(0.06f, 0.025f, 0.09f), 0.0f);
        } else if (type == CityVehicle::Muscle) { // Racing stripes and air intake
            b.Use(kCkTrim, V3(0.07f));
            b.g.Box(V3(x(0.74f), 0.0f, q.belt + 0.03f), V3(0.26f, 0.13f, 0.06f), 0.0f);
            b.Use(kCkTrim, V3(0.92f));
            for (float s : {-1.0f, 1.0f}) b.g.Box(V3(x(0.5f * (q.roof0 + q.roof1)), s * 0.24f, q.height + 0.026f), V3(0.5f * (q.roof1 - q.roof0) * q.length, 0.09f, 0.006f), 0.0f);
        }
    }
    b.Smoothen();
    return m;
}

} // namespace

const CityVehicleModel& CityVehicleModelOf(CityVehicle v) {
    static const std::array<CityVehicleModel, kCityVehicleCount> kModels = [] {
        std::array<CityVehicleModel, kCityVehicleCount> a;
        for (size_t i = 0; i < a.size(); ++i) a[i] = BuildVehicle(static_cast<CityVehicle>(i));
        return a;
    }();
    return kModels[static_cast<size_t>(v)];
}

V3 CityVehiclePaint(CityVehicle v, uint32_t seed) {
    switch (v) {
    case CityVehicle::Taxi: return {0.95f, 0.68f, 0.08f};
    case CityVehicle::Police: return {0.06f, 0.07f, 0.09f};
    case CityVehicle::Bus: return (seed & 1u) ? V3(0.16f, 0.34f, 0.56f) : V3(0.62f, 0.16f, 0.13f);
    default: break;
    }
    static const V3 kPaint[14] = {{0.72f, 0.72f, 0.70f}, {0.10f, 0.10f, 0.11f}, {0.42f, 0.44f, 0.46f}, {0.55f, 0.08f, 0.07f}, {0.10f, 0.18f, 0.38f}, {0.80f, 0.78f, 0.70f}, {0.16f, 0.30f, 0.22f},
                                  {0.45f, 0.30f, 0.18f}, {0.26f, 0.42f, 0.54f}, {0.70f, 0.52f, 0.20f}, {0.36f, 0.10f, 0.22f}, {0.22f, 0.22f, 0.26f}, {0.60f, 0.62f, 0.56f}, {0.30f, 0.50f, 0.46f}};
    return kPaint[seed % 14u];
}

// -------------------------------------------------------------------------------------------------------------- People

const std::vector<CityVertex>& CityPersonModel(int variant) {
    static const std::array<std::vector<CityVertex>, kCityPersonCount> kModels = [] {
        std::array<std::vector<CityVertex>, kCityPersonCount> all;
        for (int v = 0; v < kCityPersonCount; ++v) {
            CityMesher g;
            g.out = &all[static_cast<size_t>(v)];
            const bool skirt = v == 1, cap = v == 2, jacket = v == 3;
            const float wide = v == 1 ? 0.90f : v == 3 ? 1.12f : 1.0f;
            auto mark = [&](size_t first, float side) {
                for (size_t i = first; i < g.out->size(); ++i) (*g.out)[i].normal[3] = static_cast<int8_t>(side * 127.0f);
            };
            auto part = [&](int kind, const V3& a, const V3& b, float ra, float rb, int sides, float side, float flat = 0.62f) {
                g.kind = kind;
                const size_t first = g.out->size();
                g.Tube(a, b, ra, rb, sides, true);
                for (size_t i = first; i < g.out->size(); ++i) {
                    CityVertex& q = (*g.out)[i];
                    const float cx = Lerp(a.x, b.x, Saturate((q.pos.z - a.z) / (b.z - a.z)));
                    q.pos.x = cx + (q.pos.x - cx) * flat;
                }
                mark(first, side);
            };
            for (float s : {-1.0f, 1.0f}) {
                part(kCkLeg, V3(0, s * 0.09f, 0.50f), V3(0, s * 0.10f, 0.92f), 0.062f, 0.095f * wide, 6, s, 0.95f);
                part(kCkLeg, V3(0, s * 0.09f, 0.07f), V3(0, s * 0.09f, 0.50f), 0.05f, 0.064f, 6, s, 0.95f);
                g.kind = kCkShoe;
                const size_t first = g.out->size();
                g.Box(V3(0.05f, s * 0.09f, 0.04f), V3(0.13f, 0.045f, 0.04f), 0.0f);
                mark(first, s);
                part(kCkArm, V3(0, s * 0.25f * wide, 1.14f), V3(0, s * 0.21f * wide, 1.43f), 0.044f, 0.058f, 5, s, 1.0f);
                part(jacket ? kCkArm : kCkForearm, V3(0.02f, s * 0.26f * wide, 0.84f), V3(0, s * 0.25f * wide, 1.14f), 0.034f, 0.044f, 5, s, 1.0f);
            }
            part(kCkTrousers, V3(0, 0, 0.86f), V3(0, 0, 1.02f), 0.17f * wide, 0.16f * wide, 8, 0.0f);
            if (skirt) part(kCkTrousers, V3(0, 0, 0.58f), V3(0, 0, 0.95f), 0.24f, 0.16f, 8, 0.0f, 0.8f);
            part(kCkShirt, V3(0, 0, 0.98f), V3(0, 0, 1.28f), 0.155f * wide, 0.20f * wide, 8, 0.0f);
            part(kCkShirt, V3(0, 0, 1.28f), V3(0, 0, 1.46f), 0.20f * wide, 0.12f * wide, 8, 0.0f);
            part(kCkSkin, V3(0.01f, 0, 1.44f), V3(0.015f, 0, 1.53f), 0.05f, 0.05f, 6, 0.0f, 1.0f);
            part(kCkSkin, V3(0.03f, 0, 1.51f), V3(0.02f, 0, 1.62f), 0.062f, 0.085f, 8, 0.0f, 1.1f);
            part(kCkSkin, V3(0.02f, 0, 1.62f), V3(0.01f, 0, 1.74f), 0.085f, 0.06f, 8, 0.0f, 1.1f);
            part(kCkHair, V3(-0.012f, 0, 1.655f), V3(-0.01f, 0, 1.765f), 0.092f, 0.062f, 8, 0.0f, 1.08f);
            if (skirt) part(kCkHair, V3(-0.045f, 0, 1.44f), V3(-0.035f, 0, 1.68f), 0.075f, 0.088f, 7, 0.0f, 0.7f);
            if (cap) {
                g.kind = kCkHair;
                g.Box(V3(0.11f, 0, 1.675f), V3(0.07f, 0.07f, 0.008f), 0.0f, 0.0f, true);
            }
        }
        return all;
    }();
    return kModels[static_cast<size_t>(variant % kCityPersonCount)];
}

} // namespace oge
