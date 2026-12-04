// Built-in OGRE showcase projects.
//
// Each demo is generated entirely by code (geometry, node materials, procedural PS2-sized textures,
// lights and baked lighting) so it always loads, and exercises one group of OGRE features:
//   1. Luces y Sombras   - real scene lights in the VU1 model, spot blend, real-time shadow map,
//                          hemisphere ambient, animated light and a rotating shadow caster.
//   2. Materiales        - every surface node (Base/Clear Coat, Metal with textures, Glass, Water,
//                          Emissive, Fur, Volume, alpha-tested foliage), normal maps and mesh UVs, HDRI.
//   3. Luz Horneada      - LightBaker room: hemispherical AO, soft penumbra, bounce (pre-baked).
//   4. Atmosfera PS2     - Shadow of the Colossus style plain: fur colossus, fog range, god rays,
//                          bloom, UV-mapped rolling terrain.
//   5. GodRays           - stone hall lit through windows: volumetric beams cut by the sun's shadow map.

#include "scene/ogre_demo_scenes.hpp"

#include "animation/scene_evaluator.hpp"
#include "core/paths.hpp"
#include "material/light_baker.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <glm/gtc/quaternion.hpp>
#include <utility>

namespace oge {

namespace {

constexpr float kPi = 3.14159265359f;

// ---------------------------------------------------------------------------------------------
// Procedural textures (PS2-sized, top-to-bottom RGBA8)
// ---------------------------------------------------------------------------------------------

float Hash2(int x, int y, int seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u +
                 static_cast<uint32_t>(seed) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFFu) / 65535.0f;
}

float ValueNoise(float x, float y, int seed) {
    const int xi = static_cast<int>(std::floor(x));
    const int yi = static_cast<int>(std::floor(y));
    float fx = x - static_cast<float>(xi);
    float fy = y - static_cast<float>(yi);
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    const float a = Hash2(xi, yi, seed), b = Hash2(xi + 1, yi, seed);
    const float c = Hash2(xi, yi + 1, seed), d = Hash2(xi + 1, yi + 1, seed);
    return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy;
}

float Fbm(float x, float y, int seed) {
    float sum = 0.0f, amp = 0.5f, freq = 1.0f;
    for (int o = 0; o < 4; ++o) {
        sum += ValueNoise(x * freq, y * freq, seed + o * 17) * amp;
        freq *= 2.0f;
        amp *= 0.5f;
    }
    return sum;
}

uint8_t ToByte(float v) {
    return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

LoadedTexture MakeTexture(uint32_t id, const char* name, int size,
                          const std::function<glm::vec4(float, float, int, int)>& shade) {
    LoadedTexture t;
    t.id = id;
    t.width = size;
    t.height = size;
    t.displayName = name;
    t.rgba8Pixels.resize(static_cast<size_t>(size) * static_cast<size_t>(size) * 4);
    bool anyAlpha = false;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size);
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size);
            const glm::vec4 c = shade(u, v, x, y);
            const size_t i = (static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4;
            t.rgba8Pixels[i + 0] = ToByte(c.r);
            t.rgba8Pixels[i + 1] = ToByte(c.g);
            t.rgba8Pixels[i + 2] = ToByte(c.b);
            t.rgba8Pixels[i + 3] = ToByte(c.a);
            if (c.a < 0.99f) anyAlpha = true;
        }
    }
    t.hasAlphaTransparency = anyAlpha;
    return t;
}

/// Brick layout helper: returns mortar distance (0 at the joint) and a per-brick id.
float BrickField(float u, float v, int rows, int cols, float& brickId) {
    const float fy = v * static_cast<float>(rows);
    const int row = static_cast<int>(std::floor(fy));
    const float offset = (row % 2 == 0) ? 0.0f : 0.5f;
    const float fx = u * static_cast<float>(cols) + offset;
    const int col = static_cast<int>(std::floor(fx));
    brickId = Hash2(col, row, 7);
    const float lx = fx - std::floor(fx);
    const float ly = fy - std::floor(fy);
    const float dx = std::min(lx, 1.0f - lx) * 2.0f; // brick is twice as wide as tall
    const float dy = std::min(ly, 1.0f - ly);
    return std::min(dx * 0.5f, dy);
}

LoadedTexture MakeTilesTexture(uint32_t id) {
    return MakeTexture(id, "Baldosas PS2 (procedural)", 256, [](float u, float v, int, int) {
        const float tiles = 4.0f;
        const float fu = u * tiles, fv = v * tiles;
        const int tu = static_cast<int>(fu), tv = static_cast<int>(fv);
        const float lu = fu - std::floor(fu), lv = fv - std::floor(fv);
        const float edge = std::min(std::min(lu, 1.0f - lu), std::min(lv, 1.0f - lv));
        const bool checker = ((tu + tv) % 2) == 0;
        const float var = Hash2(tu, tv, 3) * 0.10f;
        const float grain = (Fbm(u * 40.0f, v * 40.0f, 11) - 0.5f) * 0.08f;
        glm::vec3 c = checker ? glm::vec3(0.62f, 0.58f, 0.52f) : glm::vec3(0.34f, 0.33f, 0.31f);
        c *= 0.95f + var + grain;
        if (edge < 0.035f) c = glm::vec3(0.16f, 0.15f, 0.14f);
        return glm::vec4(c, 1.0f);
    });
}

LoadedTexture MakeBrickColorTexture(uint32_t id) {
    return MakeTexture(id, "Ladrillo Color (procedural)", 256, [](float u, float v, int, int) {
        float brickId = 0.0f;
        const float d = BrickField(u, v, 8, 4, brickId);
        const float grain = Fbm(u * 32.0f, v * 32.0f, 5);
        if (d < 0.06f) {
            const float m = 0.42f + grain * 0.12f;
            return glm::vec4(m, m * 0.97f, m * 0.92f, 1.0f);
        }
        glm::vec3 c = glm::mix(glm::vec3(0.52f, 0.22f, 0.15f), glm::vec3(0.66f, 0.34f, 0.22f), brickId);
        c *= 0.82f + grain * 0.36f;
        return glm::vec4(c, 1.0f);
    });
}

LoadedTexture MakeBrickNormalTexture(uint32_t id) {
    constexpr int kSize = 256;
    std::vector<float> height(static_cast<size_t>(kSize) * kSize);
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / kSize;
            const float v = (static_cast<float>(y) + 0.5f) / kSize;
            float brickId = 0.0f;
            const float d = BrickField(u, v, 8, 4, brickId);
            const float bevel = std::clamp((d - 0.04f) / 0.08f, 0.0f, 1.0f);
            height[static_cast<size_t>(y) * kSize + x] = bevel * (0.9f + 0.1f * Fbm(u * 24.0f, v * 24.0f, 9));
        }
    }
    auto h = [&](int x, int y) {
        x = (x + kSize) % kSize;
        y = (y + kSize) % kSize;
        return height[static_cast<size_t>(y) * kSize + x];
    };
    return MakeTexture(id, "Ladrillo Normal (procedural)", kSize, [&](float, float, int x, int y) {
        const float strength = 3.0f;
        const float dhdu = (h(x + 1, y) - h(x - 1, y)) * 0.5f * strength;
        // Rows grow downward in the image while V grows upward on the GPU
        const float dhdv = (h(x, y - 1) - h(x, y + 1)) * 0.5f * strength;
        const glm::vec3 n = glm::normalize(glm::vec3(-dhdu, -dhdv, 1.0f));
        return glm::vec4(n * 0.5f + 0.5f, 1.0f);
    });
}

LoadedTexture MakeLeavesTexture(uint32_t id) {
    return MakeTexture(id, "Follaje Alpha (procedural)", 128, [](float u, float v, int, int) {
        float alpha = 0.0f;
        glm::vec3 col(0.0f);
        for (int i = 0; i < 14; ++i) {
            const glm::vec2 c(Hash2(i, 1, 21), Hash2(i, 2, 21));
            const float ang = Hash2(i, 3, 21) * kPi;
            glm::vec2 d(u - c.x, v - c.y);
            d -= glm::round(d); // tile
            const glm::vec2 r(d.x * std::cos(ang) + d.y * std::sin(ang), -d.x * std::sin(ang) + d.y * std::cos(ang));
            const float e = (r.x * r.x) / 0.018f + (r.y * r.y) / 0.0045f;
            if (e < 1.0f) {
                alpha = 1.0f;
                const float vein = std::abs(r.y) < 0.006f ? 0.75f : 1.0f;
                col = glm::mix(glm::vec3(0.18f, 0.42f, 0.12f), glm::vec3(0.36f, 0.58f, 0.18f), Hash2(i, 4, 21)) * vein * (0.85f + 0.15f * (1.0f - e));
            }
        }
        return glm::vec4(col, alpha);
    });
}

LoadedTexture MakeBrushedTexture(uint32_t id) {
    return MakeTexture(id, "Metal Cepillado Rugosidad (procedural)", 128, [](float u, float v, int, int) {
        const float streak = ValueNoise(u * 4.0f, v * 160.0f, 31) * 0.6f + ValueNoise(u * 18.0f, v * 300.0f, 37) * 0.4f;
        const float r = 0.35f + streak * 0.55f;
        return glm::vec4(r, r, r, 1.0f);
    });
}

