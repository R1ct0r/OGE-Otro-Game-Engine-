// City drawing: blocks, cars, pedestrians and the lights of the night.

#include "render/renderer.hpp"

#include "procgen/city_world.hpp"
#include "render/renderer_internal.hpp"
#include "render/world_shader.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <future>
#include <string>

namespace oge {

using namespace render_detail;

namespace {

constexpr GLenum kTextureArray = 0x8C1A; // GL_TEXTURE_2D_ARRAY
constexpr float kLifeDistance = 190.0f;

// Compiled twice: still geometry, and instances (cars and people)
const char* kCityVs = R"(
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec4 aNormal;    // w: side of the limb, or centre of the wheel
layout (location = 2) in vec2 aUv;
layout (location = 3) in vec4 aColor;
layout (location = 4) in vec4 aMisc;      // Layer, surface, seed, glow
#ifdef INSTANCED
layout (location = 5) in vec4 iPosYaw;
layout (location = 6) in vec4 iPose;      // Cars: pitch, steering, metres rolled, fade. People: step, pace, seed, fade
layout (location = 7) in vec4 iColor;     // w: lights that are on
uniform int uPeople;
uniform float uWheel;
uniform float uSize;           // People made by the user: size compared with the built-in ones
#endif
uniform mat4 uViewProj;
uniform mat4 uShadowViewProj;
uniform vec3 uCameraPos;
uniform vec3 uLightTint;
uniform float uTime;
uniform float uWind;
#pragma oge_lighting
out vec3 vPos;
out vec3 vNormal;
out vec2 vUv;
out vec4 vColor;
flat out vec4 vMisc;
out vec3 vLight;
out vec3 vSun;
out vec4 vShadowCoord;
out float vFade;
flat out float vLamps;
vec2 Turn(vec2 p, float a) { float c = cos(a), s = sin(a); return vec2(c * p.x - s * p.y, s * p.x + c * p.y); }
float Hash(float n) { return fract(sin(n * 12.9898) * 43758.5453); }
void main() {
    vec3 p = aPos, N = normalize(aNormal.xyz);
    vColor = vec4(aColor.rgb * 1.9922, aColor.a);
    vFade = 1.0;
    vLamps = 0.0;
    int kind = int(aMisc.y + 0.5);
#ifdef INSTANCED
    vFade = iPose.w;
    if (uPeople == 1) {
        p /= uSize;
        float side = aNormal.w, amp = clamp(iPose.y / 1.3, 0.0, 1.2), swing = sin(iPose.x) * side * amp;
        if (kind == K_Leg || kind == K_Shoe || kind == K_OwnLeg) {          // Legs and shoes: hip and knee
            float knee = max(0.0, cos(iPose.x) * side) * 0.75 * amp;
            if (p.z < 0.48) { vec2 q = Turn(p.xz - vec2(0.0, 0.50), -knee); p.xz = q + vec2(0.0, 0.50); }
            p.xz = Turn(p.xz - vec2(0.0, 0.92), swing * 0.52) + vec2(0.0, 0.92);
        } else if (kind == K_Arm || kind == K_Forearm || kind == K_OwnArm) {   // Arms
            if (p.z < 1.12) p.x += (1.14 - p.z) * (0.22 + 0.2 * amp);
            p.xz = Turn(p.xz - vec2(0.0, 1.42), -swing * 0.42) + vec2(0.0, 1.42);
        }
        p.z += abs(cos(iPose.x)) * 0.025 * amp;
        p *= uSize;
        float s = iPose.z;
        p *= 0.93 + 0.11 * Hash(s + 1.0);
        vec3 skin = mix(vec3(0.82, 0.60, 0.46), vec3(0.34, 0.21, 0.15), Hash(s + 2.0) * Hash(s + 7.0) * 1.3);
        float t = Hash(s + 3.0);
        vec3 trousers = t < 0.4 ? vec3(0.16, 0.20, 0.32) : t < 0.7 ? vec3(0.13, 0.12, 0.13) : vec3(0.46, 0.38, 0.28);
        float h = Hash(s + 4.0);
        vec3 hair = h < 0.5 ? vec3(0.08, 0.06, 0.05) : h < 0.8 ? vec3(0.24, 0.14, 0.08) : vec3(0.58, 0.44, 0.22);
        if (kind < K_OwnBody) vColor.rgb = (kind == K_Skin || kind == K_Forearm) ? skin : (kind == K_Shirt || kind == K_Arm) ? iColor.rgb : (kind == K_Trousers || kind == K_Leg) ? trousers : kind == K_Hair ? hair : vec3(0.12);
    } else {
        if (kind == K_WheelFront || kind == K_WheelRear) {
            vec2 c = aUv;
            float a = -iPose.z / uWheel;
            p.xz = Turn(p.xz - c, a) + c;
            N.xz = Turn(N.xz, a);
            if (kind == K_WheelFront) {
                vec2 m = vec2(c.x, aNormal.w * 127.0 / 63.0);
                p.xy = Turn(p.xy - m, iPose.y) + m;
                N.xy = Turn(N.xy, iPose.y);
            }
        }
        if (kind == K_Paint) vColor.rgb *= iColor.rgb;
        vLamps = iColor.w;
    }
    if (uPeople == 0) {
        p.xz = Turn(p.xz, iPose.x);
        N.xz = Turn(N.xz, iPose.x);
    }
    p.xy = Turn(p.xy, iPosYaw.w);
    N.xy = Turn(N.xy, iPosYaw.w);
    p += iPosYaw.xyz;
#else
    if (kind == K_Leaf) p.xy += vec2(0.8, 0.45) * sin(uTime * 1.5 + p.x * 0.4 + p.y * 0.3) * aUv.x * uWind * 0.22;
#endif
    vec3 keyDir, keyColor;
    ComputeEmotionEngineLighting(p, N, vLight, vSun, keyDir, keyColor);
    if (uLightCount == 0) vLight *= uLightTint;
    vPos = p;
    vNormal = N;
    vUv = aUv;
    vMisc = aMisc;
    vShadowCoord = uShadowViewProj * vec4(p, 1.0);
    gl_Position = uViewProj * vec4(p, 1.0);
}
)";

const char* kCityFs = R"(
in vec3 vPos;
in vec3 vNormal;
in vec2 vUv;
in vec4 vColor;
flat in vec4 vMisc;
in vec3 vLight;
in vec3 vSun;
in vec4 vShadowCoord;
in float vFade;
flat in float vLamps;
uniform sampler2DArray uCity;
uniform sampler2DArray uOwn;    // Textures made by the user: layers from 128
uniform int uDepthOnly;
uniform vec3 uCameraPos;
uniform vec3 uHaze;
uniform vec3 uSkyTop;
uniform vec2 uHazeRange;
uniform vec3 uGroundTint;
uniform float uSnow;
uniform float uWet;
uniform float uNight;
uniform float uLit;            // Share of windows with light
uniform float uTime;
uniform vec2 uFadeRange;       // Small things dissolve at this distance
uniform vec4 uSignal;          // Time, green seconds, yellow, all red
uniform int uSignalsOn;
out vec4 FragColor;
#pragma finish
#pragma shadow
float Hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
vec3 Sky(vec3 d) { return mix(uHaze, uSkyTop, smoothstep(-0.05, 0.6, d.z)); }
void main() {
    int kind = int(vMisc.y + 0.5);
    vec2 uv = vUv;
    if (kind == K_Water && vMisc.x < 127.5) uv += vec2(sin(uTime * 0.7 + vPos.y), cos(uTime * 0.6 + vPos.x)) * 0.02 + uTime * 0.01;
    bool painted = kind < K_Paint || kind >= K_OwnBody;
    vec2 dx = dFdx(uv), dy = dFdy(uv);
    vec4 t = painted ? texture(uCity, vec3(uv, vMisc.x)) : vec4(1.0);
    if (painted && vMisc.x > 127.5) t = textureGrad(uOwn, vec3(uv, vMisc.x - 128.0), dx, dy);
    if (vMisc.x > 127.5 && vMisc.z > 1.5 && (kind == K_Cutout || kind == K_Sign || kind == K_Water)) { // Animated texture
        float f = fract(uTime * 10.0 / max(vMisc.w, 1.0)) * vMisc.z, a = min(floor(f), vMisc.z - 1.0), first = vMisc.x - 128.0;
        t = mix(textureGrad(uOwn, vec3(uv, first + a), dx, dy), textureGrad(uOwn, vec3(uv, first + mod(a + 1.0, vMisc.z)), dx, dy), clamp(f - a, 0.0, 1.0));
    }
    if ((kind == K_Cutout || kind == K_Leaf || kind >= K_OwnBody) && t.a < 0.45) discard;
    float grain = Bayer4x4(ivec2(gl_FragCoord.xy)) + 0.53125;
    float dist = distance(uCameraPos, vPos);
    if (grain > min(vFade, 1.0 - smoothstep(uFadeRange.x, uFadeRange.y, dist)) + 0.001) discard;
    if (uDepthOnly == 1) { FragColor = vec4(1.0); return; }
    vec3 N = normalize(vNormal), V = (uCameraPos - vPos) / max(dist, 1e-3);
    vec3 light = vLight + vSun * SunVisible(vShadowCoord);
    float occlusion = mix(0.42, 1.0, vColor.a);
    vec3 col = t.rgb * vColor.rgb, glow = vec3(0.0);
    float snow = uSnow * smoothstep(0.55, 0.9, N.z);
    float facing = clamp(dot(N, V), 0.0, 1.0), rim = pow(1.0 - facing, 3.0);
    vec3 R = reflect(-V, N);
    if (kind == K_Wall) {
        float glass = 1.0 - smoothstep(0.72, 0.97, t.a);
        col = t.rgb * mix(vColor.rgb, vec3(1.0), glass);
        vec2 cell = floor(uv * 2.0) + vec2(vMisc.z, vMisc.z * 0.37 + vMisc.x);
        float shop = vMisc.w / 255.0, h = Hash(shop > 0.5 ? vec2(vMisc.z, vMisc.x) : cell);
        float lit = step(h, uLit * mix(1.0, 1.9, shop) + step(0.5, shop) * 0.35 * step(0.1, uLit)) * uNight * glass;
        vec3 lamp = mix(vec3(1.0, 0.72, 0.38), vec3(0.80, 0.90, 1.0), step(0.78, fract(h * 37.0)));
        glow += lamp * lit * (0.10 + t.rgb * 1.5) * (0.4 + 0.45 * fract(h * 91.0));
        col = mix(col, Sky(R) * (0.25 + 0.75 * light), glass * (0.16 + 0.55 * rim) * (1.0 - lit));
    } else if (kind == K_Sign) {
        glow += t.rgb * vColor.rgb * uNight * 0.85;
    } else if (kind == K_Road) {
        snow *= 0.55;
        col *= 1.0 - 0.38 * uWet;
        col = mix(col, Sky(R) * (0.2 + 0.8 * light), uWet * (0.10 + 0.55 * rim));
    } else if (kind == K_Grass) {
        col *= uGroundTint * 0.80;
    } else if (kind == K_Neon) {
        float flick = 0.93 + 0.07 * sin(uTime * 9.0 + vPos.x * 3.0);
        glow += vColor.rgb * mix(0.22, 1.35, uNight) * flick;
    } else if (kind == K_Water) {
        col = mix(col * 0.65, Sky(R) * (0.3 + 0.7 * light), 0.3 + 0.5 * rim);
    } else if (kind == K_Signal) {
        // Same formula as CitySignalState()
        int code = int(vMisc.w + 0.5), lampId = code & 7, axis = code >> 3;
        float part = uSignal.y + uSignal.z + uSignal.w, cycle = 2.0 * part;
        float s = mod(uSignal.x + cycle * vMisc.z / 16.0 + (axis == 1 ? part : 0.0), cycle);
        int on = s < uSignal.y ? 2 : (s < uSignal.y + uSignal.z ? 1 : 0);
        float k = uSignalsOn == 1 ? float(on == lampId) : float(lampId == 1) * step(0.5, fract(uTime * 0.9));
        col = vColor.rgb * 0.12;
        glow += vColor.rgb * k * 1.5;
    } else if (kind == K_Paint) {                                        // Bodywork
        col = mix(col, Sky(R) * (0.25 + 0.75 * light), 0.10 + 0.45 * rim);
        glow += vSun * pow(max(dot(R, normalize(vec3(0.5, -0.4, 0.75))), 0.0), 40.0) * 0.35;
    } else if (kind == K_Tinted) {                                        // Polarized glass: nobody can look inside
        vec3 film = mix(vec3(0.012, 0.014, 0.022), vec3(0.05, 0.03, 0.09), rim);
        col = film + Sky(R) * (0.10 + 0.55 * rim) * (0.15 + 0.85 * clamp(light, 0.0, 1.0)) * mix(vec3(0.75, 0.85, 1.0), vec3(0.95, 0.80, 1.0), facing);
        light = vec3(1.0);
        snow = 0.0;
    } else if (kind == K_Headlight) {
        int lamps = int(vLamps + 0.5);
        bool turnOn = (lamps & (vMisc.z > 0.5 ? 2 : 4)) != 0 && fract(uTime * 1.4) < 0.5;
        glow += vec3(1.0, 0.95, 0.80) * ((lamps & 8) != 0 ? 1.4 : 0.0) + (turnOn ? vec3(1.0, 0.5, 0.05) : vec3(0.0));
    } else if (kind == K_Taillight) {
        int lamps = int(vLamps + 0.5);
        bool turnOn = (lamps & (vMisc.z > 0.5 ? 2 : 4)) != 0 && fract(uTime * 1.4) < 0.5;
        glow += vec3(1.0, 0.07, 0.04) * ((lamps & 1) != 0 ? 1.3 : (lamps & 8) != 0 ? 0.45 : 0.0) + (turnOn ? vec3(1.0, 0.42, 0.03) : vec3(0.0));
    } else if (kind == K_Siren) {
        int lamps = int(vLamps + 0.5);
        if ((lamps & 16) != 0) glow += vColor.rgb * step(0.5, fract(uTime * 2.2 + vMisc.z * 0.5)) * 1.6;
    }
    col = mix(col, vec3(0.86, 0.90, 0.95), snow * 0.9);
    col = col * light * occlusion + glow;
    float fog = smoothstep(uHazeRange.x, uHazeRange.y, dist);
    FragColor = vec4(Finish(mix(col, uHaze, fog)), 1.0);
}
)";

