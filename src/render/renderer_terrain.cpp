// Procedural terrain drawing: sky, ground tiles, instanced vegetation, grass and water.

#include "render/renderer.hpp"

#include "environment/env_systems.hpp"
#include "procgen/asset_kit.hpp"
#include "procgen/city_world.hpp"
#include "render/renderer_internal.hpp"
#include "render/world_shader.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <string>

namespace oge {

using namespace render_detail;

namespace {

constexpr float kPlantDistance = 115.0f;
constexpr float kTreeDetailNear = 65.0f, kTreeDetailFar = 105.0f; // The two versions of a tree blend in between

const char* kGroundVs = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in float aCoarseZ;
layout (location = 2) in vec4 aNormal;
layout (location = 3) in vec4 aLayersA;
layout (location = 4) in vec4 aLayersB;
layout (location = 5) in vec4 aTint;
uniform mat4 uViewProj;
uniform mat4 uShadowViewProj;
uniform vec3 uCameraPos;
uniform vec2 uMorph;
uniform vec3 uLightTint;
#pragma oge_lighting
out vec3 vPos;
out vec3 vNormal;
out vec4 vLayersA;
out vec4 vLayersB;
out vec4 vTint;
out vec3 vLight;
out vec3 vSun;
out vec4 vShadowCoord;
void main() {
    float d = distance(uCameraPos.xy, aPos.xy);
    vec3 p = vec3(aPos.xy, mix(aPos.z, aCoarseZ, clamp((d - uMorph.x) / (uMorph.y - uMorph.x), 0.0, 1.0)));
    vec3 keyDir, keyColor;
    vNormal = normalize(aNormal.xyz);
    ComputeEmotionEngineLighting(p, vNormal, vLight, vSun, keyDir, keyColor);
    if (uLightCount == 0) vLight *= uLightTint;
    vPos = p;
    vLayersA = aLayersA;
    vLayersB = aLayersB;
    vTint = aTint;
    vShadowCoord = uShadowViewProj * vec4(p, 1.0);
    gl_Position = uViewProj * vec4(p, 1.0);
}
)";

const char* kGroundFs = R"(
#version 330 core
in vec3 vPos;
in vec3 vNormal;
in vec4 vLayersA;
in vec4 vLayersB;
in vec4 vTint;
in vec3 vLight;
in vec3 vSun;
in vec4 vShadowCoord;
uniform sampler2D uLayer[8];
uniform int uDepthOnly;
uniform vec3 uCameraPos;
uniform vec3 uHaze;
uniform vec2 uHazeRange;
uniform vec3 uGroundTint;
uniform float uSnow;
uniform float uWet;
out vec4 FragColor;
#pragma finish
#pragma shadow
float Lum(vec3 c) { return dot(c, vec3(0.3, 0.6, 0.1)); }
void main() {
    if (uDepthOnly == 1) { FragColor = vec4(1.0); return; }
    vec2 uv = vPos.xy * 0.22;
    // Steep ground is painted from the side so rock never stretches
    vec2 uvRock = abs(vNormal.z) > 0.72 ? uv : (abs(vNormal.x) > abs(vNormal.y) ? vPos.yz : vPos.xz) * 0.22;
    vec3 c[8];
    c[0] = texture(uLayer[0], uv).rgb; c[1] = texture(uLayer[1], uv * 0.83).rgb;
    c[2] = texture(uLayer[2], uv).rgb; c[3] = mix(texture(uLayer[3], uvRock * 0.7).rgb, texture(uLayer[3], uvRock * 0.11).rgb, smoothstep(50.0, 220.0, distance(vPos, uCameraPos)));
    c[4] = texture(uLayer[4], uv * 0.7).rgb; c[5] = texture(uLayer[5], uv * 0.6).rgb;
    c[6] = texture(uLayer[6], uv).rgb; c[7] = texture(uLayer[7], uv * 0.8).rgb;
    // A second, much larger repetition breaks the tiling
    float big = 0.75 + 0.5 * Lum(texture(uLayer[0], uv * 0.073 + 0.37).rgb);
    float w[8] = float[8](vLayersA.x, vLayersA.y, vLayersA.z, vLayersA.w, vLayersB.x, vLayersB.y, vLayersB.z, vLayersB.w);
    float snow = uSnow * smoothstep(0.62, 0.9, vNormal.z) * (1.0 - 0.75 * w[6]);
    for (int i = 0; i < 8; ++i) w[i] *= 1.0 - snow;
    w[5] += snow;
    vec3 tint = vTint.rgb * uGroundTint * 1.62;
    vec3 col = vec3(0.0);
    float sum = 0.0;
    for (int i = 0; i < 8; ++i) {
        float k = w[i] * w[i] * (0.15 + Lum(c[i])); // Brighter strokes win: painted borders instead of a blur
        col += (i < 2 ? c[i] * tint : c[i] * mix(vec3(1.0), tint, i == 5 ? 0.0 : 0.22)) * k;
        sum += k;
    }
    col = col / max(sum, 1e-4) * big * mix(0.55, 1.12, vTint.a);
    col *= (1.0 - 0.3 * uWet) * mix(1.0, 0.80, w[5]);
    col *= vLight + vSun * SunVisible(vShadowCoord);
    float fog = smoothstep(uHazeRange.x, uHazeRange.y, distance(uCameraPos, vPos));
    FragColor = vec4(Finish(mix(col, uHaze, fog)), 1.0);
}
)";

