#pragma once

// Small deterministic noise toolbox used by the procedural generators.

#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>

namespace oge::procgen {

inline uint32_t Hash(int32_t x, int32_t y, uint32_t seed) {
    uint32_t h = seed * 0x9E3779B1u + static_cast<uint32_t>(x) * 0x85EBCA77u + static_cast<uint32_t>(y) * 0xC2B2AE3Du;
    h ^= h >> 15; h *= 0x2C1B3C6Du;
    h ^= h >> 12; h *= 0x297A2D39u;
    h ^= h >> 15;
    return h;
}

inline float Hash01(int32_t x, int32_t y, uint32_t seed) {
    return static_cast<float>(Hash(x, y, seed) >> 8) * (1.0f / 16777216.0f);
}

struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed ? seed : 1u) {}
    uint32_t Next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float F() { return static_cast<float>(Next() >> 8) * (1.0f / 16777216.0f); }
    float Range(float a, float b) { return a + (b - a) * F(); }
    int Int(int n) { return static_cast<int>(Next() % static_cast<uint32_t>(n)); }
};

inline float Saturate(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
inline float Smooth(float a, float b, float v) {
    const float t = Saturate((v - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }

/// Gradient noise in about [-1, 1] with its derivative (x = value, yz = d/dx, d/dy).
inline glm::vec3 NoiseD(float px, float py, uint32_t seed) {
    static const glm::vec2 kGrad[16] = {
        {1.0f, 0.0f}, {0.9239f, 0.3827f}, {0.7071f, 0.7071f}, {0.3827f, 0.9239f}, {0.0f, 1.0f}, {-0.3827f, 0.9239f},
        {-0.7071f, 0.7071f}, {-0.9239f, 0.3827f}, {-1.0f, 0.0f}, {-0.9239f, -0.3827f}, {-0.7071f, -0.7071f},
        {-0.3827f, -0.9239f}, {0.0f, -1.0f}, {0.3827f, -0.9239f}, {0.7071f, -0.7071f}, {0.9239f, -0.3827f}};
    const float fx = std::floor(px), fy = std::floor(py);
    const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
    const float x = px - fx, y = py - fy;
    const float ux = x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f), uy = y * y * y * (y * (y * 6.0f - 15.0f) + 10.0f);
    const float dux = 30.0f * x * x * (x * (x - 2.0f) + 1.0f), duy = 30.0f * y * y * (y * (y - 2.0f) + 1.0f);
    const glm::vec2 ga = kGrad[Hash(ix, iy, seed) & 15u], gb = kGrad[Hash(ix + 1, iy, seed) & 15u];
    const glm::vec2 gc = kGrad[Hash(ix, iy + 1, seed) & 15u], gd = kGrad[Hash(ix + 1, iy + 1, seed) & 15u];
    const float a = ga.x * x + ga.y * y, b = gb.x * (x - 1.0f) + gb.y * y;
    const float c = gc.x * x + gc.y * (y - 1.0f), d = gd.x * (x - 1.0f) + gd.y * (y - 1.0f);
    const float k = a - b - c + d;
    const glm::vec2 g = ga + ux * (gb - ga) + uy * (gc - ga) + ux * uy * (ga - gb - gc + gd);
    return glm::vec3(a + ux * (b - a) + uy * (c - a) + ux * uy * k,
                     g.x + dux * (b - a + uy * k), g.y + duy * (c - a + ux * k)) * 1.45f;
}

inline float Noise(const glm::vec2& p, uint32_t seed) { return NoiseD(p.x, p.y, seed).x; }

inline float Fbm(glm::vec2 p, int octaves, uint32_t seed) {
    float v = 0.0f, a = 0.5f, n = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        v += a * Noise(p, seed + static_cast<uint32_t>(i) * 131u);
        n += a;
        a *= 0.5f;
        p = glm::vec2(1.6f * p.x + 1.2f * p.y, -1.2f * p.x + 1.6f * p.y);
    }
    return v / n;
}

/// Fractal noise whose small octaves fade on slopes: reads as eroded ground without simulating erosion.
inline float FbmEroded(glm::vec2 p, int octaves, uint32_t seed) {
    float v = 0.0f, a = 0.5f, n = 0.0f;
    glm::vec2 d(0.0f);
    for (int i = 0; i < octaves; ++i) {
        const glm::vec3 q = NoiseD(p.x, p.y, seed + static_cast<uint32_t>(i) * 131u);
        d += glm::vec2(q.y, q.z) * 0.55f;
        v += a * q.x / (1.0f + glm::dot(d, d));
        n += a;
        a *= 0.5f;
        p = glm::vec2(1.6f * p.x + 1.2f * p.y, -1.2f * p.x + 1.6f * p.y);
    }
    return v / n;
}

/// Sharp crests, rounded valleys. Result in [0, 1].
inline float Ridged(glm::vec2 p, int octaves, uint32_t seed) {
    float v = 0.0f, a = 0.5f, n = 0.0f, prev = 1.0f;
    for (int i = 0; i < octaves; ++i) {
        float r = 1.0f - std::abs(Noise(p, seed + static_cast<uint32_t>(i) * 131u));
        r *= r;
        v += a * r * prev;
        prev = r;
        n += a;
        a *= 0.5f;
        p = glm::vec2(1.6f * p.x + 1.2f * p.y, -1.2f * p.x + 1.6f * p.y);
    }
    return v / n;
}

} // namespace oge::procgen