// Pools of light, halos and headlight beams
const char* kGlowVs = R"(
#version 330 core
layout (location = 0) in vec4 aPos;       // w: shape
layout (location = 1) in vec2 aUv;
layout (location = 2) in vec3 aColor;
uniform mat4 uViewProj;
uniform vec3 uCameraPos;
out vec2 vUv;
out vec3 vColor;
out float vShape;
out float vDist;
void main() {
    vUv = aUv;
    vColor = aColor;
    vShape = aPos.w;
    vDist = distance(uCameraPos, aPos.xyz);
    gl_Position = uViewProj * vec4(aPos.xyz, 1.0);
}
)";

const char* kGlowFs = R"(
#version 330 core
in vec2 vUv;
in vec3 vColor;
in float vShape;
in float vDist;
uniform vec2 uHazeRange;
out vec4 FragColor;
void main() {
    float r = length(vUv), k;
    if (vShape < 0.5) k = pow(max(1.0 - r, 0.0), 2.0) + 0.6 * pow(max(1.0 - r * 3.0, 0.0), 2.0);      // Halo
    else if (vShape < 1.5) k = pow(max(1.0 - r * r, 0.0), 1.6);                                        // Pool on the ground
    else {                                                                                             // Headlights
        float along = vUv.y, wide = 0.16 + 0.55 * along;
        k = smoothstep(wide, wide * 0.25, abs(vUv.x)) * smoothstep(0.0, 0.12, along) * pow(1.0 - along, 1.5);
    }
    FragColor = vec4(vColor * k * (1.0 - smoothstep(uHazeRange.x, uHazeRange.y, vDist)), 1.0);
}
)";