LoadedTexture MakeEngravedTexture(uint32_t id) {
    return MakeTexture(id, "Metal Grabado Color (procedural)", 128, [](float u, float v, int, int) {
        const float fu = u * 6.0f, fv = v * 6.0f;
        const float lu = fu - std::floor(fu) - 0.5f, lv = fv - std::floor(fv) - 0.5f;
        const float diamond = std::abs(lu) + std::abs(lv);
        const float line = (std::abs(diamond - 0.36f) < 0.05f) ? 0.55f : 1.0f;
        return glm::vec4(glm::vec3(line), 1.0f);
    });
}

LoadedTexture MakeGrassTexture(uint32_t id) {
    return MakeTexture(id, "Pradera (procedural)", 128, [](float u, float v, int, int) {
        const float n = Fbm(u * 8.0f, v * 8.0f, 41);
        const float blades = ValueNoise(u * 96.0f, v * 96.0f, 43);
        glm::vec3 c = glm::mix(glm::vec3(0.26f, 0.32f, 0.14f), glm::vec3(0.46f, 0.50f, 0.24f), n);
        c *= 0.85f + blades * 0.3f;
        return glm::vec4(c, 1.0f);
    });
}

LoadedTexture MakeRockTexture(uint32_t id) {
    return MakeTexture(id, "Roca Antigua (procedural)", 128, [](float u, float v, int, int) {
        const float n = Fbm(u * 6.0f, v * 6.0f, 51);
        const float cracks = std::abs(ValueNoise(u * 14.0f, v * 14.0f, 53) - 0.5f) < 0.03f ? 0.6f : 1.0f;
        const float c = (0.40f + n * 0.35f) * cracks;
        return glm::vec4(c, c * 0.98f, c * 0.93f, 1.0f);
    });
}

// ---------------------------------------------------------------------------------------------
// Procedural meshes with UVs
// ---------------------------------------------------------------------------------------------

void FinalizeBounds(MeshAsset& asset) {
    glm::vec3 bMin(1e9f), bMax(-1e9f);
    for (const auto& v : asset.vertices) {
        bMin = glm::min(bMin, v.position);
        bMax = glm::max(bMax, v.position);
    }
    asset.boundsMin = bMin;
    asset.boundsMax = bMax;
}

void PushQuad(MeshAsset& m, const glm::vec3 p[4], const glm::vec2 uv[4], const glm::vec3& n) {
    const int order[6] = {0, 1, 2, 0, 2, 3};
    for (int k : order) {
        m.vertices.push_back({p[k], n});
        m.uvs.push_back(uv[k]);
    }
}

/// Vertical wall slab in the local XZ plane (front faces -Y), UVs tile every `metersPerRepeat`.
MeshAsset MakeUvWall(uint32_t id, float width, float height, float thickness, float metersPerRepeat) {
    MeshAsset m;
    m.id = id;
    const float hx = width * 0.5f, ht = thickness * 0.5f;
    const float ru = width / metersPerRepeat, rv = height / metersPerRepeat;
    {
        const glm::vec3 p[4] = {{-hx, -ht, 0.0f}, {hx, -ht, 0.0f}, {hx, -ht, height}, {-hx, -ht, height}};
        const glm::vec2 uv[4] = {{0, 0}, {ru, 0}, {ru, rv}, {0, rv}};
        PushQuad(m, p, uv, {0, -1, 0});
    }
    {
        const glm::vec3 p[4] = {{hx, ht, 0.0f}, {-hx, ht, 0.0f}, {-hx, ht, height}, {hx, ht, height}};
        const glm::vec2 uv[4] = {{0, 0}, {ru, 0}, {ru, rv}, {0, rv}};
        PushQuad(m, p, uv, {0, 1, 0});
    }
    {
        const float rt = thickness / metersPerRepeat;
        const glm::vec3 top[4] = {{-hx, -ht, height}, {hx, -ht, height}, {hx, ht, height}, {-hx, ht, height}};
        const glm::vec2 uvT[4] = {{0, 0}, {ru, 0}, {ru, rt}, {0, rt}};
        PushQuad(m, top, uvT, {0, 0, 1});
        const glm::vec3 l[4] = {{-hx, ht, 0.0f}, {-hx, -ht, 0.0f}, {-hx, -ht, height}, {-hx, ht, height}};
        const glm::vec2 uvS[4] = {{0, 0}, {rt, 0}, {rt, rv}, {0, rv}};
        PushQuad(m, l, uvS, {-1, 0, 0});
        const glm::vec3 r[4] = {{hx, -ht, 0.0f}, {hx, ht, 0.0f}, {hx, ht, height}, {hx, -ht, height}};
        PushQuad(m, r, uvS, {1, 0, 0});
    }
    FinalizeBounds(m);
    return m;
}

/// Box-shaped slab whose two large faces (+Z / -Z) are subdivided into `cell`-metre quads.
/// Per-vertex baked light (as on PS2) needs these extra vertices to show shadows and AO across big surfaces.
MeshAsset MakeUvSlab(uint32_t id, float sizeX, float sizeY, float thickness, float cell, float metersPerRepeat) {
    MeshAsset m;
    m.id = id;
    const float hx = sizeX * 0.5f, hy = sizeY * 0.5f, hz = thickness * 0.5f;
    const int nx = std::max(1, static_cast<int>(std::round(sizeX / cell)));
    const int ny = std::max(1, static_cast<int>(std::round(sizeY / cell)));
    auto uvOf = [&](float x, float y) { return glm::vec2((x + hx) / metersPerRepeat, (y + hy) / metersPerRepeat); };
    for (int face = 0; face < 2; ++face) {
        const float z = face == 0 ? hz : -hz;
        const glm::vec3 n(0.0f, 0.0f, face == 0 ? 1.0f : -1.0f);
        for (int j = 0; j < ny; ++j) {
            for (int i = 0; i < nx; ++i) {
                const float x0 = -hx + sizeX * static_cast<float>(i) / nx, x1 = -hx + sizeX * static_cast<float>(i + 1) / nx;
                const float y0 = -hy + sizeY * static_cast<float>(j) / ny, y1 = -hy + sizeY * static_cast<float>(j + 1) / ny;
                glm::vec3 p[4] = {{x0, y0, z}, {x1, y0, z}, {x1, y1, z}, {x0, y1, z}};
                glm::vec2 uv[4] = {uvOf(x0, y0), uvOf(x1, y0), uvOf(x1, y1), uvOf(x0, y1)};
                if (face == 1) {
                    std::swap(p[1], p[3]);
                    std::swap(uv[1], uv[3]);
                }
                PushQuad(m, p, uv, n);
            }
        }
    }
    const float rt = thickness / metersPerRepeat;
    const float ru = sizeX / metersPerRepeat, rv = sizeY / metersPerRepeat;
    const glm::vec3 sides[4][4] = {
        {{-hx, -hy, -hz}, {hx, -hy, -hz}, {hx, -hy, hz}, {-hx, -hy, hz}},
        {{hx, hy, -hz}, {-hx, hy, -hz}, {-hx, hy, hz}, {hx, hy, hz}},
        {{-hx, hy, -hz}, {-hx, -hy, -hz}, {-hx, -hy, hz}, {-hx, hy, hz}},
        {{hx, -hy, -hz}, {hx, hy, -hz}, {hx, hy, hz}, {hx, -hy, hz}}};
    const glm::vec3 sideN[4] = {{0, -1, 0}, {0, 1, 0}, {-1, 0, 0}, {1, 0, 0}};
    for (int k = 0; k < 4; ++k) {
        const float len = (k < 2) ? ru : rv;
        const glm::vec2 uv[4] = {{0, 0}, {len, 0}, {len, rt}, {0, rt}};
        PushQuad(m, sides[k], uv, sideN[k]);
    }
    FinalizeBounds(m);
    return m;
}

/// Rolling heightfield terrain (smooth normals from finite differences), UVs tile every `metersPerRepeat`.
MeshAsset MakeUvTerrain(uint32_t id, float size, int cells, float metersPerRepeat,
                        const std::function<float(float, float)>& heightAt) {
    MeshAsset m;
    m.id = id;
    const float step = size / static_cast<float>(cells);
    const float half = size * 0.5f;
    auto pos = [&](int i, int j) {
        const float x = -half + static_cast<float>(i) * step;
        const float y = -half + static_cast<float>(j) * step;
        return glm::vec3(x, y, heightAt(x, y));
    };
    auto nrm = [&](int i, int j) {
        const glm::vec3 c = pos(i, j);
        const float e = step;
        const float hx = heightAt(c.x + e, c.y) - heightAt(c.x - e, c.y);
        const float hy = heightAt(c.x, c.y + e) - heightAt(c.x, c.y - e);
        return glm::normalize(glm::vec3(-hx, -hy, 2.0f * e));
    };
    auto uvOf = [&](const glm::vec3& p) { return glm::vec2((p.x + half) / metersPerRepeat, (p.y + half) / metersPerRepeat); };
    for (int j = 0; j < cells; ++j) {
        for (int i = 0; i < cells; ++i) {
            const glm::vec3 p00 = pos(i, j), p10 = pos(i + 1, j), p11 = pos(i + 1, j + 1), p01 = pos(i, j + 1);
            const glm::vec3 n00 = nrm(i, j), n10 = nrm(i + 1, j), n11 = nrm(i + 1, j + 1), n01 = nrm(i, j + 1);
            m.vertices.push_back({p00, n00}); m.uvs.push_back(uvOf(p00));
            m.vertices.push_back({p10, n10}); m.uvs.push_back(uvOf(p10));
            m.vertices.push_back({p11, n11}); m.uvs.push_back(uvOf(p11));
            m.vertices.push_back({p00, n00}); m.uvs.push_back(uvOf(p00));
            m.vertices.push_back({p11, n11}); m.uvs.push_back(uvOf(p11));
            m.vertices.push_back({p01, n01}); m.uvs.push_back(uvOf(p01));
        }
    }
    FinalizeBounds(m);
    return m;
}