const char* kPropVs = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUv;
layout (location = 3) in vec4 aMisc;      // shade, sway, surface, glow
layout (location = 4) in vec4 iPosScale;
layout (location = 5) in vec4 iYawTint;
layout (location = 6) in vec4 aOwn;       // Made by the user: colour and texture (-1: atlas)
uniform mat4 uViewProj;
uniform mat4 uShadowViewProj;
uniform vec3 uCameraPos;
uniform vec2 uFade;
uniform float uHeight;
uniform float uTime;
uniform float uWind;
uniform int uPusherCount;
uniform vec4 uPushers[8];
uniform vec3 uTails[8];       // Where each one was a moment ago: plants rise again behind it
uniform float uTall;
uniform float uFlex;          // Largest lean, radians
uniform float uReach;
uniform int uGrow;            // Grass grows with the distance, the rest dissolves
uniform int uLod;             // 1 near version, 2 far version
uniform vec2 uLodBand;
uniform int uOneHaze;
uniform vec3 uGroundTint;
uniform vec3 uLeafTint;
uniform float uLeafTurn;
uniform float uLeafLoss;
uniform vec3 uLightTint;
#pragma oge_lighting
out vec2 vUv;
out vec3 vColor;
out vec3 vLight;
out vec3 vSun;
out float vUp;
out float vFogDist;
out vec4 vShadowCoord;
flat out vec2 vKeep;
out float vNear;
out vec3 vToEye;
flat out float vLayer;
out float vGlow;
float Hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
void main() {
    float c = cos(iYawTint.x), s = sin(iYawTint.x);
    mat2 r = mat2(c, s, -s, c);
    float far = distance(uCameraPos, iPosScale.xyz);
    float gone = smoothstep(uFade.x, uFade.y, far);
    float scale = iPosScale.w * (uGrow == 1 ? 1.0 - gone : 1.0);
    float other = uLod == 0 ? 0.0 : smoothstep(uLodBand.x, uLodBand.y, far);
    vKeep = vec2(uLod == 2 ? 1.0 - other : 0.0, uGrow == 1 ? 1.0 : min(1.0 - gone, uLod == 1 ? 1.0 - other : 1.0));
    vec3 local = aPos;
    local.z *= uHeight;
    vec3 p = vec3(r * local.xy, local.z) * scale + iPosScale.xyz;
    vec3 N = normalize(vec3(r * aNormal.xy, aNormal.z));
    if (aMisc.y > 0.0) {
        float phase = uTime * 1.7 + dot(iPosScale.xy, vec2(0.23, 0.17)) + dot(aPos, vec3(0.6));
        p.xy += vec2(0.8, 0.45) * (sin(phase) + 0.4 * sin(phase * 2.7)) * aMisc.y * uWind * 0.55 * clamp(aPos.z / uTall, 0.0, 1.0);
        if (uFlex > 0.0) {
            vec2 lean = vec2(0.0);
            float stir = 0.0, rise = clamp(aPos.z / uTall, 0.0, 1.0);
            for (int i = 0; i < uPusherCount; ++i) {
                vec2 path = uTails[i].xy - uPushers[i].xy, d = iPosScale.xy - uPushers[i].xy;
                float len = length(path), t = clamp(dot(d, path) / max(len * len, 1e-4), 0.0, 1.0);
                d -= path * t;
                float l = length(d), r = uPushers[i].w + 0.2 + uReach * iPosScale.w;
                float k = (1.0 - smoothstep(0.1 * r, r, l)) * (1.0 - smoothstep(0.5, 1.5, abs(iPosScale.z - uPushers[i].z)));
                // Aside and forward, never jumping from one side to the other. Behind, it springs back.
                lean += (d / (l + 0.15) - path / (len + 0.4) * 0.7) * k * (1.0 - t) * mix(1.0, cos(t * 8.0), 0.35);
                stir += k * clamp(len, 0.0, 1.0);
                if (uReach > 0.5) { // Leaves of a bush give way around the body
                    vec2 v = p.xy - uPushers[i].xy;
                    float o = length(v), in_ = max(uPushers[i].w * 0.9 - o, 0.0);
                    p.xy += v / max(o, 0.05) * in_ * 0.75 * step(p.z - uPushers[i].z, 2.0);
                }
            }
            float m = length(lean), angle = uFlex * m / (0.35 + m) * 1.35 * (0.45 + 0.55 * rise);
            float h = max(local.z, 0.0) * scale;
            p.xy += lean / max(m, 1e-3) * sin(angle) * h;
            p.z -= (1.0 - cos(angle)) * h;
            p.xy += vec2(sin(uTime * 13.0 + aPos.z * 7.0 + iPosScale.x), cos(uTime * 11.0 + aPos.x * 7.0)) * min(stir, 1.0) * rise * 0.03;
        }
    }
    vec3 tint = iYawTint.yzw;
    vLayer = aOwn.w;
    vGlow = aMisc.w;
    if (aOwn.w >= 0.0) { // Its texture already has the right colour: only season and some variety
        float h = Hash(floor(iPosScale.xy * 3.0));
        tint = vec3(0.92 + 0.16 * h);
        if (aMisc.z > 5.5) tint *= uGroundTint;
        else if (aMisc.z > 3.5) {
            vec3 autumn = h < 0.4 ? vec3(1.15, 0.72, 0.30) : (h < 0.75 ? vec3(1.12, 0.92, 0.36) : vec3(0.98, 0.45, 0.28));
            tint = mix(tint * uLeafTint, autumn, uLeafTurn * (0.65 + 0.35 * h));
            tint = mix(tint, vec3(0.92, 0.94, 0.98) * 1.5, 0.6 * smoothstep(0.3, 1.0, uLeafLoss));
        }
    } else if (aMisc.z > 2.5) tint *= uGroundTint * 1.6;
    else if (aMisc.z > 1.5) tint *= 1.45;
    else if (aMisc.z > 0.5) {
        float h = Hash(floor(iPosScale.xy * 3.0));
        vec3 autumn = h < 0.4 ? vec3(0.80, 0.46, 0.15) : (h < 0.75 ? vec3(0.78, 0.62, 0.20) : vec3(0.66, 0.26, 0.14));
        tint = mix(tint * uLeafTint, autumn, uLeafTurn * (0.65 + 0.35 * h)) * 1.45;
        tint = mix(tint, vec3(0.92, 0.94, 0.98), 0.72 * smoothstep(0.3, 1.0, uLeafLoss)); // Frosted crowns in winter
    } else if (aMisc.y <= 0.0) {
        tint = mix(vec3(1.0), tint, step(0.8, tint.g)); // Trunks ignore the colour of their leaves
    }
    vec3 keyDir, keyColor;
    ComputeEmotionEngineLighting(p, N, vLight, vSun, keyDir, keyColor);
    if (uLightCount == 0) vLight *= uLightTint;
    vColor = tint * aMisc.x * aOwn.rgb;
    vUp = N.z;
    vUv = aUv;
    vFogDist = uOneHaze == 1 ? far : distance(uCameraPos, p); // One haze for the whole plant: no floating pieces
    vToEye = uCameraPos - p;
    vNear = aMisc.z > 0.5 && (aMisc.z < 4.5 || aMisc.z > 5.5) ? distance(uCameraPos, p) : 1e3;
    vShadowCoord = uShadowViewProj * vec4(p, 1.0);
    gl_Position = uViewProj * vec4(p, 1.0);
}
)";