/// Same numbers as CityKindOfSurface.
std::string SurfaceNames() {
    static const char* kNames[] = {"Wall", "Cutout", "Sign", "Road", "Grass", "Neon", "Water", "Leaf", "Signal", "Paint", "Tinted", "Headlight", "Taillight", "WheelFront", "WheelRear", "Chrome", "Siren", "Trim", "Skin", "Shirt", "Trousers", "Hair", "Arm", "Forearm", "Leg", "Shoe", "OwnBody", "OwnArm", "OwnLeg"};
    std::string s;
    int i = 0;
    for (const char* n : kNames) s += "#define K_" + std::string(n) + " " + std::to_string(i++) + "\n";
    return s;
}

struct GlowVertex {
    glm::vec4 pos;
    glm::vec2 uv;
    glm::vec3 color;
};

struct CityInstance {
    glm::vec4 posYaw, pose, color;
};

struct CityMeshGpu {
    GLuint vao = 0, vbo = 0;
    GLsizei baseIndices = 0, detailIndices = 0, ownIndices = 0, ownDetailIndices = 0;
    uint32_t lastFrame = 0;
};

void CityAttributes() {
    constexpr GLsizei s = sizeof(CityVertex);
    auto attr = [&](GLuint i, int n, GLenum type, GLboolean norm, size_t off) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, n, type, norm, s, reinterpret_cast<const void*>(off));
    };
    attr(0, 3, GL_FLOAT, GL_FALSE, offsetof(CityVertex, pos));
    attr(1, 4, GL_BYTE, GL_TRUE, offsetof(CityVertex, normal));
    attr(2, 2, GL_FLOAT, GL_FALSE, offsetof(CityVertex, uv));
    attr(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, offsetof(CityVertex, color));
    attr(4, 4, GL_UNSIGNED_BYTE, GL_FALSE, offsetof(CityVertex, misc));
}

} // namespace