// ---------------------------------------------------------------------------------------------
// Scene / material builder
// ---------------------------------------------------------------------------------------------

glm::quat RotationFromEulerDeg(const glm::vec3& deg) {
    // Blender-style XYZ euler: R = Rz * Ry * Rx
    const glm::quat qx = glm::angleAxis(glm::radians(deg.x), glm::vec3(1, 0, 0));
    const glm::quat qy = glm::angleAxis(glm::radians(deg.y), glm::vec3(0, 1, 0));
    const glm::quat qz = glm::angleAxis(glm::radians(deg.z), glm::vec3(0, 0, 1));
    return glm::normalize(qz * qy * qx);
}

/// Rotation turning the light's local -Z axis toward `dir`.
glm::quat AimDownMinusZ(const glm::vec3& dir) {
    const glm::vec3 from(0.0f, 0.0f, -1.0f);
    const glm::vec3 to = glm::normalize(dir);
    const float d = glm::dot(from, to);
    if (d > 0.9999f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    if (d < -0.9999f) return glm::angleAxis(kPi, glm::vec3(1.0f, 0.0f, 0.0f));
    return glm::normalize(glm::angleAxis(std::acos(d), glm::normalize(glm::cross(from, to))));
}

class DemoBuilder {
public:
    explicit DemoBuilder(GameBundle& bundle) : b_(bundle) {
        b_.materials.Clear();
        b_.renderMode = RenderMode::OGRE;
    }

    Scene& S() { return b_.scene; }
    OgreMaterialLibrary& M() { return b_.materials; }

    SceneObject& Add(const std::string& name, ShapeType shape, const glm::vec3& pos, const glm::vec3& halfExtents,
                     const glm::vec3& color, const glm::vec3& eulerDeg = glm::vec3(0.0f)) {
        SceneObject obj;
        obj.id = nextObjId_++;
        obj.name = name;
        obj.shape = shape;
        obj.motion = MotionType::Static;
        obj.physicsEnabled = false;
        obj.halfExtents = halfExtents;
        const glm::quat q = RotationFromEulerDeg(eulerDeg);
        obj.localPosition = obj.initialPosition = obj.position = pos;
        obj.localRotation = obj.initialRotation = obj.rotation = q;
        obj.localEulerXYZ = glm::radians(eulerDeg);
        obj.color = obj.initialColor = color;
        obj.materialId = nextMatId_++; // unique material per object (no accidental sharing)
        b_.scene.objects.push_back(obj);
        return b_.scene.objects.back();
    }

    SceneObject& AddMesh(const std::string& name, MeshAsset asset, const glm::vec3& pos, const glm::vec3& color,
                         const glm::vec3& eulerDeg = glm::vec3(0.0f)) {
        asset.id = static_cast<uint32_t>(b_.scene.meshAssets.size() + 1);
        const uint32_t assetId = asset.id;
        b_.scene.meshAssets.push_back(std::move(asset));
        SceneObject& o = Add(name, ShapeType::Mesh, pos, glm::vec3(0.5f), color, eulerDeg);
        o.meshAssetId = assetId;
        return o;
    }

    SceneObject& AddLight(const std::string& name, LightType type, const glm::vec3& pos, const glm::vec3& aimDir,
                          const glm::vec3& color, float intensity, float range, bool castShadows) {
        SceneObject& l = Add(name, ShapeType::Light, pos, glm::vec3(0.16f), color);
        const glm::quat q = AimDownMinusZ(aimDir);
        l.localRotation = l.initialRotation = l.rotation = q;
        l.localEulerXYZ = QuaternionToEulerXYZ(q);
        l.light.type = type;
        l.light.color = color;
        l.light.intensity = intensity;
        l.light.rangeMeters = range;
        l.light.castShadows = castShadows;
        return l;
    }

    uint32_t AddTexture(LoadedTexture tex) {
        const uint32_t id = tex.id;
        b_.packedTextures.push_back(std::move(tex));
        return id;
    }

    /// Creates the object's material graph with a surface node wired to the Output.
    OgreNode& Surface(SceneObject& obj, OgreNodeType type, const std::string& materialName) {
        OgreMaterialGraph& g = b_.materials.GetOrCreateGraph(obj.materialId);
        g.name = materialName;
        const uint32_t nodeId = g.AddNode(type, glm::vec2(-40.0f, 60.0f));
        g.AddOrReplaceLink(nodeId, 0, g.nodes.front().id, 0);
        g.selectedNodeId = nodeId;
        return *g.FindNode(nodeId);
    }

    /// Connects a TextureImage node to `socket` of the object's surface node.
    void Texture(SceneObject& obj, uint32_t textureId, int socket) {
        OgreMaterialGraph& g = b_.materials.GetOrCreateGraph(obj.materialId);
        const uint32_t surfId = g.selectedNodeId;
        const uint32_t texNode = g.AddNode(OgreNodeType::TextureImage, glm::vec2(-330.0f, -40.0f + 120.0f * static_cast<float>(socket)));
        OgreNode* n = g.FindNode(texNode);
        n->textureId = textureId;
        for (const auto& t : b_.packedTextures) {
            if (t.id == textureId) n->textureName = t.displayName;
        }
        g.AddOrReplaceLink(texNode, 0, surfId, socket);
        g.selectedNodeId = surfId;
    }

    /// Adds a LightBaker node to a Base surface (socket 4).
    void Baker(SceneObject& obj) {
        OgreMaterialGraph& g = b_.materials.GetOrCreateGraph(obj.materialId);
        const uint32_t surfId = g.selectedNodeId;
        const uint32_t bakeNode = g.AddNode(OgreNodeType::LightBaker, glm::vec2(-330.0f, 420.0f));
        g.AddOrReplaceLink(bakeNode, 0, surfId, 4);
        g.selectedNodeId = surfId;
        bakedObjects_.push_back(obj.id);
    }

    void Environment(uint32_t envTextureId, const std::string& name, float exposure, float rotationDeg) {
        OgreMaterialGraph& env = b_.materials.GetEnvironmentGraph();
        const uint32_t nodeId = env.AddNode(OgreNodeType::Environment, glm::vec2(-60.0f, 120.0f));
        OgreNode* n = env.FindNode(nodeId);
        n->envTextureId = envTextureId;
        n->envImageName = name;
        n->envExposure = exposure;
        n->envRotationDeg = rotationDeg;
        env.AddOrReplaceLink(nodeId, 0, env.nodes.front().id, 0);
    }

    /// Pre-bakes every LightBaker object (static scenes bake a single frame).
    void BakeAll() {
        EvaluateSceneAtFrame(b_.scene, b_.scene.timeline.currentFrame);
        for (uint32_t id : bakedObjects_) {
            auto frames = LightBaker::BakeObjectAnimated(b_.scene, id);
            if (frames.empty()) continue;
            const size_t vcount = frames.front().colors.size();
            const SceneObject* obj = b_.scene.FindById(id);
            if (obj != nullptr) {
                OgreMaterialGraph& g = b_.materials.GetOrCreateGraph(obj->materialId);
                for (auto& n : g.nodes) {
                    if (n.type != OgreNodeType::LightBaker) continue;
                    n.bakedReady = true;
                    n.bakedVertexCount = static_cast<int>(vcount);
                    n.bakedLightCount = CountLights();
                    n.autoBakeDirty = false;
                }
            }
            b_.animatedBakedLights[id] = std::move(frames);
        }
    }

private:
    int CountLights() const {
        int c = 0;
        for (const auto& o : b_.scene.objects) {
            if (o.shape == ShapeType::Light) ++c;
        }
        return c;
    }

    GameBundle& b_;
    uint32_t nextObjId_ = 1;
    uint32_t nextMatId_ = 10;
    std::vector<uint32_t> bakedObjects_;
};

void AddLinearChannel(SceneObject& obj, AnimTargetProperty prop, int index,
                      const std::vector<std::pair<float, float>>& keys) {
    AnimationChannel ch;
    ch.property = prop;
    ch.arrayIndex = index;
    for (const auto& [frame, value] : keys) {
        ch.keyframes.push_back({frame, value, KeyframeInterpolation::Linear, {}, {}});
    }
    obj.animationChannels.push_back(ch);
}

void BaseSettings(GameBundle& b, OgreShowcasePreset preset) {
    ApplyOgreShowcasePreset(b.scene.ogreSettings, preset);
    b.ogreBloomIntensity = b.scene.ogreSettings.bloomIntensity;
    b.ogreBlurIntensity = b.scene.ogreSettings.defocusBlur;
}

// ---------------------------------------------------------------------------------------------
// Demo 1: Luces y Sombras
// ---------------------------------------------------------------------------------------------

void BuildLightsDemo(GameBundle& b) {
    DemoBuilder d(b);
    Scene& s = d.S();
    s.name = "OGRE 1 - Luces y Sombras";
    s.cameraTarget = glm::vec3(0.0f, 0.0f, 1.0f);
    s.cameraDistance = 17.0f;
    s.cameraYaw = -0.85f;
    s.cameraPitch = 0.46f;
    s.timeline.frameStart = 1.0f;
    s.timeline.frameEnd = 240.0f;
    s.timeline.fps = 24.0f;
    BaseSettings(b, OgreShowcasePreset::Ps2Classic);
    auto& og = s.ogreSettings;
    og.preset = OgreShowcasePreset::Custom;
    og.ambientSkyColor = glm::vec3(0.26f, 0.30f, 0.40f);
    og.ambientGroundColor = glm::vec3(0.15f, 0.12f, 0.10f);
    og.realtimeShadows = true;
    og.shadowMapResolution = 1024;
    og.shadowStrength = 0.85f;
    og.shadowSoftness = 0.45f;
    og.shadowDistanceMeters = 16.0f;
    og.fogStartMeters = 30.0f;
    og.fogRangeMeters = 60.0f;

    const uint32_t texTiles = d.AddTexture(MakeTilesTexture(1));

    // The sun is the first shadow-casting light, so it drives the real-time shadow map
    d.AddLight("Sol (sombra en tiempo real)", LightType::Sun, glm::vec3(-6.0f, 5.0f, 9.0f),
               glm::vec3(0.55f, -0.40f, -0.73f), glm::vec3(1.0f, 0.90f, 0.74f), 4.6f, 60.0f, true);

    SceneObject& floor = d.Add("Suelo de Baldosas", ShapeType::Box, {0, 0, -0.25f}, {12.0f, 12.0f, 0.25f}, {0.8f, 0.8f, 0.8f});
    floor.uvScale = glm::vec2(1.0f / 6.0f);
    {
        OgreNode& n = d.Surface(floor, OgreNodeType::Base, "Baldosas");
        n.baseColor = glm::vec3(0.95f);
        n.roughness = 0.45f;
        n.gsSpecular = 0.35f;
        d.Texture(floor, texTiles, 0);
    }

    const glm::vec3 colPos[4] = {{-4.5f, -4.5f, 1.6f}, {4.5f, -4.5f, 1.6f}, {4.5f, 4.5f, 1.6f}, {-4.5f, 4.5f, 1.6f}};
    for (int i = 0; i < 4; ++i) {
        SceneObject& c = d.Add("Columna " + std::to_string(i + 1), ShapeType::Cylinder, colPos[i], {0.40f, 0.40f, 1.6f}, {0.78f, 0.74f, 0.66f});
        OgreNode& n = d.Surface(c, OgreNodeType::Base, "Piedra Columna");
        n.baseColor = glm::vec3(0.80f, 0.76f, 0.68f);
        n.roughness = 0.75f;
        n.gsSpecular = 0.15f;
    }

    // Rotating blades: a moving caster that shows the shadow map updating every frame
    SceneObject& pedestal = d.Add("Pedestal Central", ShapeType::Box, {0, 0, 0.4f}, {1.0f, 1.0f, 0.4f}, {0.5f, 0.5f, 0.55f});
    {
        OgreNode& n = d.Surface(pedestal, OgreNodeType::Base, "Mármol Oscuro");
        n.baseColor = glm::vec3(0.30f, 0.31f, 0.35f);
        n.roughness = 0.20f;
        n.gsSpecular = 0.65f;
        n.clearCoat = 0.45f;
    }
    SceneObject& blades = d.Add("Aspas Giratorias", ShapeType::Box, {0, 0, 2.2f}, {2.6f, 0.18f, 0.18f}, {0.85f, 0.55f, 0.25f});
    {
        OgreNode& n = d.Surface(blades, OgreNodeType::Metal, "Cobre");
        n.baseColor = glm::vec3(0.95f, 0.58f, 0.36f);
        n.metallic = 0.9f;
        n.roughness = 0.35f;
        n.envReflection = 0.75f;
    }
    AddLinearChannel(blades, AnimTargetProperty::RotationEuler, 2, {{1.0f, 0.0f}, {240.0f, 2.0f * kPi}});
    SceneObject& axis = d.Add("Eje", ShapeType::Cylinder, {0, 0, 1.4f}, {0.10f, 0.10f, 0.65f}, {0.4f, 0.4f, 0.45f});
    d.Surface(axis, OgreNodeType::Metal, "Acero").baseColor = glm::vec3(0.70f, 0.72f, 0.76f);

    SceneObject& sphereA = d.Add("Esfera Plástico", ShapeType::Sphere, {-2.6f, 2.2f, 0.7f}, {0.7f, 0.7f, 0.7f}, {0.2f, 0.45f, 0.85f});
    {
        OgreNode& n = d.Surface(sphereA, OgreNodeType::Base, "Plástico Azul");
        n.baseColor = glm::vec3(0.16f, 0.38f, 0.85f);
        n.roughness = 0.25f;
        n.gsSpecular = 0.75f;
    }
    SceneObject& sphereB = d.Add("Esfera Cromo", ShapeType::Sphere, {2.6f, -2.2f, 0.7f}, {0.7f, 0.7f, 0.7f}, {0.8f, 0.8f, 0.8f});
    {
        OgreNode& n = d.Surface(sphereB, OgreNodeType::Metal, "Cromo");
        n.baseColor = glm::vec3(0.92f);
        n.metallic = 1.0f;
        n.roughness = 0.10f;
        n.envReflection = 0.95f;
    }
    SceneObject& capsule = d.Add("Cápsula Piel (Wrap)", ShapeType::Capsule, {2.8f, 2.6f, 1.0f}, {0.45f, 0.45f, 0.55f}, {0.85f, 0.62f, 0.5f});
    {
        OgreNode& n = d.Surface(capsule, OgreNodeType::Base, "Piel (Tekken 5)");
        n.baseColor = glm::vec3(0.86f, 0.62f, 0.50f);
        n.roughness = 0.55f;
        n.wrapDiffuse = 0.65f;
        n.rimBoost = 0.45f;
    }
    for (int i = 0; i < 3; ++i) {
        SceneObject& box = d.Add("Caja " + std::to_string(i + 1), ShapeType::Box,
                                 {-3.0f + 0.15f * i, -2.5f + 1.25f * i, 0.45f}, {0.45f, 0.45f, 0.45f},
                                 {0.7f, 0.6f, 0.45f}, {0.0f, 0.0f, 18.0f * static_cast<float>(i)});
        OgreNode& n = d.Surface(box, OgreNodeType::Base, "Madera");
        n.baseColor = glm::vec3(0.66f, 0.50f, 0.32f);
        n.roughness = 0.7f;
    }

    // Coloured spot (inner cone from Spot Blend) and two point lights; the red one pulses
    SceneObject& spot = d.AddLight("Foco Cian (Spot Blend 0.6)", LightType::Spot, glm::vec3(-2.6f, 2.2f, 5.0f),
                                   glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.35f, 0.85f, 1.0f), 30.0f, 12.0f, false);
    spot.light.spotAngleDeg = 38.0f;
    spot.light.spotBlend = 0.6f;
    SceneObject& red = d.AddLight("Luz Roja Pulsante", LightType::Point, glm::vec3(5.5f, -1.0f, 1.4f),
                                  glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(1.0f, 0.25f, 0.15f), 10.0f, 7.0f, false);
    AddLinearChannel(red, AnimTargetProperty::LightIntensity, 0,
                     {{1.0f, 2.0f}, {60.0f, 14.0f}, {120.0f, 2.0f}, {180.0f, 14.0f}, {240.0f, 2.0f}});
    d.AddLight("Luz Violeta", LightType::Point, glm::vec3(-5.5f, -3.0f, 1.2f), glm::vec3(0.0f, 0.0f, -1.0f),
               glm::vec3(0.6f, 0.35f, 1.0f), 8.0f, 7.0f, false);
}

