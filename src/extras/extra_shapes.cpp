#include "extras/extra_shapes.hpp"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <initializer_list>

namespace oge {

namespace {

constexpr float kTau = 6.28318530718f;

struct Section {
    glm::vec3 c;
    float rx, ry;
};

struct Builder {
    ExtraShape& out;
    ExtraPart part = ExtraPart::Main;
    glm::mat4 at{1.0f};
    uint16_t piece = 0;

    void Triangle(const glm::vec3 (&p)[3], const glm::vec3 (&n)[3], const float (&e)[3]) {
        for (int i = 0; i < 3; ++i) {
            out.verts.push_back({glm::vec3(at * glm::vec4(p[i], 1.0f)), glm::normalize(glm::mat3(at) * n[i]), e[i], part, piece});
        }
    }
    void Face(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, float ea = 0.0f, float eb = 0.0f, float ec = 0.0f) {
        glm::vec3 n = glm::cross(b - a, c - a);
        const float len = glm::length(n);
        if (len < 1e-10f) return;
        n /= len;
        Triangle({a, b, c}, {n, n, n}, {ea, eb, ec});
    }

    /// Skin over cross-sections. Four sides give a blade (edges on X); more sides give a round rod.
    void Loft(const std::vector<Section>& s, int sides, float turn = 0.0f) {
        const bool round = sides >= 6;
        auto point = [&](size_t i, int k) {
            const float a = turn + kTau * static_cast<float>(k) / static_cast<float>(sides);
            return s[i].c + glm::vec3(std::cos(a) * s[i].rx, std::sin(a) * s[i].ry, 0.0f);
        };
        auto normal = [&](size_t i, int k) {
            const float a = turn + kTau * static_cast<float>(k) / static_cast<float>(sides);
            return glm::normalize(glm::vec3(std::cos(a) * std::max(s[i].ry, 1e-4f), std::sin(a) * std::max(s[i].rx, 1e-4f), 0.0f));
        };
        auto edge = [&](int k) { return round || turn != 0.0f ? 0.0f : std::abs(std::cos(kTau * static_cast<float>(k) / static_cast<float>(sides))); };
        for (size_t i = 0; i + 1 < s.size(); ++i) {
            for (int k = 0; k < sides; ++k) {
                const glm::vec3 a = point(i, k), b = point(i, k + 1), c = point(i + 1, k + 1), d = point(i + 1, k);
                if (round) {
                    Triangle({a, b, c}, {normal(i, k), normal(i, k + 1), normal(i + 1, k + 1)}, {0, 0, 0});
                    Triangle({a, c, d}, {normal(i, k), normal(i + 1, k + 1), normal(i + 1, k)}, {0, 0, 0});
                } else {
                    Face(a, b, c, edge(k), edge(k + 1), edge(k + 1));
                    Face(a, c, d, edge(k), edge(k + 1), edge(k));
                }
            }
            if (i % 2 == 1) ++piece;
        }
        for (int k = 0; k < sides; ++k) {
            Face(s.front().c, point(0, k + 1), point(0, k));
            Face(s.back().c, point(s.size() - 1, k), point(s.size() - 1, k + 1));
        }
        ++piece;
    }