const char* kPropFs = R"(
#version 330 core
in vec2 vUv;
in vec3 vColor;
in vec3 vLight;
in vec3 vSun;
in float vUp;
in float vFogDist;
in vec4 vShadowCoord;
flat in vec2 vKeep;
in float vNear;
in vec3 vToEye;
flat in float vLayer;
in float vGlow;
uniform int uCrown;
uniform sampler2D uAtlas;
uniform sampler2DArray uOwn;
uniform int uDepthOnly;
uniform vec3 uHaze;
uniform vec2 uHazeRange;
uniform float uSnow;
uniform float uWet;
out vec4 FragColor;
#pragma finish
#pragma shadow
void main() {
    vec4 t = texture(uAtlas, vUv);
    vec2 dx = dFdx(vUv), dy = dFdy(vUv);
    if (vLayer >= 0.0) t = textureGrad(uOwn, vec3(vUv, vLayer), dx, dy);
    if (t.a < 0.42) discard;
    if (uDepthOnly == 1) { FragColor = vec4(1.0); return; }
    float grain = Bayer4x4(ivec2(gl_FragCoord.xy)) + 0.53125;
    float keep = smoothstep(0.3, 1.5, vNear); // Leaves touching the camera dissolve
    if (uCrown == 1 && vNear < 999.0) { // A bunch of leaves seen edge-on would look like a spike
        vec3 face = cross(dFdx(vToEye), dFdy(vToEye));
        keep = min(keep, smoothstep(0.10, 0.32, abs(dot(face, vToEye)) / max(length(face) * length(vToEye), 1e-9)));
    }
    if (clamp((t.g - 0.25) * 1.7, 0.02, 0.98) > keep) discard; // Leaf by leaf, not in dots
    if (grain < vKeep.x || grain > vKeep.y) discard;
    vec3 col = t.rgb * vColor, glow = col * vGlow;
    col = mix(col, vec3(0.86, 0.90, 0.95), uSnow * smoothstep(0.35, 0.85, vUp) * 0.85);
    col *= (1.0 - 0.25 * uWet) * (vLight + vSun * SunVisible(vShadowCoord));
    col += glow;
    FragColor = vec4(Finish(mix(col, uHaze, smoothstep(uHazeRange.x, uHazeRange.y, vFogDist))), 1.0);
}
)";

const char* kWaterVs = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in float aDepth;
layout (location = 2) in vec2 aFlow;
layout (location = 3) in float aFoam;
uniform mat4 uViewProj;
uniform vec3 uLightTint;
#pragma oge_lighting
out vec3 vPos;
out float vDepth;
out vec2 vFlow;
out float vFoam;
out vec3 vLight;
void main() {
    vec3 sun, keyDir, keyColor;
    ComputeEmotionEngineLighting(aPos, vec3(0.0, 0.0, 1.0), vLight, sun, keyDir, keyColor);
    vLight += sun;
    if (uLightCount == 0) vLight *= uLightTint;
    vPos = aPos;
    vDepth = aDepth;
    vFlow = aFlow;
    vFoam = aFoam;
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)";

const char* kWaterFs = R"(
#version 330 core
in vec3 vPos;
in float vDepth;
in vec2 vFlow;
in float vFoam;
in vec3 vLight;
uniform vec3 uCameraPos;
uniform float uTime;
uniform vec3 uHaze;
uniform vec2 uHazeRange;
uniform vec3 uSkyTop;
uniform float uSnow;
uniform float uFreeze;
out vec4 FragColor;
#pragma finish
float H(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float N(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(H(i), H(i + vec2(1, 0)), f.x), mix(H(i + vec2(0, 1)), H(i + vec2(1, 1)), f.x), f.y);
}
float Sheet(vec2 p) { return 1.0 - abs(N(p) * 2.0 - 1.0); } // Bright painted ripples
void main() {
    // The pattern travels with the current in two alternating phases, so it never stretches
    float a = fract(uTime * 0.25), b = fract(a + 0.5), k = abs(a * 2.0 - 1.0);
    vec2 drift = vec2(0.10, 0.07) * uTime, f = vFlow * 4.0;
    float r0 = Sheet((vPos.xy - f * a) * 0.55 + drift) * Sheet((vPos.xy - f * a) * 0.9 - drift * 1.3 + 7.0);
    float r1 = Sheet((vPos.xy - f * b) * 0.55 + drift + 13.0) * Sheet((vPos.xy - f * b) * 0.9 - drift * 1.3 + 3.0);
    float ripple = mix(r0, r1, k);
    vec3 view = normalize(uCameraPos - vPos);
    float fres = pow(1.0 - clamp(view.z, 0.0, 1.0), 3.0);
    vec3 col = mix(vec3(0.20, 0.37, 0.34), vec3(0.06, 0.19, 0.24), smoothstep(0.2, 3.0, vDepth));
    col = col * vLight + vec3(0.55, 0.62, 0.52) * smoothstep(0.5, 0.95, ripple) * 0.32 * vLight;
    col = mix(col, mix(uHaze, uSkyTop, 0.35), fres * 0.6);
    float alpha = mix(0.45, 0.88, smoothstep(0.0, 1.8, vDepth)) + fres * 0.2;
    // Foam along the shore and over the waterfalls
    float fall = N(vec2(vPos.x * 2.1 + vPos.y * 2.1, vPos.z * 0.9 + uTime * 5.5)) * 0.6 + N(vec2(vPos.x * 5.0 - vPos.y * 5.0, vPos.z * 2.0 + uTime * 8.0)) * 0.4;
    float edge = smoothstep(0.22, 0.02, vDepth + 0.10 * sin(uTime * 1.3 + vPos.x * 0.8 + vPos.y * 0.6)) * smoothstep(0.25, 0.7, N(vPos.xy * 2.6 + drift * 2.0));
    float foam = max(edge * 0.6, vFoam * smoothstep(0.25, 0.65, fall + vFoam * 0.2));
    col = mix(col, vec3(0.88, 0.93, 0.93) * vLight, foam * 0.85);
    alpha = clamp(max(alpha, foam), 0.0, 0.96);
    float fog = smoothstep(uHazeRange.x, uHazeRange.y, distance(uCameraPos, vPos));
    FragColor = vec4(Finish(mix(col, uHaze, fog)), mix(alpha, 1.0, fog));
}
)";

const char* kSkyVs = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
uniform mat4 uViewProj;
uniform vec3 uCameraPos;
out vec3 vDir;
void main() {
    vDir = aPos;
    gl_Position = (uViewProj * vec4(uCameraPos + aPos * 100.0, 1.0)).xyww;
}
)";