// ---------------------------------------------------------------------------------------------
// Demo 2: Galeria de Materiales
// ---------------------------------------------------------------------------------------------

void BuildMaterialsDemo(GameBundle& b) {
    DemoBuilder d(b);
    Scene& s = d.S();
    s.name = "OGRE 2 - Galería de Materiales";
    s.cameraTarget = glm::vec3(0.0f, 0.0f, 1.2f);
    s.cameraDistance = 15.0f;
    s.cameraYaw = -1.57f;
    s.cameraPitch = 0.30f;
    s.timeline.frameEnd = 240.0f;
    BaseSettings(b, OgreShowcasePreset::GranTurismo4);
    auto& og = s.ogreSettings;
    og.preset = OgreShowcasePreset::Custom;
    og.ambientSkyColor = glm::vec3(0.30f, 0.32f, 0.38f);
    og.ambientGroundColor = glm::vec3(0.14f, 0.13f, 0.13f);
    og.realtimeShadows = true;
    og.shadowMapResolution = 1024;
    og.shadowDistanceMeters = 14.0f;
    og.fogStartMeters = 40.0f;

    const uint32_t texTiles = d.AddTexture(MakeTilesTexture(1));
    const uint32_t texBrick = d.AddTexture(MakeBrickColorTexture(2));
    const uint32_t texBrickN = d.AddTexture(MakeBrickNormalTexture(3));
    const uint32_t texLeaves = d.AddTexture(MakeLeavesTexture(4));
    const uint32_t texBrushed = d.AddTexture(MakeBrushedTexture(5));
    const uint32_t texEngraved = d.AddTexture(MakeEngravedTexture(6));

    // HDRI environment (reflections on metal / glass / water / clear coat)
    LoadedTexture hdri;
    const std::string hdriPath = ProjectPathUtf8("demo_hdri/kloppenheim_02_puresky_1k.exr");
    if (std::filesystem::exists(ProjectPath("demo_hdri/kloppenheim_02_puresky_1k.exr")) && TextureManager::LoadHdriCpu(hdriPath, hdri)) {
        hdri.id = 7;
        hdri.sourcePath.clear(); // packed into the project
        const uint32_t envId = d.AddTexture(std::move(hdri));
        d.Environment(envId, "kloppenheim_02_puresky_1k.exr", 1.0f, 40.0f);
    }

    d.AddLight("Sol", LightType::Sun, glm::vec3(-6.0f, -6.0f, 10.0f), glm::vec3(0.35f, 0.45f, -0.82f),
               glm::vec3(1.0f, 0.94f, 0.84f), 4.6f, 60.0f, true);
    d.AddLight("Relleno Frío", LightType::Point, glm::vec3(-6.0f, 0.0f, 3.5f), glm::vec3(0.0f, 0.0f, -1.0f),
               glm::vec3(0.55f, 0.70f, 1.0f), 9.0f, 14.0f, false);

    SceneObject& floor = d.Add("Suelo", ShapeType::Box, {0, 0, -0.25f}, {11.0f, 7.0f, 0.25f}, {0.6f, 0.6f, 0.6f});
    floor.uvScale = glm::vec2(1.0f / 5.0f, 1.0f / 3.0f);
    {
        OgreNode& n = d.Surface(floor, OgreNodeType::Base, "Baldosas");
        n.baseColor = glm::vec3(0.85f);
        n.roughness = 0.35f;
        n.gsSpecular = 0.4f;
        d.Texture(floor, texTiles, 0);
    }

    // UV-mapped brick wall mesh with a tangent-space normal map
    SceneObject& wall = d.AddMesh("Muro de Ladrillo (malla con UV + normal map)", MakeUvWall(0, 20.0f, 4.0f, 0.4f, 2.0f),
                                  {0.0f, 4.2f, 0.0f}, {0.7f, 0.4f, 0.3f});
    {
        OgreNode& n = d.Surface(wall, OgreNodeType::Base, "Ladrillo");
        n.baseColor = glm::vec3(1.0f);
        n.roughness = 0.8f;
        n.gsSpecular = 0.25f;
        n.normalStrength = 1.2f;
        d.Texture(wall, texBrick, 0);
        d.Texture(wall, texBrickN, 3);
    }

    const float xs[8] = {-8.4f, -6.0f, -3.6f, -1.2f, 1.2f, 3.6f, 6.0f, 8.4f};
    for (int i = 0; i < 8; ++i) {
        SceneObject& ped = d.Add("Pedestal " + std::to_string(i + 1), ShapeType::Box, {xs[i], 0.0f, 0.3f},
                                 {0.75f, 0.75f, 0.3f}, {0.3f, 0.3f, 0.32f});
        OgreNode& n = d.Surface(ped, OgreNodeType::Base, "Pedestal");
        n.baseColor = glm::vec3(0.22f, 0.22f, 0.24f);
        n.roughness = 0.3f;
        n.gsSpecular = 0.4f;
    }

    // 1. Car paint with GT4 clear coat
    SceneObject& paint = d.Add("1 Pintura Clear Coat (GT4)", ShapeType::Sphere, {xs[0], 0.0f, 1.3f}, glm::vec3(0.7f), {0.8f, 0.1f, 0.1f});
    {
        OgreNode& n = d.Surface(paint, OgreNodeType::Base, "Pintura Roja GT4");
        n.baseColor = glm::vec3(0.75f, 0.06f, 0.05f);
        n.roughness = 0.35f;
        n.gsSpecular = 0.5f;
        n.clearCoat = 0.9f;
    }
    // 2. Brushed gold (roughness texture)
    SceneObject& gold = d.Add("2 Oro Cepillado (textura rugosidad)", ShapeType::Sphere, {xs[1], 0.0f, 1.3f}, glm::vec3(0.7f), {1.0f, 0.8f, 0.3f});
    {
        OgreNode& n = d.Surface(gold, OgreNodeType::Metal, "Oro Cepillado");
        n.baseColor = glm::vec3(1.0f, 0.78f, 0.34f);
        n.metallic = 0.95f;
        n.roughness = 0.45f;
        n.anisotropy = 0.7f;
        d.Texture(gold, texBrushed, 2);
    }
    // 3. Engraved chrome (color texture on a Metal node)
    SceneObject& chrome = d.Add("3 Cromo Grabado (textura color)", ShapeType::Box, {xs[2], 0.0f, 1.25f}, glm::vec3(0.6f), {0.9f, 0.9f, 0.9f}, {0, 0, 30});
    {
        OgreNode& n = d.Surface(chrome, OgreNodeType::Metal, "Cromo Grabado");
        n.baseColor = glm::vec3(0.95f);
        n.metallic = 1.0f;
        n.roughness = 0.12f;
        d.Texture(chrome, texEngraved, 0);
    }
    // 4. Glass
    SceneObject& glass = d.Add("4 Vidrio Fresnel", ShapeType::Sphere, {xs[3], 0.0f, 1.3f}, glm::vec3(0.7f), {0.8f, 0.9f, 1.0f});
    {
        OgreNode& n = d.Surface(glass, OgreNodeType::Glass, "Vidrio");
        n.baseColor = glm::vec3(0.75f, 0.90f, 1.0f);
        n.glassOpacity = 0.20f;
        n.glassFresnel = 0.9f;
    }
    // 5. Water basin
    SceneObject& water = d.Add("5 Agua (doble ondulación)", ShapeType::Box, {xs[4], 0.0f, 0.66f}, {0.7f, 0.7f, 0.06f}, {0.1f, 0.4f, 0.6f});
    {
        OgreNode& n = d.Surface(water, OgreNodeType::Water, "Agua");
        n.alpha = 0.75f;
        n.gsSpecular = 0.8f;
        n.waveSpeed = 0.9f;
        n.waveScale = 3.0f;
        n.waveAmplitude = 0.45f;
    }
    // 6. Pulsing emissive
    SceneObject& emissive = d.Add("6 Emisivo Pulsante (bloom)", ShapeType::Box, {xs[5], 0.0f, 1.2f}, glm::vec3(0.5f), {0.3f, 0.8f, 1.0f}, {0, 0, 45});
    {
        OgreNode& n = d.Surface(emissive, OgreNodeType::Emissive, "Neón");
        n.emissiveColor = glm::vec3(0.30f, 0.85f, 1.0f);
        n.emissiveIntensity = 2.4f;
        n.emissivePulseHz = 0.5f;
    }
    // 7. Fur (Shadow of the Colossus shells)
    SceneObject& fur = d.Add("7 Pelaje (SotC)", ShapeType::Sphere, {xs[6], 0.0f, 1.3f}, glm::vec3(0.62f), {0.5f, 0.4f, 0.3f});
    {
        OgreNode& n = d.Surface(fur, OgreNodeType::Fur, "Pelaje");
        n.furRootColor = glm::vec3(0.18f, 0.13f, 0.09f);
        n.furTipColor = glm::vec3(0.62f, 0.50f, 0.36f);
        n.furLengthMeters = 0.12f;
        n.furDensity = 32.0f;
        n.furShellCount = 12;
    }
    // 8. Alpha-tested foliage card
    SceneObject& leaves = d.Add("8 Follaje Alpha Test", ShapeType::Box, {xs[7], 0.0f, 1.45f}, {0.75f, 0.02f, 0.75f}, {0.3f, 0.6f, 0.2f});
    leaves.uvScale = glm::vec2(1.0f);
    {
        OgreNode& n = d.Surface(leaves, OgreNodeType::Base, "Hojas");
        n.baseColor = glm::vec3(1.0f);
        n.gsAlphaMode = GsAlphaMode::AlphaTest;
        n.alphaCutoff = 0.5f;
        n.roughness = 0.8f;
        n.wrapDiffuse = 0.5f;
        d.Texture(leaves, texLeaves, 0);
    }
    // Volume haze over the whole row
    SceneObject& haze = d.Add("Bruma Volumétrica", ShapeType::Box, {0.0f, -3.2f, 0.9f}, {9.5f, 0.9f, 0.9f}, {0.6f, 0.7f, 0.9f});
    {
        OgreNode& n = d.Surface(haze, OgreNodeType::Volume, "Bruma");
        n.volumeColor = glm::vec3(0.62f, 0.72f, 0.88f);
        n.volumeDensity = 0.35f;
        n.volumeSoftness = 1.6f;
        n.volumeTurbulence = 0.5f;
    }
}