    void Rod(float z0, float z1, float r0, float r1, int sides = 8) { Loft({{{0, 0, z0}, r0, r0}, {{0, 0, z1}, r1, r1}}, sides); }
    void Box(const glm::vec3& c, const glm::vec3& half) {
        constexpr float k = 1.41421356f;
        Loft({{c - glm::vec3(0, 0, half.z), half.x * k, half.y * k}, {c + glm::vec3(0, 0, half.z), half.x * k, half.y * k}}, 4, kTau / 8.0f);
    }
    void Ball(const glm::vec3& c, float r) {
        std::vector<Section> s;
        for (int i = 0; i <= 6; ++i) {
            const float a = -1.5708f + 3.14159f * static_cast<float>(i) / 6.0f;
            s.push_back({c + glm::vec3(0, 0, std::sin(a) * r), std::cos(a) * r + 1e-4f, std::cos(a) * r + 1e-4f});
        }
        Loft(s, 10);
    }
    /// Tube along a line of points.
    void Tube(const std::vector<glm::vec3>& p, float r0, float r1, int sides = 6) {
        for (size_t i = 0; i + 1 < p.size(); ++i) {
            const glm::vec3 d = p[i + 1] - p[i];
            const glm::vec3 z = glm::normalize(d), ref = std::abs(z.z) < 0.9f ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
            const glm::vec3 x = glm::normalize(glm::cross(ref, z)), y = glm::cross(z, x);
            const float ra = glm::mix(r0, r1, static_cast<float>(i) / static_cast<float>(p.size() - 1));
            const float rb = glm::mix(r0, r1, static_cast<float>(i + 1) / static_cast<float>(p.size() - 1));
            for (int k = 0; k < sides; ++k) {
                auto dir = [&](int j) { const float a = kTau * static_cast<float>(j) / static_cast<float>(sides); return x * std::cos(a) + y * std::sin(a); };
                const glm::vec3 n0 = dir(k), n1 = dir(k + 1);
                Triangle({p[i] + n0 * ra, p[i] + n1 * ra, p[i + 1] + n1 * rb}, {n0, n1, n1}, {0, 0, 0});
                Triangle({p[i] + n0 * ra, p[i + 1] + n1 * rb, p[i + 1] + n0 * rb}, {n0, n1, n0}, {0, 0, 0});
            }
            if (i % 2 == 1) ++piece;
        }
        ++piece;
    }
    void Hoop(const glm::vec3& c, const glm::vec3& u, const glm::vec3& v, float r, float thick, float from = 0.0f, float to = kTau, int n = 20) {
        std::vector<glm::vec3> p;
        for (int i = 0; i <= n; ++i) {
            const float a = glm::mix(from, to, static_cast<float>(i) / static_cast<float>(n));
            p.push_back(c + (u * std::cos(a) + v * std::sin(a)) * r);
        }
        Tube(p, thick, thick);
    }
    /// Cutting blade from z0. `curve` bends the tip back; `taper` is the part that becomes the point.
    void Blade(float z0, float len, float w, float thick, float curve, float taper, float belly = 0.0f) {
        std::vector<Section> s;
        constexpr int n = 12;
        for (int i = 0; i <= n; ++i) {
            const float t = static_cast<float>(i) / n;
            const float point = t < 1.0f - taper ? 1.0f : std::pow(std::max((1.0f - t) / taper, 0.0f), 0.75f);
            const float width = w * point * (1.0f + belly * std::sin(t * 3.14159f));
            s.push_back({glm::vec3(curve * len * t * t, 0.0f, z0 + len * t), std::max(width, 0.0005f), std::max(thick * point, 0.0004f)});
        }
        Loft(s, 4);
    }
};

} // namespace

ExtraShape BuildExtraWeapon(const ExtraSettings& s) {
    ExtraShape out;
    Builder b{out};
    const float len = s.weaponLength, wid = s.weaponWidth, bend = -s.weaponCurve * 0.5f, detail = s.weaponDetail;
    const auto kind = static_cast<ExtraWeapon>(s.weapon);
    using P = ExtraPart;

    auto grip = [&](float z0, float z1, float r) {
        b.part = P::Grip;
        b.Rod(z0, z1, r * 0.92f, r);
        b.part = P::Accent;
        b.Ball({0, 0, z0 - r * 0.6f}, r * (1.25f + 0.7f * detail));
    };
    auto guard = [&](float z, float half, float h) {
        b.part = P::Accent;
        const float tilt = (detail - 0.5f) * 0.09f;
        b.Tube({{-half, 0, z + tilt}, {-half * 0.5f, 0, z + tilt * 0.25f}, {0, 0, z}, {half * 0.5f, 0, z + tilt * 0.25f}, {half, 0, z + tilt}}, h, h);
        if (detail > 0.6f) {
            b.Ball({-half, 0, z + tilt}, h * 1.5f);
            b.Ball({half, 0, z + tilt}, h * 1.5f);
        }
    };
    auto trail = [&](const glm::vec3& a, const glm::vec3& c) { out.trailBase = a; out.trailTip = c; };
    auto blade = [&](float z0, float l, float w, float thick, float curve, float taper, float belly = 0.0f) {
        b.part = P::Main;
        b.Blade(z0, l * len, w * wid, thick, curve + bend, taper, belly);
        trail({0, 0, z0 + l * len * 0.25f}, {(curve + bend) * l * len, 0, z0 + l * len});
    };
    auto shaft = [&](float z0, float z1, float r) {
        b.part = P::Grip;
        constexpr int n = 8;
        std::vector<Section> sec;
        for (int i = 0; i <= n; ++i) sec.push_back({{0, 0, glm::mix(z0, z1, static_cast<float>(i) / n)}, r, r});
        b.Loft(sec, 8);
    };

    switch (kind) {
    case ExtraWeapon::None:
        break;
    case ExtraWeapon::Sword:
        grip(-0.11f, 0.08f, 0.015f);
        guard(0.085f, 0.085f + 0.05f * detail, 0.010f);
        blade(0.09f, 0.82f, 0.024f, 0.0065f, 0.0f, 0.16f);
        break;
    case ExtraWeapon::Greatsword:
        grip(-0.24f, 0.10f, 0.017f);
        guard(0.11f, 0.13f + 0.06f * detail, 0.014f);
        blade(0.115f, 1.18f, 0.045f, 0.010f, 0.0f, 0.18f, 0.1f * detail);
        break;
    case ExtraWeapon::Dagger:
        grip(-0.06f, 0.06f, 0.014f);
        guard(0.065f, 0.045f, 0.008f);
        blade(0.07f, 0.28f, 0.018f, 0.005f, 0.0f, 0.4f);
        break;
    case ExtraWeapon::Katana:
        grip(-0.17f, 0.08f, 0.015f);
        b.part = P::Accent;
        b.Rod(0.082f, 0.090f, 0.040f, 0.040f, 12);
        blade(0.09f, 0.76f, 0.016f, 0.0055f, -0.09f, 0.09f);
        break;
    case ExtraWeapon::Rapier:
        grip(-0.09f, 0.06f, 0.013f);
        b.part = P::Accent;
        b.Rod(0.065f, 0.085f, 0.055f, 0.020f, 12);
        b.Hoop({0.0f, 0, 0.0f}, {1, 0, 0}, {0, 0, 1}, 0.085f, 0.006f, -1.4f, 1.1f, 12);
        blade(0.085f, 0.95f, 0.009f, 0.006f, 0.0f, 0.3f);
        break;
    case ExtraWeapon::Cutlass:
        grip(-0.08f, 0.07f, 0.015f);
        b.part = P::Accent;
        b.Hoop({0.0f, 0, 0.0f}, {1, 0, 0}, {0, 0, 1}, 0.085f, 0.009f, -1.5f, 1.3f, 12);
        blade(0.08f, 0.66f, 0.026f, 0.006f, -0.16f, 0.25f, 0.45f);
        break;
    case ExtraWeapon::Axe: {
        shaft(-0.22f * len, 0.56f * len, 0.016f);
        b.part = P::Main;
        const float z = 0.47f * len;
        for (int side = 0; side < (detail > 0.55f ? 2 : 1); ++side) {
            b.at = glm::mat4(glm::vec4(0, 0, 1, 0), glm::vec4(0, 1, 0, 0), glm::vec4(side ? -1.0f : 1.0f, 0, 0, 0), glm::vec4(0, 0, z, 1));
            b.Loft({{{0, 0, 0.0f}, 0.045f, 0.020f}, {{0, 0, 0.07f * wid}, 0.050f, 0.016f}, {{-0.02f, 0, 0.14f * wid}, 0.105f * wid, 0.008f}, {{-0.03f, 0, 0.18f * wid}, 0.135f * wid, 0.0012f}}, 4);
        }
        b.at = glm::mat4(1.0f);
        b.part = P::Accent;
        b.Rod(z + 0.06f, z + 0.11f, 0.020f, 0.006f);
        trail({0.05f, 0, z - 0.1f}, {0.18f * wid, 0, z + 0.1f});
        break;
    }
    case ExtraWeapon::Hammer: {
        shaft(-0.25f * len, 0.60f * len, 0.018f);
        const float z = 0.60f * len, h = 0.065f * wid;
        b.part = P::Main;
        b.Box({0, 0, z}, {0.12f * wid, h, h});
        b.part = P::Accent;
        b.Box({0.125f * wid, 0, z}, {0.018f, h * 1.18f, h * 1.18f});
        b.Box({-0.125f * wid, 0, z}, {0.018f, h * 1.18f, h * 1.18f});
        b.Box({0, 0, z}, {0.022f, h * 1.1f, h * 1.1f});
        trail({0.0f, 0, z - 0.15f}, {0.12f * wid, 0, z + 0.08f});
        break;
    }
    case ExtraWeapon::Spear:
        shaft(-0.75f * len, 0.85f * len, 0.014f);
        b.part = P::Accent;
        b.Rod(0.82f * len, 0.88f * len, 0.022f, 0.018f);
        b.part = P::Main;
        b.Blade(0.87f * len, 0.28f, 0.026f * wid, 0.008f, bend * 0.4f, 0.75f, 0.9f);
        trail({0, 0, 0.75f * len}, {0, 0, 0.87f * len + 0.28f});
        break;
    case ExtraWeapon::Scythe: {
        shaft(-0.70f * len, 0.80f * len, 0.016f);
        b.part = P::Main;
        const float z = 0.78f * len;
        b.at = glm::mat4(glm::vec4(0, 0, -1, 0), glm::vec4(0, 1, 0, 0), glm::vec4(1, 0, 0, 0), glm::vec4(0, 0, z, 1));
        b.Blade(0.0f, 0.62f * wid, 0.036f, 0.006f, 0.42f - bend, 0.85f);
        b.at = glm::mat4(1.0f);
        b.part = P::Accent;
        b.Ball({0, 0, z}, 0.030f);
        trail({0.15f, 0, z}, {0.62f * wid, 0, z - 0.25f * wid});
        break;
    }
    case ExtraWeapon::Staff: {
        shaft(-0.80f * len, 0.72f * len, 0.015f);
        const float z = 0.80f * len;
        b.part = P::Glow;
        b.Ball({0, 0, z}, 0.042f * wid);
        b.part = P::Accent;
        const int prongs = 2 + static_cast<int>(detail * 3.0f);
        for (int i = 0; i < prongs; ++i) {
            const float a = kTau * static_cast<float>(i) / static_cast<float>(prongs);
            const glm::vec3 d(std::cos(a), std::sin(a), 0);
            b.Tube({d * 0.012f + glm::vec3(0, 0, z - 0.09f), d * 0.060f * wid + glm::vec3(0, 0, z - 0.05f), d * 0.068f * wid + glm::vec3(0, 0, z + 0.02f), d * 0.035f * wid + glm::vec3(0, 0, z + 0.085f)}, 0.009f, 0.003f);
        }
        trail({0, 0, z - 0.25f}, {0, 0, z + 0.05f});
        break;
    }
    case ExtraWeapon::Wand:
        b.part = P::Grip;
        b.Rod(-0.07f, 0.06f, 0.013f, 0.011f);
        b.part = P::Accent;
        b.Ball({0, 0, 0.065f}, 0.015f);
        b.part = P::Main;
        b.Rod(0.065f, 0.34f * len, 0.009f * wid, 0.004f);
        b.part = P::Glow;
        b.Ball({0, 0, 0.35f * len}, 0.013f + 0.008f * detail);
        trail({0, 0, 0.20f * len}, {0, 0, 0.36f * len});
        break;
    case ExtraWeapon::Bow: {
        const float h = 0.62f * len;
        std::vector<glm::vec3> limb;
        for (int i = -10; i <= 10; ++i) {
            const float t = static_cast<float>(i) / 10.0f, a = std::abs(t);
            limb.push_back({-0.20f * a * a * (1.0f + s.weaponCurve) + 0.07f * std::pow(a, 6.0f), 0, t * h});
        }
        b.part = P::Main;
        b.Tube({limb.begin() + 10, limb.end()}, 0.016f * wid, 0.006f);
        b.Tube({limb.rbegin() + 10, limb.rend()}, 0.016f * wid, 0.006f);
        b.part = P::Grip;
        b.Rod(-0.06f, 0.06f, 0.019f, 0.019f);
        b.part = P::Accent;
        b.Ball(limb.front(), 0.011f);
        b.Ball(limb.back(), 0.011f);
        b.part = P::Arrow; // String and arrow: gone when it is shot
        b.Tube({limb.front(), {-0.46f, 0, 0.02f}, limb.back()}, 0.0022f, 0.0022f, 4);
        b.Tube({{-0.46f, 0, 0.02f}, {0.22f, 0, 0.02f}}, 0.005f, 0.005f);
        b.Tube({{0.22f, 0, 0.02f}, {0.30f, 0, 0.02f}}, 0.016f, 0.0005f);
        trail(limb.front(), limb.back());
        out.muzzle = {0.25f, 0, 0.02f};
        break;
    }
    case ExtraWeapon::Shield: { // Plate on the back of the hand (+Y)
        const float h = 0.40f * len, w = 0.27f * wid;
        constexpr int n = 24;
        auto rim = [&](int i, float k) {
            const float a = kTau * static_cast<float>(i) / n;
            glm::vec2 p(std::cos(a), std::sin(a));
            if (detail > 0.35f && p.y < 0.0f) p.x *= 1.0f - 0.75f * std::pow(-p.y, 1.8f); // Pointed below
            if (detail > 0.35f && p.y > 0.0f) p = p / std::max(std::abs(p.x), std::abs(p.y)) * glm::vec2(1.0f, 0.82f);
            const float bulge = 0.09f * (1.0f - k * k);
            return glm::vec3(p.x * w * k, 0.06f + bulge, p.y * h * k);
        };
        for (int i = 0; i < n; ++i) {
            for (int r = 0; r < 3; ++r) {
                const float k0 = static_cast<float>(r) / 3.0f, k1 = static_cast<float>(r + 1) / 3.0f;
                b.part = P::Main;
                b.piece = static_cast<uint16_t>(i / 4 * 3 + r);
                b.Face(rim(i, k0), rim(i + 1, k1), rim(i, k1), 0, r == 2 ? 1.0f : 0.0f, r == 2 ? 1.0f : 0.0f);
                b.Face(rim(i, k0), rim(i + 1, k0), rim(i + 1, k1), 0, 0, r == 2 ? 1.0f : 0.0f);
            }
        }
        std::vector<glm::vec3> edge;
        for (int i = 0; i <= n; ++i) edge.push_back(rim(i, 1.0f));
        b.part = P::Accent;
        b.Tube(edge, 0.012f, 0.012f);
        trail({0, 0.1f, -h * 0.6f}, {0, 0.1f, h * 0.6f});
        break;
    }
    case ExtraWeapon::EnergySaber: {
        b.part = P::Grip;
        b.Rod(-0.13f, 0.10f, 0.017f, 0.017f, 10);
        b.part = P::Accent;
        b.Rod(0.085f, 0.115f, 0.022f, 0.020f, 10);
        b.Rod(-0.14f, -0.12f, 0.021f, 0.021f, 10);
        b.part = P::Glow;
        std::vector<Section> sec;
        for (int i = 0; i <= 8; ++i) {
            const float t = static_cast<float>(i) / 8.0f;
            sec.push_back({{bend * len * t * t * 0.6f, 0, 0.11f + 0.92f * len * t}, 0.014f * wid * (t > 0.95f ? 0.3f : 1.0f), 0.014f * wid * (t > 0.95f ? 0.3f : 1.0f)});
        }
        b.Loft(sec, 10);
        trail({0, 0, 0.25f}, {bend * len * 0.6f, 0, 0.11f + 0.92f * len});
        break;
    }
    case ExtraWeapon::Pistol: // Z: barrel, X: up
    case ExtraWeapon::Rifle: {
        out.alongArm = true;
        const bool rifle = kind == ExtraWeapon::Rifle;
        const float l = (rifle ? 0.62f : 0.17f) * len;
        b.part = P::Grip;
        b.at = glm::translate(glm::mat4(1.0f), {-0.045f, 0, -0.005f});
        b.Box({0, 0, 0}, {0.050f, 0.014f, 0.019f});
        b.at = glm::mat4(1.0f);
        if (rifle) b.Box({0.005f, 0, -0.20f}, {0.035f, 0.016f, 0.12f});
        b.part = P::Main;
        b.Box({0.022f, 0, l * 0.5f - 0.05f}, {0.020f * wid, 0.016f * wid, l * 0.5f + 0.02f});
        b.part = P::Accent;
        b.at = glm::translate(glm::mat4(1.0f), {0.026f, 0, 0});
        b.Rod(l - 0.04f, l + (rifle ? 0.20f : 0.05f), 0.010f, 0.010f);
        if (rifle && detail > 0.3f) {
            b.at = glm::translate(glm::mat4(1.0f), {0.065f, 0, 0});
            b.Rod(0.0f, 0.18f, 0.018f, 0.018f);
        }
        b.at = glm::mat4(1.0f);
        b.part = P::Glow;
        b.Box({0.022f, 0.017f * wid, l * 0.5f}, {0.003f, 0.002f, l * 0.25f});
        out.muzzle = {0.026f, 0, l + (rifle ? 0.22f : 0.07f)};
        trail({0.02f, 0, 0}, out.muzzle);
        break;
    }
    case ExtraWeapon::Claws:
        out.alongArm = true;
        b.part = P::Grip;
        b.Box({0, 0, 0.05f}, {0.016f, 0.045f, 0.014f});
        b.part = P::Main;
        for (int i = -1; i <= 1; ++i) {
            b.at = glm::translate(glm::mat4(1.0f), {0.0f, 0.032f * static_cast<float>(i), 0});
            b.Blade(0.06f, 0.30f * len, 0.012f * wid, 0.004f, -0.15f + bend, 0.8f);
        }
        b.at = glm::mat4(1.0f);
        trail({0, 0, 0.12f}, {0, 0, 0.06f + 0.30f * len});
        break;
    case ExtraWeapon::Fan: {
        const int ribs = 9;
        const float r = 0.30f * len, open = 1.15f * wid;
        for (int i = 0; i < ribs; ++i) {
            const float a0 = -open + 2.0f * open * static_cast<float>(i) / ribs, a1 = -open + 2.0f * open * static_cast<float>(i + 1) / ribs;
            auto p = [&](float a, float k, float y) { return glm::vec3(std::sin(a) * r * k, y, std::cos(a) * r * k); };
            b.part = i % 2 ? P::Main : P::Accent;
            const float y = i % 2 ? 0.004f : -0.004f;
            b.Face(p(a0, 0.35f, -y), p(a0, 1.0f, -y), p(a1, 1.0f, y), 0, 1, 1);
            b.Face(p(a0, 0.35f, -y), p(a1, 1.0f, y), p(a1, 0.35f, y), 0, 1, 0);
            b.part = P::Grip;
            b.Tube({p(a0, 0.0f, 0), p(a0, 1.04f, 0)}, 0.005f, 0.003f, 4);
        }
        trail({0, 0, r * 0.35f}, {0, 0, r});
        break;
    }
    case ExtraWeapon::Umbrella:
        shaft(-0.05f, 0.80f * len, 0.007f);
        b.part = P::Grip;
        b.Hoop({0.035f, 0, -0.07f}, {1, 0, 0}, {0, 0, 1}, 0.035f, 0.010f, 3.14159f, kTau, 10);
        b.Rod(-0.07f, 0.06f, 0.010f, 0.010f);
        b.part = P::Main;
        b.Loft({{{0, 0, 0.14f}, 0.030f * wid, 0.030f * wid}, {{0, 0, 0.24f * len}, 0.048f * wid, 0.048f * wid}, {{0, 0, 0.50f * len}, 0.034f * wid, 0.034f * wid}, {{0, 0, 0.74f * len}, 0.008f, 0.008f}}, 8);
        b.part = P::Accent;
        b.Rod(0.16f, 0.18f, 0.040f * wid, 0.040f * wid, 10);
        trail({0, 0, 0.3f * len}, {0, 0, 0.80f * len});
        break;
    case ExtraWeapon::MusicBlade: { // Five lines of a stave that meet at the point, with its notes
        const float l = 0.92f * len;
        grip(-0.11f, 0.07f, 0.013f);
        b.part = P::Accent;
        b.Hoop({0, 0, 0.11f}, {1, 0, 0}, {0, 0, 1}, 0.040f, 0.007f, 0.0f, kTau, 16);
        b.Hoop({0, 0, 0.16f}, {1, 0, 0}, {0, 0, 1}, 0.022f, 0.006f, -1.5f, 3.6f, 12);
        auto line = [&](int i, float t) {
            const float open = std::sin(std::min(t * 5.0f, 1.0f) * 1.5708f) * (t > 0.7f ? (1.0f - t) / 0.3f : 1.0f);
            return glm::vec3(static_cast<float>(i) * 0.017f * wid * open + bend * l * t * t, 0, 0.13f + l * t);
        };
        for (int i = -2; i <= 2; ++i) {
            b.part = P::Main;
            std::vector<glm::vec3> p;
            for (int k = 0; k <= 12; ++k) p.push_back(line(i, static_cast<float>(k) / 12.0f));
            b.Tube(p, 0.0035f, 0.0030f, 4);
        }
        const int notes = 3 + static_cast<int>(detail * 4.0f);
        for (int i = 0; i < notes; ++i) {
            const float t = 0.14f + 0.6f * static_cast<float>(i) / static_cast<float>(notes);
            const glm::vec3 c = line((i * 3 + s.seed) % 5 - 2, t);
            b.part = P::Glow;
            b.Ball(c, 0.014f);
            b.Tube({c + glm::vec3(0.012f, 0, 0), c + glm::vec3(0.075f, 0, 0.01f)}, 0.0030f, 0.0030f, 4);
        }
        trail({0, 0, 0.13f + l * 0.15f}, {bend * l, 0, 0.13f + l});
        break;
    }
    case ExtraWeapon::Orb:
        b.part = P::Glow;
        b.Ball({0.06f, 0, 0.16f}, 0.060f * wid);
        b.part = P::Accent;
        b.Hoop({0.06f, 0, 0.16f}, glm::normalize(glm::vec3(1, 0, 0.3f)), {0, 1, 0}, 0.095f * wid, 0.004f);
        b.Hoop({0.06f, 0, 0.16f}, glm::normalize(glm::vec3(0.3f, 0, -1)), {0, 1, 0}, 0.110f * wid, 0.003f);
        trail({0.06f, 0, 0.11f}, {0.06f, 0, 0.22f});
        out.muzzle = {0.2f, 0, 0.16f};
        break;
    case ExtraWeapon::Cane:
        shaft(0.0f, 0.82f * len, 0.010f * wid);
        b.part = P::Accent;
        b.Ball({0, 0, -0.065f}, 0.024f + 0.008f * detail);
        b.Rod(-0.05f, 0.0f, 0.014f, 0.011f);
        b.part = P::Main;
        b.Rod(0.78f * len, 0.84f * len, 0.012f * wid, 0.007f);
        trail({0, 0, 0.4f * len}, {0, 0, 0.84f * len});
        break;
    }
    if (kind != ExtraWeapon::Bow && kind != ExtraWeapon::Pistol && kind != ExtraWeapon::Rifle && kind != ExtraWeapon::Orb) out.muzzle = out.trailTip;
    out.zMin = 1e9f;
    out.zMax = -1e9f;
    for (const auto& v : out.verts) {
        out.zMin = std::min(out.zMin, v.pos.z);
        out.zMax = std::max(out.zMax, v.pos.z);
    }
    return out;
}

ExtraShape BuildExtraOrnament(const ExtraSettings& s) {
    ExtraShape out;
    Builder b{out};
    using P = ExtraPart;
    switch (static_cast<ExtraOrnament>(s.ornament)) {
    case ExtraOrnament::None:
        break;
    case ExtraOrnament::Wings: // Feathers of each wing from its shoulder; negative X is the right one
        for (int side = -1; side <= 1; side += 2) {
            const float k = static_cast<float>(side);
            for (int row = 0; row < 2; ++row) {
                for (int i = 0; i < 11 - row * 2; ++i) {
                    const float t = static_cast<float>(i) / 10.0f;
                    const float a = glm::mix(0.35f, 2.05f, t); // From above to below
                    const glm::vec3 root(k * (0.10f + 0.34f * std::sin(t * 2.2f + 0.5f) * (1.0f - t * 0.6f)), 0.02f + 0.03f * t + 0.015f * static_cast<float>(row), 0.16f - 0.30f * t);
                    const glm::vec3 z = glm::normalize(glm::vec3(k * std::sin(a), 0.22f, std::cos(a)));
                    const glm::vec3 x = glm::normalize(glm::cross(glm::vec3(0, 1, 0), z)), y = glm::cross(z, x);
                    b.at = glm::mat4(glm::vec4(x, 0), glm::vec4(y, 0), glm::vec4(z, 0), glm::vec4(root, 1));
                    b.part = row ? P::Accent : P::Main;
                    b.Blade(0.0f, (row ? 0.30f : 0.66f) * (1.0f - 0.45f * t), 0.062f, 0.004f, 0.10f * k, 0.28f, 0.3f);
                }
            }
        }
        break;
    case ExtraOrnament::Halo:
        b.part = P::Glow;
        b.Hoop({0, 0.15f, 1.75f}, {1, 0, 0}, {0, 1, 0}, 0.85f, 0.055f, 0.0f, kTau, 32);
        break;
    case ExtraOrnament::Crown: {
        const int points = 6 + static_cast<int>(s.weaponDetail * 4.0f);
        b.part = P::Main;
        b.Hoop({0, 0, 0.66f}, {1, 0, 0}, {0, 1, 0}, 1.0f, 0.07f, 0.0f, kTau, 28);
        for (int i = 0; i < points; ++i) {
            const float a = kTau * static_cast<float>(i) / static_cast<float>(points);
            const glm::vec3 d(std::cos(a), std::sin(a), 0);
            b.part = P::Main;
            b.Tube({d * 1.0f + glm::vec3(0, 0, 0.66f), d * 1.08f + glm::vec3(0, 0, 1.25f)}, 0.11f, 0.015f, 6);
            b.part = P::Glow;
            b.Ball(d * 1.09f + glm::vec3(0, 0, 1.30f), 0.06f);
        }
        break;
    }
    case ExtraOrnament::Horns:
        b.part = P::Main;
        for (int side = -1; side <= 1; side += 2) {
            const float k = static_cast<float>(side);
            b.Tube({{k * 0.50f, -0.1f, 0.70f}, {k * 0.85f, -0.05f, 0.95f}, {k * 1.12f, -0.1f, 1.30f}, {k * 1.15f, -0.25f, 1.70f}, {k * 0.98f, -0.42f, 2.05f}}, 0.17f, 0.01f, 8);
        }
        break;
    case ExtraOrnament::Visor:
        b.part = P::Glow;
        for (int i = 0; i < 12; ++i) {
            auto p = [](int j, float z) {
                const float a = -1.25f + 2.5f * static_cast<float>(j) / 12.0f;
                return glm::vec3(std::sin(a) * 1.10f, -std::cos(a) * 1.14f, z);
            };
            b.Face(p(i, -0.42f), p(i + 1, -0.42f), p(i + 1, -0.12f), 1, 1, 1);
            b.Face(p(i, -0.42f), p(i + 1, -0.12f), p(i, -0.12f), 1, 1, 1);
        }
        break;
    case ExtraOrnament::Thrusters:
        for (int side = -1; side <= 1; side += 2) {
            b.at = glm::translate(glm::mat4(1.0f), {0.09f * static_cast<float>(side), 0.07f, 0});
            b.part = P::Main;
            b.Loft({{{0, 0, -0.16f}, 0.050f, 0.050f}, {{0, 0, -0.12f}, 0.040f, 0.040f}, {{0, 0, 0.10f}, 0.055f, 0.055f}, {{0, 0, 0.20f}, 0.015f, 0.015f}}, 10);
            b.part = P::Glow;
            b.Rod(-0.165f, -0.155f, 0.040f, 0.040f, 10);
        }
        b.at = glm::mat4(1.0f);
        b.part = P::Accent;
        b.Box({0, 0.05f, 0.02f}, {0.10f, 0.02f, 0.06f});
        break;
    }
    return out;
}

// ---------------------------------------------------------------------------------------------- Symbols

namespace {

using V2 = glm::vec2;

/// Signed distance from one point to a drawing made of strokes and shapes.
struct Pen {
    V2 p;
    float d = 10.0f;