const char* kSkyFs = R"(
#version 330 core
in vec3 vDir;
uniform vec3 uSkyTop;
uniform vec3 uHaze;
uniform vec3 uSunDir;
uniform float uCloud;
uniform float uVeil;
uniform float uTime;
out vec4 FragColor;
#pragma finish
float H(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float N(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(H(i), H(i + vec2(1, 0)), f.x), mix(H(i + vec2(0, 1)), H(i + vec2(1, 1)), f.x), f.y);
}
float Fbm(vec2 p) { return N(p) * 0.5 + N(p * 2.1 + 3.0) * 0.27 + N(p * 4.3 + 9.0) * 0.15 + N(p * 8.9) * 0.08; }
void main() {
    vec3 d = normalize(vDir);
    float up = max(d.z, 0.0);
    float low = smoothstep(0.5, 1.0, uCloud) * 0.16; // Bad weather: the haze climbs over the far mountains
    vec3 col = mix(uHaze, uSkyTop, smoothstep(0.02 + low, 0.55 + low, up));
    float sun = max(dot(d, uSunDir), 0.0);
    col += vec3(1.0, 0.86, 0.60) * (pow(sun, 900.0) * 1.6 + pow(sun, 12.0) * 0.16) * (1.0 - 0.85 * uCloud);
    vec2 p = d.xy / (up + 0.16) * 1.15 + uTime * vec2(0.006, 0.003);
    float shape = Fbm(p), body = smoothstep(0.72 - 0.5 * uCloud, 0.95 - 0.45 * uCloud, shape);
    float lit = smoothstep(-0.12, 0.16, shape - Fbm(p + uSunDir.xy * 0.16));
    vec3 cloud = mix(mix(uSkyTop, uHaze, 0.65) * 0.86, min(uHaze * 1.16 + 0.05, vec3(1.0)), lit);
    col = mix(col, cloud, body * smoothstep(0.03 + low, 0.22 + low * 1.6, up) * 0.9);
    col = mix(col, uHaze, uVeil * (1.0 - 0.2 * up));
    FragColor = vec4(Finish(col), 1.0);
}
)";

struct GpuTile {
    GLuint vao = 0, vbo = 0, waterVao = 0, waterVbo = 0, waterEbo = 0;
    GLsizei waterCount = 0;
    uint32_t lastFrame = 0;
};

struct GpuMesh {
    GLuint vao = 0, vbo = 0;
    GLsizei count = 0;
    uint32_t lastFrame = 0;
};

void AssetAttributes() {
    constexpr GLsizei s = sizeof(TerrainAssetVertex);
    const int sizes[4] = {3, 3, 2, 4};
    const size_t offs[4] = {offsetof(TerrainAssetVertex, pos), offsetof(TerrainAssetVertex, normal), offsetof(TerrainAssetVertex, uv), offsetof(TerrainAssetVertex, shade)};
    for (GLuint i = 0; i < 4; ++i) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, sizes[i], GL_FLOAT, GL_FALSE, s, reinterpret_cast<const void*>(offs[i]));
    }
    glEnableVertexAttribArray(6);
    glVertexAttribPointer(6, 4, GL_FLOAT, GL_FALSE, s, reinterpret_cast<const void*>(offsetof(TerrainAssetVertex, own)));
}

void InstanceAttributes(size_t first) {
    const size_t base = first * sizeof(TerrainInstance);
    for (GLuint i = 4; i < 6; ++i) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, 4, GL_FLOAT, GL_FALSE, sizeof(TerrainInstance), reinterpret_cast<const void*>(base + (i - 4) * 16));
        glVertexAttribDivisor(i, 1);
    }
}

GpuMesh UploadAsset(const std::vector<TerrainAssetVertex>& v) {
    GpuMesh m;
    m.count = static_cast<GLsizei>(v.size());
    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &m.vbo);
    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * sizeof(TerrainAssetVertex)), v.data(), GL_STATIC_DRAW);
    AssetAttributes();
    return m;
}

GLuint UploadTexture(int size, GLenum format, const std::vector<uint8_t>& px, bool repeat, int maxLevel) {
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, format == GL_RGBA ? GL_RGBA8 : GL_RGB8, size, size, 0, format, GL_UNSIGNED_BYTE, px.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, 0x813D /* GL_TEXTURE_MAX_LEVEL */, maxLevel);
    glGenerateMipmap(GL_TEXTURE_2D);
    return t;
}

} // namespace

struct TerrainRenderData {
    Shader ground, prop, water, sky;
    bool ready = false;
    GLuint layers[kTerrainLayerCount] = {};
    GLuint atlas = 0, ebo = 0, instanceVbo = 0;
    GLsizei indexCount = 0;
    std::vector<GpuMesh> nearMesh, farMesh;                // Every variant of every asset, one after another
    std::vector<std::pair<TerrainAsset, int>> meshAsset;   // What each one is
    std::array<size_t, static_cast<size_t>(kTerrainAssetCount)> firstMesh{};
    uint32_t kit = 0;                                      // AssetKit on the graphics card
    GLuint own = 0;                                        // Textures made by the user
    std::unordered_map<uint32_t, GpuTile> tiles;
    std::unordered_map<uint32_t, GpuMesh> bridges;
    std::vector<std::vector<TerrainInstance>> batches;     // Near versions, then far ones
    std::vector<TerrainInstance> merged;
    std::vector<std::pair<glm::vec3, glm::vec3>> bodies; // Position and tail of what pushes the plants
    float lastTime = 0.0f;
    uint32_t frame = 0;

    bool Initialize() {
        if (!CompileWorldShader(ground, kGroundVs, kGroundFs) || !CompileWorldShader(prop, kPropVs, kPropFs) || !CompileWorldShader(water, kWaterVs, kWaterFs) || !CompileWorldShader(sky, kSkyVs, kSkyFs)) return false;
        std::vector<uint32_t> idx;
        constexpr uint32_t n = kTerrainQuads, w = n + 1;
        for (uint32_t y = 0; y < n; ++y) {
            for (uint32_t x = 0; x < n; ++x) {
                const uint32_t a = y * w + x;
                for (uint32_t i : {a, a + 1, a + w + 1, a, a + w + 1, a + w}) idx.push_back(i);
            }
        }
        for (uint32_t e = 0; e < 4; ++e) {
            for (uint32_t k = 0; k < n; ++k) {
                auto edge = [&](uint32_t q) { return e == 0 ? q : e == 1 ? q * w + n : e == 2 ? n * w + q : q * w; };
                const uint32_t s = w * w + e * w + k;
                for (uint32_t i : {edge(k), edge(k + 1), s + 1, edge(k), s + 1, s}) idx.push_back(i);
            }
        }
        indexCount = static_cast<GLsizei>(idx.size());
        glBindVertexArray(0);
        glGenBuffers(1, &ebo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * 4), idx.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        glGenBuffers(1, &instanceVbo);
        return true;
    }