struct CityRenderData {
    Shader still, moving, glow;
    bool ready = false;
    GLuint textures = 0, ebo = 0, instanceVbo = 0, glowVao = 0, glowVbo = 0;
    GLsizei quads = 0;
    std::unordered_map<uint32_t, CityMeshGpu> cells;
    /// Cars, then people. Each one near and far.
    struct Walker {
        CityMeshGpu mesh[2];
        float wheel = 1.0f, size = 1.0f;
        bool car = false, own = false;
    };
    std::vector<Walker> life;
    std::array<size_t, static_cast<size_t>(kCityVehicleCount)> firstCar{};
    size_t firstPerson = 0;
    std::vector<std::vector<CityInstance>> batches;
    uint32_t kit = 0;
    GLuint own = 0;
    std::vector<CityInstance> merged;
    std::vector<GlowVertex> lights;
    uint32_t frame = 0;
    bool ogre = true;
    float time = 0.0f;

    /// Index buffer shared by every mesh: they are all made of quads.
    void ReserveQuads(size_t n) {
        if (static_cast<size_t>(quads) >= n) return;
        quads = static_cast<GLsizei>(std::max<size_t>(n + n / 2, 20000));
        std::vector<uint32_t> idx;
        idx.reserve(static_cast<size_t>(quads) * 6);
        for (uint32_t q = 0; q < static_cast<uint32_t>(quads); ++q) {
            for (uint32_t k : {0u, 1u, 2u, 0u, 2u, 3u}) idx.push_back(q * 4 + k);
        }
        glBindVertexArray(0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * 4), idx.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    }