// ---------------------------------------------------------------------------------------------
// Demo 3: Luz Horneada (LightBaker)
// ---------------------------------------------------------------------------------------------

void BuildBakingDemo(GameBundle& b) {
    DemoBuilder d(b);
    Scene& s = d.S();
    s.name = "OGRE 3 - Luz Horneada (LightBaker)";
    s.cameraTarget = glm::vec3(0.0f, 0.0f, 1.4f);
    s.cameraDistance = 13.0f;
    s.cameraYaw = -1.25f;
    s.cameraPitch = 0.38f;
    BaseSettings(b, OgreShowcasePreset::Ps2Classic);
    auto& og = s.ogreSettings;
    og.preset = OgreShowcasePreset::Custom;
    og.bakeAoStrength = 0.85f;
    og.bakeBounceIntensity = 0.55f;
    og.bakeSoftness = 0.55f;
    og.ambientSkyColor = glm::vec3(0.20f, 0.22f, 0.28f);
    og.ambientGroundColor = glm::vec3(0.11f, 0.10f, 0.09f);
    og.exposure = 1.15f;

    const uint32_t texTiles = d.AddTexture(MakeTilesTexture(1));
    const uint32_t texBrick = d.AddTexture(MakeBrickColorTexture(2));

    d.AddLight("Sol por la Ventana", LightType::Sun, glm::vec3(4.0f, 6.0f, 8.0f), glm::vec3(-0.35f, -0.55f, -0.76f),
               glm::vec3(1.0f, 0.88f, 0.70f), 6.0f, 60.0f, true);
    d.AddLight("Lámpara Cálida", LightType::Point, glm::vec3(-2.2f, -1.2f, 2.6f), glm::vec3(0.0f, 0.0f, -1.0f),
               glm::vec3(1.0f, 0.70f, 0.42f), 14.0f, 9.0f, true);
    SceneObject& spot = d.AddLight("Foco Azul", LightType::Spot, glm::vec3(2.4f, -2.0f, 3.4f), glm::vec3(-0.2f, 0.25f, -0.95f),
                                   glm::vec3(0.45f, 0.65f, 1.0f), 30.0f, 8.0f, true);
    spot.light.spotAngleDeg = 50.0f;
    spot.light.spotBlend = 0.45f;

    auto bakedBase = [&](SceneObject& o, const char* matName, const glm::vec3& color, uint32_t tex, float rough) {
        OgreNode& n = d.Surface(o, OgreNodeType::Base, matName);
        n.baseColor = color;
        n.roughness = rough;
        n.gsSpecular = 0.12f;
        if (tex != 0) d.Texture(o, tex, 0);
        d.Baker(o);
    };

    // Floor, walls and roof are subdivided slabs (0.4 m vertex spacing) so the per-vertex bake can
    // resolve shadows and contact AO across them; the walls are slabs stood up with a 90-degree rotation.
    SceneObject& floor = d.AddMesh("Suelo (malla subdividida)", MakeUvSlab(0, 10.0f, 8.0f, 0.3f, 0.4f, 2.0f), {0, 0, -0.15f}, {0.7f, 0.7f, 0.7f});
    bakedBase(floor, "Suelo Horneado", glm::vec3(0.9f), texTiles, 0.6f);
    SceneObject& back = d.AddMesh("Muro Fondo", MakeUvSlab(0, 10.0f, 3.8f, 0.3f, 0.4f, 1.5f), {0, 4.15f, 1.75f}, {0.7f, 0.5f, 0.4f}, {90, 0, 0});
    bakedBase(back, "Ladrillo Horneado", glm::vec3(0.95f), texBrick, 0.9f);
    SceneObject& left = d.AddMesh("Muro Izquierdo", MakeUvSlab(0, 3.8f, 8.6f, 0.3f, 0.4f, 2.0f), {-5.15f, 0, 1.75f}, {0.8f, 0.78f, 0.72f}, {0, 90, 0});
    bakedBase(left, "Yeso Horneado", glm::vec3(0.82f, 0.80f, 0.74f), 0, 0.9f);
    // Right wall with a window gap (two pieces) so the sun enters the room
    SceneObject& rightA = d.AddMesh("Muro Derecho A", MakeUvSlab(0, 3.8f, 3.8f, 0.3f, 0.4f, 2.0f), {5.15f, -2.4f, 1.75f}, {0.8f, 0.78f, 0.72f}, {0, 90, 0});
    bakedBase(rightA, "Yeso Horneado", glm::vec3(0.82f, 0.80f, 0.74f), 0, 0.9f);
    SceneObject& rightB = d.AddMesh("Muro Derecho B", MakeUvSlab(0, 3.8f, 2.2f, 0.3f, 0.4f, 2.0f), {5.15f, 3.2f, 1.75f}, {0.8f, 0.78f, 0.72f}, {0, 90, 0});
    bakedBase(rightB, "Yeso Horneado", glm::vec3(0.82f, 0.80f, 0.74f), 0, 0.9f);
    SceneObject& roof = d.AddMesh("Techo Parcial", MakeUvSlab(0, 7.3f, 8.6f, 0.24f, 0.4f, 2.0f), {-1.5f, 0.0f, 3.8f}, {0.6f, 0.6f, 0.6f});
    bakedBase(roof, "Techo Horneado", glm::vec3(0.7f, 0.7f, 0.68f), 0, 0.9f);

    const glm::vec3 colPos[2] = {{-1.0f, 1.6f, 1.6f}, {1.8f, 1.6f, 1.6f}};
    for (int i = 0; i < 2; ++i) {
        SceneObject& c = d.Add("Columna " + std::to_string(i + 1), ShapeType::Cylinder, colPos[i], {0.35f, 0.35f, 1.6f}, {0.8f, 0.8f, 0.78f});
        bakedBase(c, "Columna Horneada", glm::vec3(0.85f, 0.83f, 0.78f), 0, 0.8f);
    }
    SceneObject& crate = d.Add("Caja Grande", ShapeType::Box, {-3.2f, 2.4f, 0.6f}, {0.6f, 0.6f, 0.6f}, {0.7f, 0.5f, 0.3f}, {0, 0, 20});
    bakedBase(crate, "Madera Horneada", glm::vec3(0.68f, 0.50f, 0.32f), 0, 0.8f);
    SceneObject& crate2 = d.Add("Caja Pequeña", ShapeType::Box, {-3.0f, 1.3f, 0.35f}, {0.35f, 0.35f, 0.35f}, {0.7f, 0.5f, 0.3f}, {0, 0, -15});
    bakedBase(crate2, "Madera Horneada", glm::vec3(0.62f, 0.46f, 0.30f), 0, 0.8f);
    SceneObject& ball = d.Add("Esfera (AO de contacto)", ShapeType::Sphere, {0.4f, -1.0f, 0.55f}, glm::vec3(0.55f), {0.85f, 0.85f, 0.85f});
    bakedBase(ball, "Esfera Horneada", glm::vec3(0.88f, 0.88f, 0.86f), 0, 0.5f);
    SceneObject& table = d.Add("Mesa", ShapeType::Box, {2.6f, -1.8f, 0.75f}, {0.9f, 0.6f, 0.06f}, {0.5f, 0.35f, 0.2f});
    bakedBase(table, "Mesa Horneada", glm::vec3(0.52f, 0.36f, 0.22f), 0, 0.6f);
    const glm::vec2 legs[4] = {{1.8f, -2.3f}, {3.4f, -2.3f}, {1.8f, -1.3f}, {3.4f, -1.3f}};
    for (int i = 0; i < 4; ++i) {
        SceneObject& leg = d.Add("Pata " + std::to_string(i + 1), ShapeType::Box, {legs[i].x, legs[i].y, 0.35f}, {0.05f, 0.05f, 0.35f}, {0.4f, 0.3f, 0.2f});
        bakedBase(leg, "Mesa Horneada", glm::vec3(0.45f, 0.32f, 0.2f), 0, 0.6f);
    }

    d.BakeAll();
}