    size_t Mesh(const TerrainPropGroup& g) const { return firstMesh[static_cast<size_t>(g.asset)] + static_cast<size_t>(g.variant); }

    /// Models and textures of the project.
    void Use(const AssetKit& k) {
        if (kit == k.id) return;
        kit = k.id;
        for (size_t i = 0; i < nearMesh.size(); ++i) {
            for (const GpuMesh* m : {&nearMesh[i], &farMesh[i]}) {
                if (m == &farMesh[i] && m->vao == nearMesh[i].vao) continue;
                glDeleteVertexArrays(1, &m->vao);
                glDeleteBuffers(1, &m->vbo);
            }
        }
        nearMesh.clear();
        farMesh.clear();
        meshAsset.clear();
        for (size_t a = 0; a < firstMesh.size(); ++a) {
            firstMesh[a] = nearMesh.size();
            for (size_t v = 0; v < k.plants.meshes[a].size(); ++v) {
                const TerrainAssetMesh& m = k.plants.meshes[a][v];
                nearMesh.push_back(UploadAsset(m.near_));
                farMesh.push_back(m.far_.empty() ? nearMesh.back() : UploadAsset(m.far_));
                meshAsset.emplace_back(static_cast<TerrainAsset>(a), static_cast<int>(v));
            }
        }
        glBindVertexArray(0);
        batches.assign(nearMesh.size() * 2, {});

        glDeleteTextures(kTerrainLayerCount, layers);
        glDeleteTextures(1, &atlas);
        for (int l = 0; l < kTerrainLayerCount; ++l) {
            if (const AssetImage* im = k.Texture("ground/" + std::to_string(l))) {
                layers[l] = UploadTexture(512, GL_RGBA, im->Resized(512, 512).px, true, 9);
            } else {
                layers[l] = UploadTexture(kTerrainGroundSize, GL_RGB, PaintTerrainGround(l), true, 7);
            }
        }
        AssetImage all{kTerrainAtlasSize, kTerrainAtlasSize, PaintTerrainAtlas(), false};
        bool bigger = false;
        for (int t = 0; t < 16; ++t) {
            const AssetImage* im = k.Texture("tile/" + std::to_string(t));
            if (!im) continue;
            if (!bigger) all = all.Resized(kTerrainAtlasSize * 2, kTerrainAtlasSize * 2);
            bigger = true;
            const int n = all.w / 4;
            const AssetImage part = im->Resized(n, n);
            for (int y = 0; y < n; ++y) {
                std::copy_n(part.px.begin() + static_cast<std::ptrdiff_t>(y) * n * 4, n * 4, all.px.begin() + (static_cast<std::ptrdiff_t>(t / 4 * n + y) * all.w + t % 4 * n) * 4);
            }
        }
        atlas = UploadTexture(all.w, GL_RGBA, all.px, false, bigger ? 4 : 3);
        glBindTexture(GL_TEXTURE_2D, 0);
        glDeleteTextures(1, &own);
        own = UploadOwnTextures(k);
    }

    GpuTile& Tile(const TerrainTile& t) {
        GpuTile& g = tiles[t.id];
        g.lastFrame = frame;
        if (g.vao) return g;
        glGenVertexArrays(1, &g.vao);
        glGenBuffers(1, &g.vbo);
        glBindVertexArray(g.vao);
        glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(t.vertices.size() * sizeof(TerrainVertex)), t.vertices.data(), GL_STATIC_DRAW);
        constexpr GLsizei s = sizeof(TerrainVertex);
        auto attr = [&](GLuint i, int n, GLenum type, GLboolean norm, size_t off) {
            glEnableVertexAttribArray(i);
            glVertexAttribPointer(i, n, type, norm, s, reinterpret_cast<const void*>(off));
        };
        attr(0, 3, GL_FLOAT, GL_FALSE, offsetof(TerrainVertex, pos));
        attr(1, 1, GL_FLOAT, GL_FALSE, offsetof(TerrainVertex, coarseZ));
        attr(2, 4, GL_BYTE, GL_TRUE, offsetof(TerrainVertex, normal));
        attr(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, offsetof(TerrainVertex, layers));
        attr(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, offsetof(TerrainVertex, layers) + 4);
        attr(5, 4, GL_UNSIGNED_BYTE, GL_TRUE, offsetof(TerrainVertex, tint));
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
        if (!t.waterIndices.empty()) {
            g.waterCount = static_cast<GLsizei>(t.waterIndices.size());
            glGenVertexArrays(1, &g.waterVao);
            glGenBuffers(1, &g.waterVbo);
            glGenBuffers(1, &g.waterEbo);
            glBindVertexArray(g.waterVao);
            glBindBuffer(GL_ARRAY_BUFFER, g.waterVbo);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(t.water.size() * sizeof(TerrainWaterVertex)), t.water.data(), GL_STATIC_DRAW);
            const int sizes[4] = {3, 1, 2, 1};
            const size_t offs[4] = {offsetof(TerrainWaterVertex, pos), offsetof(TerrainWaterVertex, depth), offsetof(TerrainWaterVertex, flow), offsetof(TerrainWaterVertex, foam)};
            for (GLuint i = 0; i < 4; ++i) {
                glEnableVertexAttribArray(i);
                glVertexAttribPointer(i, sizes[i], GL_FLOAT, GL_FALSE, sizeof(TerrainWaterVertex), reinterpret_cast<const void*>(offs[i]));
            }
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g.waterEbo);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(t.waterIndices.size() * 4), t.waterIndices.data(), GL_STATIC_DRAW);
        }
        glBindVertexArray(0);
        return g;
    }

    const GpuMesh& Bridge(const TerrainCell& c) {
        GpuMesh& m = bridges[c.id];
        if (!m.vao) {
            m = UploadAsset(c.bridgeMesh);
            glBindVertexArray(0);
        }
        m.lastFrame = frame;
        return m;
    }

    void Purge() {
        if (frame % 120 != 0) return;
        std::erase_if(tiles, [&](auto& e) {
            GpuTile& g = e.second;
            if (frame - g.lastFrame < 400) return false;
            const GLuint vaos[2] = {g.vao, g.waterVao}, bufs[3] = {g.vbo, g.waterVbo, g.waterEbo};
            glDeleteVertexArrays(2, vaos);
            glDeleteBuffers(3, bufs);
            return true;
        });
        std::erase_if(bridges, [&](auto& e) {
            if (frame - e.second.lastFrame < 400) return false;
            glDeleteVertexArrays(1, &e.second.vao);
            glDeleteBuffers(1, &e.second.vbo);
            return true;
        });
    }
};