    CityMeshGpu Upload(const std::vector<CityVertex>& a, const std::vector<CityVertex>& b = {}, const std::vector<CityVertex>& own_ = {}, const std::vector<CityVertex>& ownDetail = {}) {
        ReserveQuads((a.size() + b.size() + own_.size() + ownDetail.size()) / 4);
        CityMeshGpu m;
        glGenVertexArrays(1, &m.vao);
        glGenBuffers(1, &m.vbo);
        glBindVertexArray(m.vao);
        glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
        std::vector<CityVertex> all(a);
        for (const auto* v : {&b, &own_, &ownDetail}) all.insert(all.end(), v->begin(), v->end());
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(all.size() * sizeof(CityVertex)), all.data(), GL_STATIC_DRAW);
        CityAttributes();
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
        glBindVertexArray(0);
        m.baseIndices = static_cast<GLsizei>(a.size() / 4 * 6);
        m.detailIndices = static_cast<GLsizei>(b.size() / 4 * 6);
        m.ownIndices = static_cast<GLsizei>(own_.size() / 4 * 6);
        m.ownDetailIndices = static_cast<GLsizei>(ownDetail.size() / 4 * 6);
        return m;
    }

    bool Initialize() {
        const std::string head = "#version 330 core\n" + SurfaceNames(), inst = head + "#define INSTANCED\n";
        static_assert(kCkPaint == 9 && kCkOwnLeg == 28, "SurfaceNames() is out of date");
        if (!CompileWorldShader(still, head + kCityVs, head + kCityFs) || !CompileWorldShader(moving, inst + kCityVs, head + kCityFs) ||
            !CompileWorldShader(glow, kGlowVs, kGlowFs)) {
            return false;
        }
        glGenBuffers(1, &ebo);
        ReserveQuads(40000);
        glGenBuffers(1, &instanceVbo);
        glGenVertexArrays(1, &glowVao);
        glGenBuffers(1, &glowVbo);
        glBindVertexArray(glowVao);
        glBindBuffer(GL_ARRAY_BUFFER, glowVbo);
        const int sizes[3] = {4, 2, 3};
        const size_t offs[3] = {offsetof(GlowVertex, pos), offsetof(GlowVertex, uv), offsetof(GlowVertex, color)};
        for (GLuint i = 0; i < 3; ++i) {
            glEnableVertexAttribArray(i);
            glVertexAttribPointer(i, sizes[i], GL_FLOAT, GL_FALSE, sizeof(GlowVertex), reinterpret_cast<const void*>(offs[i]));
        }
        glBindVertexArray(0);
        return true;
    }

    /// Models and textures of the project.
    void Use(const AssetKit& k) {
        if (kit == k.id) return;
        kit = k.id;
        bool replaced = false;
        for (int l = 0; l < kCityLayerCount; ++l) replaced |= k.Texture("layer/" + std::to_string(l)) != nullptr;
        const int size = replaced ? kCityTextureSize * 2 : kCityTextureSize;
        const size_t layer = static_cast<size_t>(size) * static_cast<size_t>(size) * 4;
        std::vector<uint8_t> px(layer * static_cast<size_t>(kCityLayerCount));
        std::vector<std::future<void>> jobs;
        constexpr int kJobs = 8;
        for (int j = 0; j < kJobs; ++j) {
            jobs.push_back(std::async(std::launch::async, [&px, &k, j, size, layer] {
                for (int l = j; l < kCityLayerCount; l += kJobs) {
                    const AssetImage* mine = k.Texture("layer/" + std::to_string(l));
                    const AssetImage img = (mine ? *mine : AssetImage{kCityTextureSize, kCityTextureSize, PaintCityLayer(l), false}).Resized(size, size);
                    std::copy(img.px.begin(), img.px.end(), px.begin() + static_cast<std::ptrdiff_t>(layer * static_cast<size_t>(l)));
                }
            }));
        }
        for (auto& j : jobs) j.get();
        glDeleteTextures(1, &textures);
        glGenTextures(1, &textures);
        glBindTexture(kTextureArray, textures);
        glTexImage3D(kTextureArray, 0, GL_RGBA8, size, size, kCityLayerCount, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        glTexParameteri(kTextureArray, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(kTextureArray, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(kTextureArray, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(kTextureArray, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexParameteri(kTextureArray, 0x84FE /* GL_TEXTURE_MAX_ANISOTROPY */, 8);
        glGenerateMipmap(kTextureArray);
        glBindTexture(kTextureArray, 0);
        glGetError(); // Anisotropy is optional

        glDeleteTextures(1, &own);
        own = UploadOwnTextures(k);

        for (Walker& w : life) {
            for (CityMeshGpu& m : w.mesh) {
                glDeleteVertexArrays(1, &m.vao);
                glDeleteBuffers(1, &m.vbo);
            }
        }
        life.clear();
        auto add = [&](const std::vector<CityVertex>& near_, const std::vector<CityVertex>& far_) -> Walker& {
            Walker& w = life.emplace_back();
            w.mesh[0] = Upload(near_);
            if (!far_.empty()) w.mesh[1] = Upload(far_);
            return w;
        };
        for (size_t i = 0; i < firstCar.size(); ++i) {
            firstCar[i] = life.size();
            for (const auto& c : k.vehicles[i]) {
                Walker& w = add(c.mesh, c.far_);
                w.car = true;
                w.wheel = c.wheelRadius;
                w.own = c.own;
            }
        }
        firstPerson = life.size();
        for (const auto& p : k.people) {
            Walker& w = add(p.mesh, p.far_);
            w.size = p.size;
            w.own = p.own;
        }
        batches.assign(life.size() * 2, {});
    }

    const CityMeshGpu& Cell(const CityCell& c) {
        CityMeshGpu& m = cells[c.id];
        if (!m.vao) m = Upload(c.base, c.detail, c.own, c.ownDetail);
        m.lastFrame = frame;
        return m;
    }

    void Purge() {
        if (frame % 120 != 0) return;
        std::erase_if(cells, [&](auto& e) {
            if (frame - e.second.lastFrame < 400) return false;
            glDeleteVertexArrays(1, &e.second.vao);
            glDeleteBuffers(1, &e.second.vbo);
            return true;
        });
    }
};

bool Renderer::EnsureCityRenderer(const Scene& scene) {
    if (!scene.terrainWorld || !scene.terrainWorld->City()) return false;
    if (!city_) {
        city_ = std::make_shared<CityRenderData>();
        city_->ready = city_->Initialize();
    }
    if (city_->ready) city_->Use(scene.terrainWorld->City()->Kit());
    return city_->ready;
}

static void BindCity(const Shader& sh, const Scene& scene, GLuint textures, GLuint own, bool depthOnly) {
    const CityWorld& city = *scene.terrainWorld->City();
    const CitySettings& s = city.Settings();
    const float h = city.Hour(), night = scene.terrainWorld->Atmosphere().night;
    // People turn the lights on at dusk and go to bed late
    const float awake = h > 12.0f ? 1.0f : std::clamp(1.0f - h / 3.0f, 0.25f, 1.0f);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(kTextureArray, textures);
    sh.SetInt("uCity", 0);
    BindOwnTextures(sh, own);
    sh.SetInt("uDepthOnly", depthOnly ? 1 : 0);
    sh.SetFloat("uNight", night * std::min(s.nightLights, 1.6f));
    sh.SetFloat("uLit", night * 0.48f * awake * std::min(s.nightLights, 1.5f));
    sh.SetVec2("uFadeRange", glm::vec2(1e8f, 2e8f));
    sh.SetVec4("uSignal", glm::vec4(city.SignalTime(), s.greenSeconds, kCityYellow, kCityAllRed));
    sh.SetInt("uSignalsOn", s.trafficLights ? 1 : 0);
}

void Renderer::DrawCityCells(const Shader& sh, const glm::mat4& viewProj, const Scene& scene, const glm::vec3& eye, float maxDistance, bool depthOnly) {
    const FrustumPlanes fr = ExtractFrustumPlanes(viewProj);
    for (const auto& c : scene.terrainWorld->City()->Cells()) {
        if (c->base.empty() && c->own.empty()) continue;
        const glm::vec3 m = (c->lo + c->hi) * 0.5f;
        const float r = glm::length(c->hi - c->lo) * 0.5f, away = glm::length(glm::max(glm::max(c->lo - eye, eye - c->hi), glm::vec3(0.0f)));
        if (away > maxDistance || !IsSphereInFrustum(fr, m, r)) continue;
        const CityMeshGpu& g = city_->Cell(*c);
        glBindVertexArray(g.vao);
        sh.SetVec2("uFadeRange", glm::vec2(1e8f, 2e8f));
        glDrawElements(GL_TRIANGLES, g.baseIndices, GL_UNSIGNED_INT, nullptr);
        ++lastDrawnCount_;
        auto part = [](GLsizei first, GLsizei count) {
            if (count > 0) glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT, reinterpret_cast<const void*>(static_cast<size_t>(first) * 4));
        };
        const GLboolean culling = glIsEnabled(GL_CULL_FACE);
        const GLsizei own = g.baseIndices + g.detailIndices;
        if (g.ownIndices > 0) { // Models made by the user may have loose or inverted faces
            glDisable(GL_CULL_FACE);
            part(own, g.ownIndices);
            if (culling) glEnable(GL_CULL_FACE);
        }
        if (g.detailIndices + g.ownDetailIndices == 0 || away > (depthOnly ? 60.0f : kCityDetailDistance)) continue;
        sh.SetVec2("uFadeRange", glm::vec2(kCityDetailDistance * 0.85f, kCityDetailDistance));
        part(g.baseIndices, g.detailIndices);
        if (g.ownDetailIndices > 0) {
            glDisable(GL_CULL_FACE);
            part(own + g.ownIndices, g.ownDetailIndices);
            if (culling) glEnable(GL_CULL_FACE);
        }
    }
    glBindVertexArray(0);
}

void Renderer::DrawCityLife(const glm::mat4& viewProj, const Scene& scene, const glm::vec3& eye, float maxDistance, bool depthOnly) {
    CityRenderData& d = *city_;
    const CityWorld& city = *scene.terrainWorld->City();
    const FrustumPlanes fr = ExtractFrustumPlanes(viewProj);
    const float night = scene.terrainWorld->Atmosphere().night;
    const bool dim = night > 0.35f || scene.terrainWorld->Atmosphere().rain > 0.3f;
    for (auto& b : d.batches) b.clear();
    const float reach = std::min(maxDistance, kLifeDistance);
    auto fade = [&](float age, const glm::vec3& p) { return std::min(age * 1.6f, 1.0f) * (1.0f - glm::smoothstep(kLifeDistance * 0.88f, kLifeDistance, glm::distance(p, eye))); };
    auto seen = [&](const glm::vec3& p, float r) { return glm::distance(p, eye) < reach && IsSphereInFrustum(fr, p, r); };
    const AssetKit& kit = city.Kit();
    auto batch = [&](size_t i, const glm::vec3& p, float far_) -> std::vector<CityInstance>& { // Simplified versions in the distance
        return d.batches[i * 2 + (d.life[i].mesh[1].vao && glm::distance(p, eye) > far_ ? 1 : 0)];
    };
    auto carOf = [&](CityVehicle type, uint32_t seed) { return d.firstCar[static_cast<size_t>(type)] + kit.VehicleIndex(type, seed); };
    for (const auto& c : city.Cells()) {
        for (const CityParkedCar& p : c->parked) {
            if (!seen(p.pos, 4.0f)) continue;
            batch(carOf(p.type, p.seed), p.pos, 60.0f).push_back({glm::vec4(p.pos, p.yaw), glm::vec4(p.pitch, 0.0f, 0.0f, fade(1.0f, p.pos)), glm::vec4(CityVehiclePaint(p.type, p.seed), 0.0f)});
        }
    }
    for (const CityCar& c : city.Traffic().Cars()) {
        if (!seen(c.pos, 7.0f)) continue;
        const int lamps = (c.braking ? 1 : 0) | (c.blinker > 0 ? 2 : 0) | (c.blinker < 0 ? 4 : 0) | (dim ? 8 : 0) | (c.type == CityVehicle::Police && (c.seed & 12u) == 0 ? 16 : 0);
        batch(carOf(c.type, c.seed), c.pos, 60.0f).push_back({glm::vec4(c.pos, std::atan2(c.heading.y, c.heading.x)), glm::vec4(c.pitch, c.steer, c.rolled, fade(c.age, c.pos)),
                                                         glm::vec4(CityVehiclePaint(c.type, c.seed), static_cast<float>(lamps))});
    }
    static const glm::vec3 kShirts[8] = {{0.72f, 0.16f, 0.14f}, {0.86f, 0.85f, 0.80f}, {0.16f, 0.30f, 0.50f}, {0.20f, 0.22f, 0.24f}, {0.80f, 0.60f, 0.22f}, {0.28f, 0.46f, 0.32f}, {0.52f, 0.34f, 0.50f}, {0.40f, 0.56f, 0.66f}};
    for (const CityPerson& p : city.Traffic().People()) {
        if (!seen(p.pos, 1.5f)) continue;
        batch(d.firstPerson + (p.seed >> 4) % kit.people.size(), p.pos, 35.0f).push_back(
            {glm::vec4(p.pos, std::atan2(p.heading.y, p.heading.x)), glm::vec4(p.phase, p.moving, static_cast<float>(p.seed % 997u), fade(p.age, p.pos)), glm::vec4(kShirts[(p.seed >> 8) & 7u], 0.0f)});
    }
    d.merged.clear();
    std::vector<size_t> first(d.batches.size());
    for (size_t i = 0; i < d.batches.size(); ++i) {
        first[i] = d.merged.size();
        d.merged.insert(d.merged.end(), d.batches[i].begin(), d.batches[i].end());
    }
    if (d.merged.empty()) return;
    const Shader& sh = d.moving;
    BindTerrainShader(sh, scene, viewProj, eye, !depthOnly && d.ogre, d.time);
    BindCity(sh, scene, d.textures, d.own, depthOnly);
    const GLboolean culling = glIsEnabled(GL_CULL_FACE);
    glBindBuffer(GL_ARRAY_BUFFER, d.instanceVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(d.merged.size() * sizeof(CityInstance)), d.merged.data(), GL_DYNAMIC_DRAW);
    for (size_t i = 0; i < d.batches.size(); ++i) {
        if (d.batches[i].empty()) continue;
        const CityRenderData::Walker& w = d.life[i / 2];
        const CityMeshGpu& m = w.mesh[i & 1];
        sh.SetInt("uPeople", w.car ? 0 : 1);
        sh.SetFloat("uWheel", w.wheel);
        sh.SetFloat("uSize", w.size);
        if (w.own) glDisable(GL_CULL_FACE);
        glBindVertexArray(m.vao);
        glBindBuffer(GL_ARRAY_BUFFER, d.instanceVbo);
        for (GLuint a = 5; a < 8; ++a) {
            glEnableVertexAttribArray(a);
            glVertexAttribPointer(a, 4, GL_FLOAT, GL_FALSE, sizeof(CityInstance), reinterpret_cast<const void*>(first[i] * sizeof(CityInstance) + (a - 5) * 16));
            glVertexAttribDivisor(a, 1);
        }
        glDrawElementsInstanced(GL_TRIANGLES, m.baseIndices, GL_UNSIGNED_INT, nullptr, static_cast<GLsizei>(d.batches[i].size()));
        if (w.own && culling) glEnable(GL_CULL_FACE);
        ++lastDrawnCount_;
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void Renderer::DrawCity(const glm::mat4& viewProj, const glm::vec3& camPos, const Scene& scene, bool ogreMode, float time) {
    if (!EnsureCityRenderer(scene)) return;
    ++city_->frame;
    city_->Purge();
    city_->ogre = ogreMode;
    city_->time = time;
    const GLboolean culling = glIsEnabled(GL_CULL_FACE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    BindTerrainShader(city_->still, scene, viewProj, camPos, ogreMode, time);
    BindCity(city_->still, scene, city_->textures, city_->own, false);
    DrawCityCells(city_->still, viewProj, scene, camPos, 1e9f, false);
    DrawCityGlow(viewProj, camPos, scene, true); // Before cars and people, so it does not cover their feet
    DrawCityLife(viewProj, scene, camPos, 1e9f, false);
    if (!culling) glDisable(GL_CULL_FACE);
}

void Renderer::DrawCityDepth(const glm::mat4& viewProj, const glm::vec3& center, const Scene& scene, float radius, bool withCars) {
    if (!EnsureCityRenderer(scene)) return;
    BindTerrainShader(city_->still, scene, viewProj, center, false, 0.0f);
    BindCity(city_->still, scene, city_->textures, city_->own, true);
    DrawCityCells(city_->still, viewProj, scene, center, radius, true);
    if (withCars) DrawCityLife(viewProj, scene, center, std::min(radius, 80.0f), true);
}

/// ground: light on the street. Otherwise, halos.
void Renderer::DrawCityGlow(const glm::mat4& viewProj, const glm::vec3& camPos, const Scene& scene, bool ground) {
    if (!EnsureCityRenderer(scene)) return;
    CityRenderData& d = *city_;
    const CityWorld& city = *scene.terrainWorld->City();
    const TerrainAtmosphere& air = scene.terrainWorld->Atmosphere();
    const float night = glm::smoothstep(0.15f, 0.7f, air.night) * city.Settings().nightLights;
    if (night < 0.01f) return;
    const FrustumPlanes fr = ExtractFrustumPlanes(viewProj);
    d.lights.clear();
    auto quad = [&](const glm::vec3 (&p)[4], const glm::vec2 (&uv)[4], float shape, const glm::vec3& col) {
        if ((shape > 0.5f) != ground) return;
        for (int k : {0, 1, 2, 0, 2, 3}) d.lights.push_back({glm::vec4(p[k], shape), uv[k], col});
    };
    static const glm::vec2 kUv[4] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    auto halo = [&](const glm::vec3& at, float size, const glm::vec3& col) {
        const glm::vec3 to = camPos - at;
        const float l = glm::length(to);
        if (l < 0.5f) return;
        const glm::vec3 v = to / l, side = glm::normalize(glm::cross(glm::vec3(0, 0, 1), v) + glm::vec3(1e-5f, 0, 0)), up = glm::cross(v, side), c = at + v * std::min(0.4f, l * 0.3f);
        const float s = size * (1.0f + l * 0.006f); // Lights stay visible far away
        const glm::vec3 p[4] = {c - side * s - up * s, c + side * s - up * s, c + side * s + up * s, c - side * s + up * s};
        quad(p, kUv, 0.0f, col);
    };
    const CityPlan& plan = city.Plan();
    for (const auto& c : city.Cells()) {
        const glm::vec3 m = (c->lo + c->hi) * 0.5f;
        if (glm::distance(m, camPos) > 560.0f || !IsSphereInFrustum(fr, m, glm::length(c->hi - c->lo) * 0.5f)) continue;
        for (const CityLamp& l : c->lamps) {
            const float dist = glm::distance(l.pos, camPos);
            const float k = night * (1.0f - glm::smoothstep(380.0f, 520.0f, dist));
            if (k <= 0.0f) continue;
            halo(l.pos, l.radius > 6.5f ? 0.85f : 0.55f, l.color * (0.55f * k));
            if (l.radius <= 0.0f || dist > 260.0f) continue;
            // The pool of light follows the slope of the street
            const float r = l.radius, e = 2.0f;
            const glm::vec2 q(l.pos);
            const glm::vec2 slope(plan.StreetHeight(q + glm::vec2(e, 0)) - plan.StreetHeight(q - glm::vec2(e, 0)), plan.StreetHeight(q + glm::vec2(0, e)) - plan.StreetHeight(q - glm::vec2(0, e)));
            auto at = [&](float x, float y) { return glm::vec3(q + glm::vec2(x, y) * r, l.ground + kCityCurb + 0.10f + glm::dot(slope, glm::vec2(x, y)) * r / (2.0f * e)); };
            const glm::vec3 p[4] = {at(-1, -1), at(1, -1), at(1, 1), at(-1, 1)};
            quad(p, kUv, 1.0f, l.color * (0.62f * k * (1.0f - glm::smoothstep(180.0f, 260.0f, dist))));
        }
    }
    for (const CityCar& c : city.Traffic().Cars()) {
        const float dist = glm::distance(c.pos, camPos);
        if (dist > kLifeDistance || !IsSphereInFrustum(fr, c.pos, 16.0f)) continue;
        const float k = night * std::min(c.age * 1.6f, 1.0f) * (1.0f - glm::smoothstep(kLifeDistance * 0.85f, kLifeDistance, dist));
        const glm::vec3 h = city.Kit().Vehicle(c.type, c.seed).half;
        const glm::vec3 f(c.heading * std::cos(c.pitch), std::sin(c.pitch)), s(-c.heading.y, c.heading.x, 0.0f);
        const float z = std::min(h.z, 0.75f);
        for (float y : {-0.72f, 0.72f}) {
            const glm::vec3 a = c.pos + s * (y * h.y) + glm::vec3(0, 0, z);
            if (glm::dot(camPos - a, f) > 0.0f) halo(a + f * (h.x + 0.1f), 0.55f, glm::vec3(1.0f, 0.93f, 0.75f) * (0.6f * k));
            else halo(a - f * (h.x + 0.1f), 0.34f, glm::vec3(1.0f, 0.10f, 0.06f) * ((c.braking ? 0.85f : 0.35f) * k));
        }
        const glm::vec3 a = c.pos + f * h.x + glm::vec3(0, 0, 0.12f), b = a + f * 13.0f;
        const glm::vec3 p[4] = {a - s * 5.0f, a + s * 5.0f, b + s * 5.0f, b - s * 5.0f};
        static const glm::vec2 kBeam[4] = {{-1, 0}, {1, 0}, {1, 1}, {-1, 1}};
        quad(p, kBeam, 2.0f, glm::vec3(1.0f, 0.92f, 0.72f) * (0.34f * k));
    }
    if (d.lights.empty()) return;
    d.glow.Bind();
    d.glow.SetMat4("uViewProj", viewProj);
    d.glow.SetVec3("uCameraPos", camPos);
    d.glow.SetVec2("uHazeRange", glm::vec2(air.hazeStart, air.hazeEnd));
    const GLboolean blending = glIsEnabled(GL_BLEND);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glDepthMask(GL_FALSE);
    glBindVertexArray(d.glowVao);
    glBindBuffer(GL_ARRAY_BUFFER, d.glowVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(d.lights.size() * sizeof(GlowVertex)), d.lights.data(), GL_DYNAMIC_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(d.lights.size()));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    if (!blending) glDisable(GL_BLEND);
    if (ground) glDepthMask(GL_TRUE);
}

} // namespace oge