    static float Seg(V2 p, V2 a, V2 b) {
        const V2 pa = p - a, ba = b - a;
        return glm::length(pa - ba * std::clamp(glm::dot(pa, ba) / std::max(glm::dot(ba, ba), 1e-8f), 0.0f, 1.0f));
    }
    static float PolyD(V2 p, const std::vector<V2>& v) {
        float d = 1e9f, sign = 1.0f;
        for (size_t i = 0, j = v.size() - 1; i < v.size(); j = i++) {
            d = std::min(d, Seg(p, v[i], v[j]));
            const bool a = p.y >= v[i].y, b = p.y < v[j].y, c = (v[j].x - v[i].x) * (p.y - v[i].y) > (v[j].y - v[i].y) * (p.x - v[i].x);
            if ((a && b && c) || (!a && !b && !c)) sign = -sign;
        }
        return sign * d;
    }
    static float LensD(V2 p, V2 c, float half, float width, float angle) {
        const V2 q = p - c;
        const V2 r(q.x * std::cos(angle) + q.y * std::sin(angle), -q.x * std::sin(angle) + q.y * std::cos(angle));
        const float radius = (half * half + width * width) / (2.0f * width), off = radius - width;
        return std::max(glm::length(r - V2(0, off)), glm::length(r + V2(0, off))) - radius;
    }
    /// One of `n` equal slices around the centre, turned upwards.
    V2 Fold(int n) const {
        const float slice = kTau / static_cast<float>(n), a = std::atan2(p.x, p.y);
        const float r = glm::length(p), t = a - std::round(a / slice) * slice;
        return {std::sin(t) * r, std::cos(t) * r};
    }
    void Add(float v) { d = std::min(d, v); }
    void Cut(float v) { d = std::max(d, -v); }
    void Line(V2 a, V2 b, float r) { Add(Seg(p, a, b) - r); }
    void Path(const std::vector<V2>& v, float r) {
        for (size_t i = 0; i + 1 < v.size(); ++i) Line(v[i], v[i + 1], r);
    }
    void Curve(const std::vector<V2>& v, float r) {
        for (size_t i = 0; i + 1 < v.size(); ++i) {
            const V2 a = v[i ? i - 1 : 0], b = v[i], c = v[i + 1], e = v[std::min(i + 2, v.size() - 1)];
            V2 last = b;
            for (int k = 1; k <= 4; ++k) {
                const float t = static_cast<float>(k) / 4.0f;
                const V2 q = 0.5f * (2.0f * b + (c - a) * t + (2.0f * a - 5.0f * b + 4.0f * c - e) * t * t + (3.0f * b - a - 3.0f * c + e) * t * t * t);
                Line(last, q, r);
                last = q;
            }
        }
    }
    void Disc(V2 c, float r) { Add(glm::length(p - c) - r); }
    void Ring(V2 c, float r, float w) { Add(std::abs(glm::length(p - c) - r) - w); }
    void Poly(const std::vector<V2>& v) { Add(PolyD(p, v)); }
};

std::vector<V2> StarPoints(int n, float outer, float inner) {
    std::vector<V2> v;
    for (int i = 0; i < n * 2; ++i) {
        const float a = kTau * static_cast<float>(i) / static_cast<float>(n * 2), r = i % 2 ? inner : outer;
        v.push_back({std::sin(a) * r, std::cos(a) * r});
    }
    return v;
}

void Draw(ExtraSymbol id, Pen& g) {
    const V2 p = g.p;
    using S = ExtraSymbol;
    switch (id) {
    case S::Dot: g.Disc({0, 0}, 0.26f); break;
    case S::Spark: g.Poly(StarPoints(4, 0.66f, 0.11f)); break;
    case S::Star: g.Poly(StarPoints(5, 0.64f, 0.27f)); break;
    case S::Ring: g.Ring({0, 0}, 0.50f, 0.06f); break;
    case S::Quarter:
        g.Add(Pen::LensD(p, {-0.08f, -0.42f}, 0.24f, 0.16f, 0.4f));
        g.Line({0.11f, -0.34f}, {0.11f, 0.62f}, 0.035f);
        break;
    case S::Eighth:
        g.Add(Pen::LensD(p, {-0.16f, -0.42f}, 0.24f, 0.16f, 0.4f));
        g.Line({0.03f, -0.34f}, {0.03f, 0.62f}, 0.035f);
        g.Curve({{0.03f, 0.58f}, {0.12f, 0.36f}, {0.32f, 0.16f}, {0.24f, -0.10f}}, 0.05f);
        break;
    case S::Beamed:
        g.Add(Pen::LensD(p, {-0.42f, -0.46f}, 0.22f, 0.15f, 0.4f));
        g.Add(Pen::LensD(p, {0.26f, -0.34f}, 0.22f, 0.15f, 0.4f));
        g.Line({-0.25f, -0.4f}, {-0.25f, 0.42f}, 0.035f);
        g.Line({0.43f, -0.28f}, {0.43f, 0.54f}, 0.035f);
        g.Line({-0.25f, 0.42f}, {0.43f, 0.54f}, 0.075f);
        break;
    case S::Clef:
        g.Curve({{0.02f, -0.08f}, {0.13f, -0.14f}, {0.12f, -0.28f}, {-0.02f, -0.34f}, {-0.18f, -0.28f}, {-0.25f, -0.12f}, {-0.18f, 0.06f}, {0.0f, 0.22f},
                 {0.12f, 0.38f}, {0.12f, 0.56f}, {0.04f, 0.66f}, {-0.05f, 0.54f}, {-0.04f, 0.34f}, {0.03f, -0.1f}, {0.09f, -0.46f}, {0.03f, -0.60f}, {-0.10f, -0.60f}}, 0.032f);
        g.Curve({{0.02f, -0.08f}, {-0.08f, -0.12f}, {-0.08f, -0.22f}}, 0.032f);
        g.Disc({-0.12f, -0.55f}, 0.07f);
        break;
    case S::RuneA: g.Path({{-0.15f, -0.6f}, {-0.15f, 0.6f}, {0.25f, 0.25f}, {-0.15f, 0.0f}, {0.3f, -0.5f}}, 0.055f); break;
    case S::RuneB:
        g.Path({{0, -0.62f}, {0, -0.2f}, {-0.35f, 0.2f}, {0, 0.6f}, {0.35f, 0.2f}, {0, -0.2f}}, 0.055f);
        g.Disc({0, 0.2f}, 0.08f);
        break;
    case S::RuneC:
        g.Line({0, -0.62f}, {0, 0.62f}, 0.055f);
        g.Path({{-0.38f, 0.5f}, {0, 0.1f}, {0.38f, 0.5f}}, 0.055f);
        g.Path({{-0.3f, -0.45f}, {0, -0.15f}, {0.3f, -0.45f}}, 0.055f);
        break;
    case S::Feather:
        g.Add(Pen::LensD(p, {0.03f, 0.08f}, 0.58f, 0.17f, 1.25f));
        g.Cut(Pen::Seg(p, {-0.02f, 0.05f}, {0.14f, -0.16f}) - 0.018f);
        g.Cut(Pen::Seg(p, {0.10f, 0.22f}, {0.28f, 0.06f}) - 0.018f);
        g.Cut(Pen::Seg(p, {0.02f, 0.08f}, {-0.16f, 0.12f}) - 0.016f);
        g.Line({-0.28f, -0.62f}, {0.16f, 0.45f}, 0.022f);
        break;
    case S::Petal:
        g.Add(Pen::LensD(p, {0, 0}, 0.60f, 0.28f, 1.35f));
        g.Cut(Pen::PolyD(p, {{0.04f, 0.44f}, {0.0f, 0.8f}, {0.3f, 0.75f}}));
        break;
    case S::Leaf:
        g.Add(Pen::LensD(p, {0, 0.05f}, 0.58f, 0.25f, 1.0f));
        g.Cut(Pen::Seg(p, {-0.24f, -0.34f}, {0.22f, 0.38f}) - 0.018f);
        g.Line({-0.42f, -0.62f}, {-0.26f, -0.36f}, 0.028f);
        break;
    case S::Snow: {
        const V2 q = g.Fold(6);
        g.Add(Pen::Seg(q, {0, 0}, {0, 0.62f}) - 0.035f);
        g.Add(Pen::Seg({std::abs(q.x), q.y}, {0, 0.34f}, {0.15f, 0.50f}) - 0.03f);
        break;
    }
    case S::Flame:
        g.Disc({0, -0.26f}, 0.32f);
        g.Poly({{-0.315f, -0.22f}, {-0.24f, 0.10f}, {-0.02f, 0.30f}, {0.02f, 0.66f}, {0.22f, 0.32f}, {0.18f, 0.14f}, {0.315f, -0.20f}});
        g.Cut(Pen::PolyD(p, {{-0.13f, -0.38f}, {0.0f, 0.02f}, {0.13f, -0.38f}, {0.0f, -0.5f}}));
        break;
    case S::Drop:
        g.Disc({0, -0.22f}, 0.30f);
        g.Poly({{-0.29f, -0.14f}, {0, 0.62f}, {0.29f, -0.14f}});
        break;
    case S::Skull:
        g.Disc({0, 0.14f}, 0.44f);
        g.Poly({{-0.24f, -0.1f}, {0.24f, -0.1f}, {0.22f, -0.52f}, {-0.22f, -0.52f}});
        g.Cut(glm::length(p - V2(-0.18f, 0.06f)) - 0.12f);
        g.Cut(glm::length(p - V2(0.18f, 0.06f)) - 0.12f);
        g.Cut(Pen::Seg(p, {-0.08f, -0.36f}, {-0.08f, -0.6f}) - 0.018f);
        g.Cut(Pen::Seg(p, {0.08f, -0.36f}, {0.08f, -0.6f}) - 0.018f);
        break;
    case S::Bat: {
        const V2 q(std::abs(p.x), p.y);
        g.Add(Pen::PolyD(q, {{0, 0.12f}, {0.07f, 0.26f}, {0.10f, 0.12f}, {0.30f, 0.30f}, {0.66f, 0.18f}, {0.52f, -0.04f}, {0.40f, -0.02f}, {0.30f, -0.20f}, {0.16f, -0.10f}, {0, -0.30f}}));
        break;
    }
    case S::Heart: {
        const V2 q(std::abs(p.x), p.y);
        g.Add(glm::length(q - V2(0.25f, 0.20f)) - 0.29f);
        g.Add(Pen::PolyD(q, {{-0.1f, 0.3f}, {0.2f, 0.3f}, {0.51f, 0.06f}, {0.0f, -0.56f}, {-0.1f, -0.5f}}));
        break;
    }
    case S::Coin:
        g.Disc({0, 0}, 0.54f);
        g.Cut(std::abs(glm::length(p) - 0.40f) - 0.028f);
        g.Cut(Pen::Seg(p, {0, -0.16f}, {0, 0.16f}) - 0.06f);
        break;
    case S::Spade: {
        const V2 q(std::abs(p.x), p.y);
        g.Add(glm::length(q - V2(0.23f, -0.10f)) - 0.26f);
        g.Add(Pen::PolyD(q, {{-0.1f, 0.5f}, {0, 0.62f}, {0.46f, 0.02f}, {0.2f, -0.16f}, {-0.1f, -0.16f}}));
        g.Add(Pen::PolyD(q, {{-0.1f, -0.1f}, {0.03f, -0.1f}, {0.17f, -0.58f}, {-0.1f, -0.58f}}));
        break;
    }
    case S::Diamond:
        g.Poly({{0, 0.62f}, {0.42f, 0}, {0, -0.62f}, {-0.42f, 0}});
        g.Cut(Pen::Seg(p, {-0.5f, 0.0f}, {0.5f, 0.0f}) - 0.015f);
        g.Cut(Pen::Seg(p, {-0.12f, 0.0f}, {0.0f, 0.7f}) - 0.012f);
        break;
    case S::Hexagon: g.Add(std::abs(g.Fold(6).y - 0.48f) - 0.05f); break;
    case S::Pixel: g.Add(std::max(std::abs(p.x), std::abs(p.y)) - 0.36f); break;
    case S::Zero: g.Add(std::abs(glm::length(p * V2(1.0f, 0.62f)) - 0.32f) - 0.06f); break;
    case S::One:
        g.Line({0.05f, -0.5f}, {0.05f, 0.52f}, 0.06f);
        g.Line({0.05f, 0.52f}, {-0.16f, 0.32f}, 0.06f);
        break;
    case S::Gear: {
        const V2 q = g.Fold(8);
        g.Disc({0, 0}, 0.44f);
        g.Add(std::max(std::abs(q.x) - 0.095f, std::abs(q.y - 0.44f) - 0.14f));
        g.Cut(glm::length(p) - 0.17f);
        break;
    }
    case S::Moon:
        g.Disc({0, 0}, 0.55f);
        g.Cut(glm::length(p - V2(0.26f, 0.14f)) - 0.46f);
        break;
    case S::Sun: {
        const V2 q = g.Fold(8);
        g.Disc({0, 0}, 0.28f);
        g.Add(Pen::PolyD(q, {{-0.08f, 0.36f}, {0, 0.66f}, {0.08f, 0.36f}}));
        break;
    }
    case S::Smoke:
        g.Disc({-0.16f, -0.08f}, 0.30f);
        g.Disc({0.18f, -0.04f}, 0.28f);
        g.Disc({0.0f, 0.18f}, 0.28f);
        break;
    case S::Bolt: g.Poly({{0.12f, 0.66f}, {-0.30f, -0.06f}, {-0.02f, -0.06f}, {-0.14f, -0.66f}, {0.30f, 0.12f}, {0.03f, 0.12f}}); break;
    case S::Cross:
        g.Line({0, -0.5f}, {0, 0.5f}, 0.09f);
        g.Line({-0.36f, 0.14f}, {0.36f, 0.14f}, 0.09f);
        break;
    case S::Target: {
        const V2 q = g.Fold(4);
        g.Ring({0, 0}, 0.42f, 0.035f);
        g.Add(Pen::Seg(q, {0, 0.30f}, {0, 0.62f}) - 0.03f);
        g.Disc({0, 0}, 0.06f);
        break;
    }
    case S::Triangle: g.Add(std::abs(g.Fold(3).y - 0.30f) - 0.045f); break;
    case S::Bubble:
        g.Ring({0, 0}, 0.50f, 0.035f);
        g.Curve({{-0.32f, 0.10f}, {-0.24f, 0.26f}, {-0.08f, 0.34f}}, 0.035f);
        break;
    case S::Flower: {
        const V2 q = g.Fold(5);
        g.Add(glm::length((q - V2(0, 0.36f)) * V2(1.15f, 1.0f)) - 0.25f);
        g.Cut(glm::length(p) - 0.16f);
        g.Disc({0, 0}, 0.10f);
        break;
    }
    case S::Anchor:
        g.Ring({0, 0.48f}, 0.11f, 0.035f);
        g.Line({0, 0.36f}, {0, -0.55f}, 0.05f);
        g.Line({-0.22f, 0.2f}, {0.22f, 0.2f}, 0.045f);
        g.Curve({{-0.46f, -0.16f}, {-0.36f, -0.42f}, {0, -0.58f}, {0.36f, -0.42f}, {0.46f, -0.16f}}, 0.05f);
        break;
    case S::Wave:
        g.Curve({{-0.6f, 0.02f}, {-0.36f, 0.2f}, {-0.12f, 0.02f}, {0.12f, -0.06f}, {0.36f, 0.14f}, {0.6f, 0.02f}}, 0.05f);
        g.Curve({{-0.5f, -0.26f}, {-0.28f, -0.1f}, {-0.04f, -0.26f}, {0.2f, -0.32f}, {0.46f, -0.16f}}, 0.045f);
        break;
    case S::Footprint:
        g.Add(glm::length((p - V2(0, 0.22f)) * V2(1.45f, 1.0f)) - 0.36f);
        g.Add(glm::length((p - V2(0, -0.44f)) * V2(1.1f, 1.0f)) - 0.17f);
        g.Cut(std::abs(p.y - 0.10f) - 0.018f);
        g.Cut(std::abs(p.y - 0.28f) - 0.018f);
        break;
    case S::Eye:
        g.Add(std::abs(Pen::LensD(p, {0, 0}, 0.60f, 0.32f, 0.0f)) - 0.04f);
        g.Disc({0, 0}, 0.16f);
        break;
    case S::Crack:
        g.Path({{0, 0}, {0.18f, 0.26f}, {0.10f, 0.42f}, {0.26f, 0.62f}}, 0.035f);
        g.Path({{0, 0}, {-0.30f, 0.14f}, {-0.42f, 0.06f}, {-0.64f, 0.20f}}, 0.035f);
        g.Path({{0, 0}, {-0.10f, -0.30f}, {0.04f, -0.42f}, {-0.06f, -0.64f}}, 0.035f);
        g.Path({{0, 0}, {0.34f, -0.12f}, {0.44f, -0.30f}, {0.62f, -0.30f}}, 0.030f);
        break;
    case S::Ghost:
        g.Disc({0, 0.18f}, 0.40f);
        g.Poly({{-0.40f, 0.18f}, {0.40f, 0.18f}, {0.40f, -0.55f}, {0.26f, -0.38f}, {0.13f, -0.55f}, {0, -0.38f}, {-0.13f, -0.55f}, {-0.26f, -0.38f}, {-0.40f, -0.55f}});
        g.Cut(glm::length(p - V2(-0.14f, 0.18f)) - 0.08f);
        g.Cut(glm::length(p - V2(0.14f, 0.18f)) - 0.08f);
        break;
    case S::Crown:
        g.Poly({{-0.48f, -0.36f}, {-0.58f, 0.32f}, {-0.26f, 0.02f}, {0, 0.46f}, {0.26f, 0.02f}, {0.58f, 0.32f}, {0.48f, -0.36f}});
        g.Cut(std::abs(p.y + 0.22f) - 0.02f);
        break;
    case S::Butterfly: {
        const V2 q(std::abs(p.x), p.y);
        g.Add(Pen::LensD(q, {0.30f, 0.24f}, 0.36f, 0.22f, 0.8f));
        g.Add(Pen::LensD(q, {0.22f, -0.20f}, 0.26f, 0.17f, -0.8f));
        g.Line({0, -0.28f}, {0, 0.2f}, 0.04f);
        g.Add(Pen::Seg(q, {0, 0.2f}, {0.12f, 0.46f}) - 0.018f);
        break;
    }
    case S::Crescent:
        g.Disc({0, -0.10f}, 0.64f);
        g.Cut(glm::length(p - V2(0, -0.36f)) - 0.66f);
        break;
    case S::Arrow:
        g.Line({0, -0.6f}, {0, 0.4f}, 0.04f);
        g.Poly({{-0.17f, 0.28f}, {0, 0.66f}, {0.17f, 0.28f}});
        break;
    case S::Splat:
        g.Disc({0, 0}, 0.34f);
        g.Disc({0.36f, 0.22f}, 0.13f);
        g.Disc({-0.38f, 0.10f}, 0.15f);
        g.Disc({-0.12f, 0.46f}, 0.10f);
        g.Disc({0.14f, -0.44f}, 0.12f);
        g.Disc({-0.42f, -0.36f}, 0.07f);
        g.Disc({0.50f, -0.22f}, 0.06f);
        break;
    }
}

} // namespace

std::vector<uint8_t> BuildExtraSymbolAtlas(int cell) {
    const int w = cell * 8, h = cell * 6;
    std::vector<uint8_t> px(static_cast<size_t>(w) * h);
    for (int id = 0; id < kExtraSymbolCount; ++id) {
        for (int y = 0; y < cell; ++y) {
            for (int x = 0; x < cell; ++x) {
                Pen g{(V2(static_cast<float>(x), static_cast<float>(y)) + 0.5f) / static_cast<float>(cell) * 2.0f - 1.0f};
                Draw(static_cast<ExtraSymbol>(id), g);
                px[static_cast<size_t>(id / 8 * cell + y) * w + id % 8 * cell + x] = static_cast<uint8_t>(std::clamp(0.5f - g.d / 0.6f, 0.0f, 1.0f) * 255.0f + 0.5f);
            }
        }
    }
    return px;
}

} // namespace oge