bool Renderer::EnsureTerrainRenderer(const Scene& scene) {
    if (!scene.terrainWorld) return false;
    if (!terrain_) {
        terrain_ = std::make_shared<TerrainRenderData>();
        terrain_->ready = terrain_->Initialize();
    }
    if (terrain_->ready) terrain_->Use(scene.terrainWorld->Kit());
    return terrain_->ready;
}

void Renderer::BindTerrainShader(const Shader& sh, const Scene& scene, const glm::mat4& viewProj, const glm::vec3& camPos, bool ogreMode, float time) {
    const TerrainAtmosphere& a = scene.terrainWorld->Atmosphere();
    const OgreRenderSettings& og = scene.ogreSettings;
    sh.Bind();
    sh.SetMat4("uViewProj", viewProj);
    sh.SetVec3("uCameraPos", camPos);
    sh.SetFloat("uTime", time);
    sh.SetInt("uOgreMode", ogreMode ? 1 : 0);
    sh.SetFloat("uExposure", og.exposure);
    sh.SetVec3("uColorGradeTint", og.colorGradeTint);
    sh.SetFloat("uGsDitherStrength", og.gsDitherStrength);
    sh.SetInt("uGs16BitQuantize", og.gs16BitQuantize ? 1 : 0);
    sh.SetVec3("uHaze", a.skyHorizon);
    sh.SetVec2("uHazeRange", glm::vec2(a.hazeStart, a.hazeEnd));
    sh.SetVec3("uSkyTop", a.skyTop);
    sh.SetVec3("uLightTint", a.lightTint / a.dayTint); // The hour is already in the default lights
    sh.SetVec3("uGroundTint", a.groundTint);
    sh.SetVec3("uLeafTint", a.leafTint);
    sh.SetFloat("uLeafTurn", a.leafTurn);
    sh.SetFloat("uLeafLoss", a.leafLoss);
    sh.SetFloat("uSnow", a.snow);
    sh.SetFloat("uWet", a.wet);
    sh.SetFloat("uWind", a.wind);
    sh.SetFloat("uCloud", a.cloud);
    sh.SetFloat("uVeil", a.veil);
    sh.SetInt("uDepthOnly", 0);
    UploadLightsToShader(sh, scene);
    BindShadowUniforms(sh, scene);
}

void Renderer::DrawTerrainSky(const glm::mat4& viewProj, const glm::vec3& camPos, const Scene& scene, bool ogreMode, float time) {
    if (!EnsureTerrainRenderer(scene)) return;
    const Shader& sh = terrain_->sky;
    BindTerrainShader(sh, scene, viewProj, camPos, ogreMode, time);
    glm::vec3 sun(0.5550f, -0.4843f, 0.8274f);
    for (const auto& obj : scene.objects) {
        if (obj.shape == ShapeType::Light && obj.light.type == LightType::Sun) {
            sun = glm::normalize(obj.rotation * glm::vec3(0.0f, 0.0f, 1.0f));
            break;
        }
    }
    sh.SetVec3("uSunDir", glm::normalize(sun));
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glBindVertexArray(unitBox_.vao);
    glDrawArrays(GL_TRIANGLES, 0, unitBox_.vertexCount);
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
}

void Renderer::DrawTerrainGround(const glm::mat4& viewProj, const Scene& scene, const glm::vec3& lodCenter, float maxDistance) {
    const FrustumPlanes fr = ExtractFrustumPlanes(viewProj);
    const Shader& sh = terrain_->ground;
    sh.SetVec3("uCameraPos", lodCenter);
    for (int l = 0; l < kTerrainLayerCount; ++l) {
        char name[16];
        std::snprintf(name, sizeof(name), "uLayer[%d]", l);
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + 7 + l));
        glBindTexture(GL_TEXTURE_2D, terrain_->layers[l]);
        sh.SetInt(name, 7 + l);
    }
    glActiveTexture(GL_TEXTURE0);
    for (const auto& t : scene.terrainWorld->Tiles()) {
        const glm::vec3 c(t->origin + glm::vec2(t->size * 0.5f), (t->minZ + t->maxZ) * 0.5f);
        const float r = glm::length(glm::vec3(t->size * 0.5f, t->size * 0.5f, (t->maxZ - t->minZ) * 0.5f));
        if (glm::length(glm::vec2(c - lodCenter)) - r > maxDistance || !IsSphereInFrustum(fr, c, r + 1.0f)) continue;
        sh.SetVec2("uMorph", t->level == kTerrainMaxLevel ? glm::vec2(1e8f, 2e8f) : glm::vec2(1.6f, 2.0f) * (kTerrainSplit * t->size));
        glBindVertexArray(terrain_->Tile(*t).vao);
        glDrawElements(GL_TRIANGLES, terrain_->indexCount, GL_UNSIGNED_INT, nullptr);
        ++lastDrawnCount_;
    }
    glBindVertexArray(0);
}

/// How far a plant leans when something walks through it, and its own radius.
static glm::vec2 PlantFlex(TerrainAsset a) {
    switch (a) {
    case TerrainAsset::Grass: return {1.15f, 0.0f};
    case TerrainAsset::Flower: return {0.95f, 0.1f};
    case TerrainAsset::Reed: return {0.75f, 0.15f};
    case TerrainAsset::Fern: return {0.6f, 0.4f};
    case TerrainAsset::DryBush: return {0.45f, 0.3f};
    case TerrainAsset::Mushroom: return {0.25f, 0.0f};
    case TerrainAsset::Bush: return {0.22f, 0.6f};
    default: return {0.0f, 0.0f};
    }
}