// ---------------------------------------------------------------------------------------------
// Demo 4: Atmosfera PS2 (Shadow of the Colossus)
// ---------------------------------------------------------------------------------------------

void BuildAtmosphereDemo(GameBundle& b) {
    DemoBuilder d(b);
    Scene& s = d.S();
    s.name = "OGRE 4 - Atmósfera PS2 (Shadow of the Colossus)";
    s.cameraTarget = glm::vec3(1.0f, 1.0f, 2.2f);
    s.cameraDistance = 22.0f;
    s.cameraYaw = -2.1f;
    s.cameraPitch = 0.12f;
    s.timeline.frameEnd = 240.0f;
    BaseSettings(b, OgreShowcasePreset::ShadowOfTheColossus);
    auto& og = s.ogreSettings;
    og.preset = OgreShowcasePreset::Custom;
    og.ambientSkyColor = glm::vec3(0.34f, 0.38f, 0.48f);
    og.ambientGroundColor = glm::vec3(0.17f, 0.16f, 0.13f);
    og.fogStartMeters = 12.0f;
    og.fogRangeMeters = 75.0f;
    og.fogDensity = 0.80f;
    og.fogColor = glm::vec3(0.70f, 0.72f, 0.74f);
    og.exposure = 1.0f;
    og.bloomIntensity = 0.75f;
    og.bloomThreshold = 0.70f;
    og.bloomTintWarmth = 0.55f;
    og.motionBlurAmount = 0.30f;
    b.ogreBloomIntensity = og.bloomIntensity;
    og.realtimeShadows = true;
    og.shadowMapResolution = 1024;
    og.shadowDistanceMeters = 30.0f;
    og.shadowStrength = 0.75f;
    og.shadowSoftness = 0.6f;

    const uint32_t texGrass = d.AddTexture(MakeGrassTexture(1));
    const uint32_t texRock = d.AddTexture(MakeRockTexture(2));

    // Hazy sky panorama for reflections and the horizon
    LoadedTexture hdri;
    const std::string hdriPath = ProjectPathUtf8("demo_hdri/kloppenheim_02_puresky_1k.exr");
    if (std::filesystem::exists(ProjectPath("demo_hdri/kloppenheim_02_puresky_1k.exr")) && TextureManager::LoadHdriCpu(hdriPath, hdri)) {
        hdri.id = 3;
        hdri.sourcePath.clear();
        const uint32_t envId = d.AddTexture(std::move(hdri));
        d.Environment(envId, "kloppenheim_02_puresky_1k.exr", 0.85f, 200.0f);
    }

    d.AddLight("Sol del Atardecer", LightType::Sun, glm::vec3(-20.0f, 25.0f, 30.0f), glm::vec3(0.62f, -0.45f, -0.64f),
               glm::vec3(1.0f, 0.86f, 0.66f), 4.2f, 120.0f, true);

    // Rolling plain with a shallow basin for the shrine pond, rising toward the horizon
    const glm::vec2 pondCenter(-8.0f, -5.0f);
    auto hills = [pondCenter](float x, float y) {
        const float r = std::sqrt(x * x + y * y);
        const float bowl = std::clamp((r - 18.0f) / 40.0f, 0.0f, 1.0f);
        const glm::vec2 dp = glm::vec2(x, y) - pondCenter;
        const float basin = std::exp(-glm::dot(dp, dp) / 14.0f);
        return 0.9f * std::sin(x * 0.11f) * std::cos(y * 0.09f) + 0.5f * std::sin(x * 0.27f + y * 0.19f) +
               bowl * bowl * 9.0f - basin * 1.2f;
    };
    constexpr float kTerrainZ = -0.6f;
    auto groundAt = [&](float x, float y) { return hills(x, y) + kTerrainZ; };
    SceneObject& terrain = d.AddMesh("Llanura (malla con UV)", MakeUvTerrain(0, 140.0f, 70, 4.0f, hills),
                                     {0.0f, 0.0f, kTerrainZ}, {0.4f, 0.45f, 0.25f});
    {
        OgreNode& n = d.Surface(terrain, OgreNodeType::Base, "Pradera");
        n.baseColor = glm::vec3(1.0f);
        n.roughness = 0.9f;
        n.gsSpecular = 0.05f;
        n.detailGrit = 0.5f;
        d.Texture(terrain, texGrass, 0);
    }

    // Distant monoliths fading into the fog
    const glm::vec4 monoliths[7] = {
        {-10.0f, 14.0f, 6.0f, 1.2f}, {12.0f, 20.0f, 9.0f, 1.6f}, {-24.0f, 30.0f, 12.0f, 2.0f}, {30.0f, 38.0f, 14.0f, 2.2f},
        {-40.0f, 44.0f, 16.0f, 2.6f}, {5.0f, 52.0f, 18.0f, 3.0f}, {48.0f, 10.0f, 10.0f, 1.8f}};
    for (int i = 0; i < 7; ++i) {
        const glm::vec4 m = monoliths[i];
        SceneObject& mo = d.Add("Monolito " + std::to_string(i + 1), ShapeType::Box, {m.x, m.y, groundAt(m.x, m.y) - 0.5f + m.z * 0.5f},
                                {m.w, m.w * 0.8f, m.z * 0.5f}, {0.5f, 0.5f, 0.48f}, {0, 6.0f * (i % 3 - 1), 12.0f * i});
        mo.uvScale = glm::vec2(0.5f, 1.0f / (m.z * 0.25f));
        OgreNode& n = d.Surface(mo, OgreNodeType::Base, "Roca Antigua");
        n.baseColor = glm::vec3(0.95f);
        n.roughness = 0.85f;
        n.gsSpecular = 0.08f;
        d.Texture(mo, texRock, 0);
    }

    // A small "colossus": furry body with stone armour plates (SotC fur shells + rock)
    const float colossusZ = groundAt(4.0f, 2.0f);
    SceneObject& body = d.Add("Coloso - Pelaje", ShapeType::Capsule, {4.0f, 2.0f, colossusZ + 2.6f}, {1.3f, 1.3f, 1.4f}, {0.4f, 0.35f, 0.3f}, {0, 70, 25});
    {
        OgreNode& n = d.Surface(body, OgreNodeType::Fur, "Pelaje del Coloso");
        n.furRootColor = glm::vec3(0.14f, 0.11f, 0.08f);
        n.furTipColor = glm::vec3(0.52f, 0.44f, 0.33f);
        n.furLengthMeters = 0.22f;
        n.furDensity = 22.0f;
        n.furShellCount = 10;
        n.furGravityDroop = 0.5f;
    }
    const glm::vec3 legPos[4] = {{2.6f, 1.2f, 0.9f}, {2.9f, 3.0f, 0.9f}, {5.2f, 1.0f, 0.9f}, {5.4f, 2.9f, 0.9f}};
    for (int i = 0; i < 4; ++i) {
        const glm::vec3 lp(legPos[i].x, legPos[i].y, groundAt(legPos[i].x, legPos[i].y) + 0.8f);
        SceneObject& leg = d.Add("Coloso - Pata " + std::to_string(i + 1), ShapeType::Cylinder, lp, {0.45f, 0.45f, 0.95f}, {0.5f, 0.48f, 0.45f});
        OgreNode& n = d.Surface(leg, OgreNodeType::Base, "Armadura de Piedra");
        n.baseColor = glm::vec3(0.9f);
        n.roughness = 0.8f;
        d.Texture(leg, texRock, 0);
    }
    SceneObject& head = d.Add("Coloso - Cabeza", ShapeType::Box, {6.1f, 2.3f, colossusZ + 3.5f}, {0.6f, 0.55f, 0.5f}, {0.5f, 0.48f, 0.45f}, {0, -10, 25});
    {
        OgreNode& n = d.Surface(head, OgreNodeType::Base, "Máscara de Piedra");
        n.baseColor = glm::vec3(0.9f);
        n.roughness = 0.7f;
        n.rimBoost = 0.5f;
        d.Texture(head, texRock, 0);
    }
    SceneObject& eye = d.Add("Coloso - Ojo", ShapeType::Sphere, {6.72f, 2.55f, colossusZ + 3.6f}, glm::vec3(0.14f), {0.5f, 0.8f, 1.0f});
    {
        OgreNode& n = d.Surface(eye, OgreNodeType::Emissive, "Ojo Brillante");
        n.emissiveColor = glm::vec3(0.55f, 0.85f, 1.0f);
        n.emissiveIntensity = 3.0f;
        n.emissivePulseHz = 0.25f;
    }

    // Shrine pond (water) and god rays through the haze
    SceneObject& pond = d.Add("Estanque", ShapeType::Box, {pondCenter.x, pondCenter.y, groundAt(pondCenter.x, pondCenter.y) + 0.55f},
                              {3.2f, 3.2f, 0.04f}, {0.1f, 0.3f, 0.4f});
    {
        OgreNode& n = d.Surface(pond, OgreNodeType::Water, "Agua del Santuario");
        n.waterDeepColor = glm::vec3(0.05f, 0.18f, 0.26f);
        n.waterShallowColor = glm::vec3(0.30f, 0.55f, 0.58f);
        n.alpha = 0.7f;
        n.gsSpecular = 0.7f;
    }
    SceneObject& rays = d.Add("Rayos de Luz (GodRay)", ShapeType::GodRay, {-3.0f, 9.0f, 7.0f}, {7.0f, 5.0f, 7.0f}, {1.0f, 0.9f, 0.7f});
    rays.godRay.color = glm::vec3(1.0f, 0.88f, 0.66f);
    rays.godRay.intensity = 0.7f;
    rays.godRay.beamDensity = 0.6f;
}