void Renderer::DrawTerrainProps(const glm::mat4& viewProj, const Scene& scene, const glm::vec3& eye, float maxDistance, bool withPlants) {
    TerrainRenderData& d = *terrain_;
    const TerrainWorld& world = *scene.terrainWorld;
    const FrustumPlanes fr = ExtractFrustumPlanes(viewProj);
    const Shader& sh = d.prop;
    const TerrainSettings& set = world.Settings();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, d.atlas);
    sh.SetInt("uAtlas", 0);
    BindOwnTextures(sh, d.own);
    sh.SetVec3("uCameraPos", eye);
    sh.SetInt("uOneHaze", 1);
    sh.SetVec2("uLodBand", glm::vec2(kTreeDetailNear, kTreeDetailFar));

    const size_t meshes = d.nearMesh.size();
    for (auto& b : d.batches) b.clear();
    auto visible = [&](const TerrainCell& c) {
        const glm::vec3 m((static_cast<float>(c.ix) + 0.5f) * c.size, (static_cast<float>(c.iy) + 0.5f) * c.size, (c.minZ + c.maxZ) * 0.5f);
        const float r = glm::length(glm::vec3(c.size * 0.5f + 4.0f, c.size * 0.5f + 4.0f, (c.maxZ - c.minZ) * 0.5f));
        return c.maxZ >= c.minZ && glm::length(m - eye) - r < maxDistance && IsSphereInFrustum(fr, m, r);
    };
    auto collect = [&](const std::vector<TerrainPropGroup>& groups) {
        for (const auto& g : groups) {
            const bool plant = g.asset >= TerrainAsset::Bush || g.asset == TerrainAsset::RockSmall;
            if (plant && !withPlants) continue;
            const size_t id = d.Mesh(g);
            const bool tree = g.asset <= TerrainAsset::Cactus;
            for (const auto& i : g.items) {
                const float dist = glm::length(i.pos - eye);
                if (dist > (plant ? kPlantDistance : maxDistance)) continue;
                // Shadows use one version; on screen both are drawn while one dissolves into the other
                const float swap = withPlants ? kTreeDetailFar : 0.5f * (kTreeDetailNear + kTreeDetailFar);
                if (!tree || dist < swap) d.batches[id].push_back(i);
                if (tree && (withPlants ? dist > kTreeDetailNear : dist >= swap)) d.batches[id + meshes].push_back(i);
            }
        }
    };
    for (const auto& c : world.Cells()) {
        if (visible(*c)) collect(c->groups);
    }
    if (world.City()) { // Trees of streets, parks and gardens
        for (const auto& c : world.City()->Cells()) {
            const glm::vec3 m = (c->lo + c->hi) * 0.5f;
            const float r = glm::length(c->hi - c->lo) * 0.5f + 4.0f;
            if (!c->plants.empty() && glm::distance(m, eye) - r < maxDistance && IsSphereInFrustum(fr, m, r)) collect(c->plants);
        }
    }
    if (withPlants) {
        // No grass through the floors the user builds on the terrain
        struct Footprint {
            glm::vec3 center, half;
            glm::quat toLocal;
            float reach;
        };
        std::vector<Footprint> solid;
        for (const auto& o : scene.objects) {
            if (o.shape != ShapeType::Box || o.motion != MotionType::Static || o.pegoType == PegoPhysicsType::WaterVolume) continue;
            const glm::vec3 half = glm::abs(o.halfExtents * o.scale);
            const float reach = glm::length(half) + 0.5f;
            if (glm::distance(o.position, eye) > set.grassDistance + reach) continue;
            solid.push_back({o.position, half + glm::vec3(0.06f, 0.06f, 0.35f), glm::inverse(glm::normalize(o.rotation)), reach});
        }
        std::vector<const Footprint*> here;
        for (const auto& c : world.GrassCells()) {
            if (!visible(*c)) continue;
            here.clear();
            const glm::vec2 lo = glm::vec2(static_cast<float>(c->ix), static_cast<float>(c->iy)) * kTerrainGrassCell;
            for (const auto& f : solid) {
                if (glm::distance(glm::clamp(glm::vec2(f.center), lo, lo + kTerrainGrassCell), glm::vec2(f.center)) < f.reach) here.push_back(&f);
            }
            for (const auto& g : c->groups) {
                auto& b = d.batches[d.Mesh(g)];
                if (here.empty()) {
                    b.insert(b.end(), g.items.begin(), g.items.end());
                    continue;
                }
                for (const auto& it : g.items) {
                    const bool covered = std::any_of(here.begin(), here.end(), [&](const Footprint* f) {
                        return glm::all(glm::lessThan(glm::abs(f->toLocal * (it.pos - f->center)), f->half));
                    });
                    if (!covered) b.push_back(it);
                }
            }
        }
    }
    // Bridges are drawn as one instance standing at the origin
    d.merged.assign(1, TerrainInstance{});
    std::vector<size_t> first(d.batches.size());
    for (size_t i = 0; i < d.batches.size(); ++i) {
        first[i] = d.merged.size();
        d.merged.insert(d.merged.end(), d.batches[i].begin(), d.batches[i].end());
    }
    glBindBuffer(GL_ARRAY_BUFFER, d.instanceVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(d.merged.size() * sizeof(TerrainInstance)), d.merged.data(), GL_DYNAMIC_DRAW);
    for (size_t i = 0; i < d.batches.size(); ++i) {
        if (d.batches[i].empty()) continue;
        const size_t id = i % meshes;
        const auto [asset, variant] = d.meshAsset[id];
        const bool grass = asset == TerrainAsset::Grass;
        const float reach = grass ? set.grassDistance : (asset >= TerrainAsset::Bush || asset == TerrainAsset::RockSmall) ? kPlantDistance : set.treeDistance;
        sh.SetVec2("uFade", glm::vec2(reach * 0.86f, reach));
        sh.SetFloat("uHeight", grass ? set.grassHeight : 1.0f);
        sh.SetInt("uGrow", grass ? 1 : 0);
        sh.SetInt("uCrown", asset <= TerrainAsset::Cactus || asset == TerrainAsset::Bush ? 1 : 0);
        sh.SetInt("uLod", asset <= TerrainAsset::Cactus ? (i < meshes ? 1 : 2) : 0);
        sh.SetFloat("uTall", std::max(world.Kit().plants.Get(asset, variant).height, 0.1f));
        const glm::vec2 flex = PlantFlex(asset);
        sh.SetFloat("uFlex", flex.x);
        sh.SetFloat("uReach", flex.y);
        const GpuMesh& m = i < meshes ? d.nearMesh[id] : d.farMesh[id];
        glBindVertexArray(m.vao);
        glBindBuffer(GL_ARRAY_BUFFER, d.instanceVbo);
        InstanceAttributes(first[i]);
        glDrawArraysInstanced(GL_TRIANGLES, 0, m.count, static_cast<GLsizei>(d.batches[i].size()));
        ++lastDrawnCount_;
    }
    sh.SetVec2("uFade", glm::vec2(1e8f, 2e8f));
    sh.SetFloat("uHeight", 1.0f);
    sh.SetInt("uLod", 0);
    sh.SetInt("uGrow", 0);
    sh.SetInt("uCrown", 0);
    sh.SetInt("uOneHaze", 0);
    sh.SetFloat("uFlex", 0.0f);
    for (const auto& c : world.Cells()) {
        if (c->bridgeMesh.empty() || !visible(*c)) continue;
        const GpuMesh& m = d.Bridge(*c);
        glBindVertexArray(m.vao);
        glBindBuffer(GL_ARRAY_BUFFER, d.instanceVbo);
        InstanceAttributes(0);
        glDrawArraysInstanced(GL_TRIANGLES, 0, m.count, 1);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void Renderer::DrawTerrain(const glm::mat4& viewProj, const glm::vec3& camPos, const Scene& scene, bool ogreMode, float time) {
    if (!EnsureTerrainRenderer(scene)) return;
    ++terrain_->frame;
    terrain_->Purge();
    BindTerrainShader(terrain_->ground, scene, viewProj, camPos, ogreMode, time);
    DrawTerrainGround(viewProj, scene, camPos, 1e9f);
    BindTerrainShader(terrain_->prop, scene, viewProj, camPos, ogreMode, time);
    std::vector<glm::vec4> pushers;
    std::vector<std::pair<glm::vec3, glm::vec3>> bodies;
    CollectGrassPushers(scene, camPos, pushers);
    terrain_->prop.SetInt("uPusherCount", static_cast<int>(pushers.size()));
    for (size_t i = 0; i < pushers.size(); ++i) {
        char name[24];
        std::snprintf(name, sizeof(name), "uPushers[%d]", static_cast<int>(i));
        terrain_->prop.SetVec4(name, pushers[i]);
        // Each body drags a tail that catches up with it
        const glm::vec3 p(pushers[i]);
        glm::vec3 tail = p;
        float best = 1.5f;
        for (const auto& old : terrain_->bodies) {
            if (glm::distance(old.first, p) < best) {
                best = glm::distance(old.first, p);
                tail = old.second;
            }
        }
        tail += (p - tail) * (1.0f - std::exp(-std::clamp(time - terrain_->lastTime, 0.0f, 0.1f) * 3.2f));
        if (const float len = glm::distance(tail, p); len > 3.0f) tail = p + (tail - p) * (3.0f / len);
        bodies.emplace_back(p, tail);
        std::snprintf(name, sizeof(name), "uTails[%d]", static_cast<int>(i));
        terrain_->prop.SetVec3(name, tail);
    }
    terrain_->bodies.swap(bodies);
    terrain_->lastTime = time;
    DrawTerrainProps(viewProj, scene, camPos, scene.terrainWorld->Settings().treeDistance, true);
    if (scene.terrainWorld->City()) DrawCity(viewProj, camPos, scene, ogreMode, time);
}

void Renderer::DrawTerrainDepth(const glm::mat4& viewProj, const glm::vec3& center, const Scene& scene, float radius, bool withTrees) {
    if (!EnsureTerrainRenderer(scene)) return;
    const Shader& g = terrain_->ground;
    BindTerrainShader(g, scene, viewProj, center, false, 0.0f);
    g.SetInt("uDepthOnly", 1);
    DrawTerrainGround(viewProj, scene, center, radius);
    if (scene.terrainWorld->City()) DrawCityDepth(viewProj, center, scene, radius, withTrees);
    if (!withTrees) return;
    const Shader& p = terrain_->prop;
    BindTerrainShader(p, scene, viewProj, center, false, 0.0f);
    p.SetInt("uDepthOnly", 1);
    p.SetInt("uPusherCount", 0);
    DrawTerrainProps(viewProj, scene, center, radius, false);
}

void Renderer::DrawTerrainWater(const glm::mat4& viewProj, const glm::vec3& camPos, const Scene& scene, bool ogreMode, float time, bool editor) {
    if (!EnsureTerrainRenderer(scene)) return;
    const Shader& sh = terrain_->water;
    BindTerrainShader(sh, scene, viewProj, camPos, ogreMode, time);
    const FrustumPlanes fr = ExtractFrustumPlanes(viewProj);
    glDepthMask(GL_FALSE);
    for (const auto& t : scene.terrainWorld->Tiles()) {
        if (t->waterIndices.empty()) continue;
        const glm::vec3 c(t->origin + glm::vec2(t->size * 0.5f), (t->minZ + t->maxZ) * 0.5f);
        if (!IsSphereInFrustum(fr, c, glm::length(glm::vec3(t->size * 0.5f, t->size * 0.5f, (t->maxZ - t->minZ) * 0.5f)) + 1.0f)) continue;
        const GpuTile& g = terrain_->Tile(*t);
        glBindVertexArray(g.waterVao);
        glDrawElements(GL_TRIANGLES, g.waterCount, GL_UNSIGNED_INT, nullptr);
    }
    glBindVertexArray(0);
    if (scene.terrainWorld->City()) DrawCityGlow(viewProj, camPos, scene, false);
    glDepthMask(GL_TRUE);
    if (!editor || !scene.terrainWorld->showSwimBoxes) return;

    std::vector<glm::vec3> lines;
    for (const auto& t : scene.terrainWorld->Tiles()) {
        for (const auto& b : t->swimBoxes) {
            const glm::vec3 p[2] = {b.lo, b.hi};
            for (int axis = 0; axis < 3; ++axis) {
                for (int k = 0; k < 4; ++k) {
                    glm::vec3 a;
                    a[(axis + 1) % 3] = p[k & 1][(axis + 1) % 3];
                    a[(axis + 2) % 3] = p[k >> 1][(axis + 2) % 3];
                    a[axis] = p[0][axis];
                    lines.push_back(a);
                    a[axis] = p[1][axis];
                    lines.push_back(a);
                }
            }
        }
    }
    if (lines.empty()) return;
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetMat4("uModel", glm::mat4(1.0f));
    lineShader_.SetVec4("uColor", glm::vec4(0.35f, 0.85f, 1.0f, 0.55f));
    glBindVertexArray(brushVao_);
    glBindBuffer(GL_ARRAY_BUFFER, brushVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(lines.size() * sizeof(glm::vec3)), lines.data(), GL_DYNAMIC_DRAW);
    glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(lines.size()));
    glBindVertexArray(0);
}

} // namespace oge