// ---------------------------------------------------------------------------------------------
// Demo 5: GodRays Volumetricos
// ---------------------------------------------------------------------------------------------

void BuildGodRaysDemo(GameBundle& b) {
    DemoBuilder d(b);
    Scene& s = d.S();
    s.name = "OGRE 5 - GodRays Volumétricos";
    s.cameraTarget = glm::vec3(2.5f, 1.5f, 2.4f);
    s.cameraDistance = 8.5f;
    s.cameraYaw = 3.55f;
    s.cameraPitch = 0.06f;
    s.timeline.frameEnd = 240.0f;
    BaseSettings(b, OgreShowcasePreset::Ps2Classic);
    auto& og = s.ogreSettings;
    og.preset = OgreShowcasePreset::Custom;
    og.ambientSkyColor = glm::vec3(0.10f, 0.11f, 0.15f);
    og.ambientGroundColor = glm::vec3(0.07f, 0.06f, 0.05f);
    og.exposure = 1.05f;
    og.bloomIntensity = 0.55f;
    og.bloomThreshold = 0.72f;
    og.bloomTintWarmth = 0.45f;
    b.ogreBloomIntensity = og.bloomIntensity;
    og.realtimeShadows = true;
    og.shadowMapResolution = 1024;
    og.shadowDistanceMeters = 24.0f;
    og.shadowStrength = 0.92f;
    og.shadowSoftness = 0.35f;
    og.fogStartMeters = 30.0f;
    og.fogRangeMeters = 60.0f;

    const uint32_t texTiles = d.AddTexture(MakeTilesTexture(1));
    const uint32_t texBrick = d.AddTexture(MakeBrickColorTexture(2));

    // Low afternoon sun behind the window wall (+Y): it is the shadow-casting light, so the god rays
    // align to it and are cut by the wall, the window bars and the columns.
    d.AddLight("Sol de la Tarde", LightType::Sun, glm::vec3(3.0f, 16.0f, 12.0f), glm::vec3(-0.22f, -0.78f, -0.58f),
               glm::vec3(1.0f, 0.84f, 0.62f), 5.0f, 80.0f, true);

    auto surface = [&](SceneObject& o, const char* matName, const glm::vec3& color, uint32_t tex, float rough) {
        OgreNode& n = d.Surface(o, OgreNodeType::Base, matName);
        n.baseColor = color;
        n.roughness = rough;
        n.gsSpecular = 0.10f;
        if (tex != 0) d.Texture(o, tex, 0);
    };

    // Hall: 14 x 10 m, 6 m high, closed by a roof so the sun only enters through the windows
    SceneObject& floor = d.Add("Suelo de la Nave", ShapeType::Box, {0, 0, -0.2f}, {9.0f, 7.0f, 0.2f}, {0.7f, 0.7f, 0.7f});
    surface(floor, "Baldosas", glm::vec3(0.85f), texTiles, 0.7f);
    SceneObject& roof = d.Add("Techo", ShapeType::Box, {0, 0, 6.2f}, {7.4f, 5.4f, 0.2f}, {0.5f, 0.5f, 0.5f});
    surface(roof, "Techo de Piedra", glm::vec3(0.45f), 0, 0.9f);
    for (int side = -1; side <= 1; side += 2) {
        SceneObject& w = d.Add(side < 0 ? "Muro Izquierdo" : "Muro Derecho", ShapeType::Box,
                               {7.15f * static_cast<float>(side), 0.0f, 3.0f}, {0.15f, 5.3f, 3.0f}, {0.6f, 0.4f, 0.3f});
        surface(w, "Ladrillo", glm::vec3(0.9f), texBrick, 0.9f);
    }

    // Window wall (y = +5) built from pieces around three tall windows
    const float wy = 5.15f;
    auto wallPiece = [&](const std::string& name, float x0, float x1, float z0, float z1) {
        SceneObject& w = d.Add(name, ShapeType::Box, {(x0 + x1) * 0.5f, wy, (z0 + z1) * 0.5f},
                               {(x1 - x0) * 0.5f, 0.15f, (z1 - z0) * 0.5f}, {0.6f, 0.4f, 0.3f});
        surface(w, "Ladrillo", glm::vec3(0.9f), texBrick, 0.9f);
    };
    wallPiece("Muro Ventanas - Zócalo", -7.3f, 7.3f, 0.0f, 1.6f);
    wallPiece("Muro Ventanas - Dintel", -7.3f, 7.3f, 4.8f, 6.0f);
    const float winX[3] = {-4.0f, 0.0f, 4.0f};
    const float winHalf = 0.8f;
    wallPiece("Muro Ventanas - Pilar 1", -7.3f, winX[0] - winHalf, 1.6f, 4.8f);
    wallPiece("Muro Ventanas - Pilar 2", winX[0] + winHalf, winX[1] - winHalf, 1.6f, 4.8f);
    wallPiece("Muro Ventanas - Pilar 3", winX[1] + winHalf, winX[2] - winHalf, 1.6f, 4.8f);
    wallPiece("Muro Ventanas - Pilar 4", winX[2] + winHalf, 7.3f, 1.6f, 4.8f);
    for (int i = 0; i < 3; ++i) {
        SceneObject& v = d.Add("Ventana " + std::to_string(i + 1) + " - Parteluz", ShapeType::Box,
                               {winX[i], wy, 3.2f}, {0.05f, 0.08f, 1.6f}, {0.2f, 0.15f, 0.1f});
        surface(v, "Hierro", glm::vec3(0.18f, 0.15f, 0.12f), 0, 0.6f);
        SceneObject& h = d.Add("Ventana " + std::to_string(i + 1) + " - Travesaño", ShapeType::Box,
                               {winX[i], wy, 3.4f}, {winHalf, 0.08f, 0.05f}, {0.2f, 0.15f, 0.1f});
        surface(h, "Hierro", glm::vec3(0.18f, 0.15f, 0.12f), 0, 0.6f);
    }

    // Columns that stand in the light and cut the beams
    const glm::vec2 colPos[4] = {{-2.0f, 1.2f}, {2.0f, 1.2f}, {-2.0f, -2.2f}, {2.0f, -2.2f}};
    for (int i = 0; i < 4; ++i) {
        SceneObject& c = d.Add("Columna " + std::to_string(i + 1), ShapeType::Cylinder, {colPos[i].x, colPos[i].y, 3.0f},
                               {0.32f, 0.32f, 3.0f}, {0.8f, 0.78f, 0.72f});
        surface(c, "Columna de Piedra", glm::vec3(0.80f, 0.77f, 0.70f), 0, 0.8f);
    }
    SceneObject& altar = d.Add("Altar", ShapeType::Box, {0.0f, -3.4f, 0.5f}, {1.2f, 0.6f, 0.5f}, {0.6f, 0.55f, 0.5f});
    surface(altar, "Piedra del Altar", glm::vec3(0.70f, 0.66f, 0.60f), 0, 0.8f);

    // The volume fills the hall; the beams appear only where the sun really reaches
    SceneObject& rays = d.Add("Haces de Luz (GodRay)", ShapeType::GodRay, {0.0f, 0.0f, 3.0f}, {7.0f, 5.0f, 3.0f}, {1.0f, 0.9f, 0.7f});
    rays.godRay.color = glm::vec3(1.0f, 0.86f, 0.62f);
    rays.godRay.intensity = 2.2f;
    rays.godRay.beamDensity = 0.55f;
    rays.godRay.edgeSoftness = 0.25f;
    rays.godRay.dustSpeed = 0.6f;
    rays.godRay.alignToSunLight = true;
}

} // namespace

const char* OgreDemoTitle(int demoIndex) {
    switch (demoIndex) {
    case 0: return "Luces y Sombras";
    case 1: return "Galería de Materiales";
    case 2: return "Luz Horneada";
    case 3: return "Atmósfera PS2";
    case 4: return "GodRays Volumétricos";
    default: return "";
    }
}

const char* OgreDemoDescription(int demoIndex) {
    switch (demoIndex) {
    case 0: return "Sol con sombra en tiempo real, foco con Spot Blend, luces de color animadas y brillos que siguen a la luz real.";
    case 1: return "Todos los nodos: pintura Clear Coat, metales con textura, vidrio, agua, emisivo, pelaje, volumen, follaje, normal map, UV y HDRI.";
    case 2: return "Habitación horneada con AO hemisférica, penumbra suave y rebote de luz (LightBaker).";
    case 3: return "Llanura estilo Shadow of the Colossus: coloso con pelaje, niebla a distancia, GodRays, bloom y terreno con UV.";
    case 4: return "Nave de piedra: el sol entra por las ventanas y los haces volumétricos se cortan con los muros, los barrotes y las columnas.";
    default: return "";
    }
}

const char* OgreDemoFileName(int demoIndex) {
    switch (demoIndex) {
    case 0: return "ogre_1_luces_sombras.oge";
    case 1: return "ogre_2_materiales.oge";
    case 2: return "ogre_3_luz_horneada.oge";
    case 3: return "ogre_4_atmosfera_ps2.oge";
    case 4: return "ogre_5_godrays.oge";
    default: return "";
    }
}

bool CreateOgreDemoBundle(int demoIndex, GameBundle& outBundle, std::string* outError) {
    outBundle = GameBundle{};
    switch (demoIndex) {
    case 0: BuildLightsDemo(outBundle); break;
    case 1: BuildMaterialsDemo(outBundle); break;
    case 2: BuildBakingDemo(outBundle); break;
    case 3: BuildAtmosphereDemo(outBundle); break;
    case 4: BuildGodRaysDemo(outBundle); break;
    default:
        if (outError) *outError = "Demo OGRE inexistente.";
        return false;
    }
    outBundle.gameTitle = outBundle.scene.name;
    EvaluateSceneAtFrame(outBundle.scene, outBundle.scene.timeline.currentFrame);
    return true;
}

} // namespace oge
