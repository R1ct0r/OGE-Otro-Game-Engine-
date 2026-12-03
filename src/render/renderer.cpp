#include "render/renderer.hpp"

#include "animation/scene_evaluator.hpp"
#include "environment/env_systems.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <vector>

namespace oge {

namespace {

constexpr float kPi = 3.14159265359f;
constexpr float kTwoPi = 6.28318530718f;
constexpr int kMaxLights = 8;

constexpr const char* kLitVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 5) in vec3 aColor;
layout (location = 7) in vec2 aTexCoord;

uniform mat4 uViewProj;
uniform mat4 uModel;

out vec3 vWorldPos;
out vec3 vWorldNormal;
out vec3 vLocalPos;
out vec3 vLocalNormal;
out vec3 vVertColor;
out vec2 vTexCoord;

void main() {
    vec4 worldPos = uModel * vec4(aPos, 1.0);
    vWorldPos = worldPos.xyz;
    vWorldNormal = mat3(transpose(inverse(uModel))) * aNormal;
    vLocalPos = aPos;
    vLocalNormal = normalize(aNormal);
    vVertColor = aColor;
    vTexCoord = aTexCoord;
    gl_Position = uViewProj * worldPos;
}
)";

constexpr const char* kInstancedLitVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in mat4 aInstanceMatrix;

uniform mat4 uViewProj;
uniform mat4 uModel;
uniform float uLocalScale;

out vec3 vWorldPos;
out vec3 vWorldNormal;
out vec3 vLocalPos;
out vec3 vLocalNormal;
out vec3 vVertColor;
out vec2 vTexCoord;

void main() {
    mat4 worldMat = uModel * aInstanceMatrix;
    vec4 worldPos = worldMat * vec4(aPos * uLocalScale, 1.0);
    vWorldPos = worldPos.xyz;
    vWorldNormal = mat3(transpose(inverse(worldMat))) * aNormal;
    vLocalPos = aPos;
    vLocalNormal = normalize(aNormal);
    vVertColor = vec3(1.0);
    vTexCoord = vec2(0.0);
    gl_Position = uViewProj * worldPos;
}
)";

constexpr const char* kLitFragmentShader = R"(
#version 330 core
in vec3 vWorldPos;
in vec3 vWorldNormal;
in vec3 vLocalPos;
in vec3 vLocalNormal;
in vec3 vVertColor;
in vec2 vTexCoord;

uniform vec3 uCameraPos;
uniform vec3 uBaseColor;
uniform int uUseVertColor;
uniform int uUseMeshUv;
uniform int uLightCount;
uniform vec3 uLightPos[8];
uniform vec3 uLightDir[8];
uniform vec3 uLightColor[8];
uniform vec4 uLightParams[8]; // x=type, y=intensity, z=range, w=spotCosOuter
uniform int uWireframe;
uniform vec3 uWireframeColor;
uniform float uAlpha;
uniform int uHasColorTex;
uniform vec2 uUvOffset;
uniform vec2 uUvScale;
uniform float uUvRotRad;
uniform sampler2D uColorTex;

out vec4 FragColor;

vec2 ComputeNormalTriplanarUV(vec3 p, vec3 n) {
    vec3 an = abs(n);
    if (an.z >= an.x && an.z >= an.y) return p.xy * 0.5 + 0.5;
    if (an.x >= an.y) return p.yz * 0.5 + 0.5;
    return p.xz * 0.5 + 0.5;
}

vec2 ApplyNormalUvTransform(vec2 baseUv) {
    vec2 sc = vec2(abs(uUvScale.x) < 1e-4 ? 1.0 : uUvScale.x, abs(uUvScale.y) < 1e-4 ? 1.0 : uUvScale.y);
    vec2 p = (baseUv - vec2(0.5)) / sc;
    float c = cos(uUvRotRad);
    float s = sin(uUvRotRad);
    vec2 r = vec2(c * p.x - s * p.y, s * p.x + c * p.y);
    return r + vec2(0.5) - uUvOffset;
}

void main() {
    if (uWireframe == 1) {
        FragColor = vec4(uWireframeColor, 1.0);
        return;
    }
    vec3 N = normalize(vWorldNormal);
    vec3 V = normalize(uCameraPos - vWorldPos);

    float hemi = N.z * 0.5 + 0.5;
    vec3 ambient = mix(vec3(0.14, 0.15, 0.18), vec3(0.26, 0.28, 0.33), hemi);
    vec3 lighting = ambient;

    vec3 effBase = (uUseVertColor == 1) ? vVertColor : uBaseColor;
    if (uHasColorTex == 1) {
        vec2 rawUv = (uUseMeshUv == 1) ? vTexCoord : ComputeNormalTriplanarUV(vLocalPos, normalize(vLocalNormal));
        vec2 uv = ApplyNormalUvTransform(rawUv);
        effBase *= texture(uColorTex, uv).rgb;
    }
    if (uLightCount == 0) {
        vec3 keyDir = normalize(vec3(0.55, -0.48, 0.82));
        vec3 fillDir = normalize(vec3(-0.65, 0.55, 0.25));
        float keyDiff = max(dot(N, keyDir), 0.0);
        float fillDiff = max(dot(N, fillDir), 0.0);
        vec3 H = normalize(keyDir + V);
        float spec = pow(max(dot(N, H), 0.0), 40.0) * 0.18;
        lighting += keyDiff * vec3(0.82, 0.80, 0.76) + fillDiff * vec3(0.22, 0.28, 0.38);
        vec3 color = effBase * lighting + vec3(spec);
        FragColor = vec4(color, uAlpha);
        return;
    }

    vec3 specSum = vec3(0.0);
    for (int i = 0; i < uLightCount && i < 8; ++i) {
        int lType = int(uLightParams[i].x + 0.5);
        float intensity = uLightParams[i].y;
        float rangeM = max(uLightParams[i].z, 0.5);
        vec3 L;
        float atten = 1.0;

        if (lType == 1) {
            L = normalize(-uLightDir[i]);
            atten = intensity * 0.16;
        } else {
            vec3 diff = uLightPos[i] - vWorldPos;
            float dist = length(diff);
            L = dist > 1e-4 ? (diff / dist) : vec3(0.0, 0.0, 1.0);
            float rNorm = clamp(1.0 - dist / rangeM, 0.0, 1.0);
            atten = (intensity / (1.0 + 0.22 * dist * dist)) * (rNorm * rNorm);
            if (lType == 2) {
                float cosT = dot(-L, normalize(uLightDir[i]));
                float outerC = uLightParams[i].w;
                atten *= smoothstep(outerC, min(outerC + 0.12, 0.999), cosT);
            } else if (lType == 3) {
                atten *= max(dot(-L, normalize(uLightDir[i])), 0.0);
            }
        }
        float ndl = max(dot(N, L), 0.0);
        lighting += uLightColor[i] * (ndl * atten);
        vec3 H = normalize(L + V);
        specSum += uLightColor[i] * (pow(max(dot(N, H), 0.0), 32.0) * 0.15 * atten);
    }

    FragColor = vec4(effBase * lighting + specSum, uAlpha);
}
)";

// OGRE PS2 Emotion Engine + Graphics Synthesizer Shaders (supporting all OGRE material types)
constexpr const char* kOgreLitVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 5) in vec3 aColor;
layout (location = 6) in vec3 aBakedLight;
layout (location = 7) in vec2 aTexCoord;

uniform mat4 uViewProj;
uniform mat4 uModel;
uniform vec3 uCameraPos;
uniform vec2 uGsResolution;
uniform float uVertexSnapJitter;
uniform float uFogStartMeters;
uniform int uUseBakedLight;
uniform int uLightCount;
uniform vec3 uLightPos[8];
uniform vec3 uLightDir[8];
uniform vec3 uLightColor[8];
uniform vec4 uLightParams[8];

out vec3 vWorldPos;
out vec3 vWorldNormal;
out vec3 vLocalPos;
out vec3 vLocalNormal;
out vec3 vVertexLight;
out vec3 vVertColor;
out vec2 vTexCoord;
out float vFogFactor;

vec3 ComputeEmotionEngineLighting(vec3 worldPos, vec3 N) {
    float hemi = N.z * 0.5 + 0.5;
    vec3 accum = mix(vec3(0.15, 0.15, 0.20), vec3(0.30, 0.30, 0.36), hemi);

    if (uLightCount == 0) {
        vec3 keyDir = normalize(vec3(0.55, -0.48, 0.82));
        vec3 fillDir = normalize(vec3(-0.65, 0.55, 0.25));
        accum += max(dot(N, keyDir), 0.0) * vec3(0.88, 0.84, 0.75);
        accum += max(dot(N, fillDir), 0.0) * vec3(0.24, 0.29, 0.42);
        return accum;
    }

    for (int i = 0; i < uLightCount && i < 8; ++i) {
        int lType = int(uLightParams[i].x + 0.5);
        float intensity = uLightParams[i].y;
        float rangeM = max(uLightParams[i].z, 0.5);
        vec3 L;
        float atten = 1.0;

        if (lType == 1) {
            L = normalize(-uLightDir[i]);
            atten = intensity * 0.16;
        } else {
            vec3 diff = uLightPos[i] - worldPos;
            float dist = length(diff);
            L = dist > 1e-4 ? (diff / dist) : vec3(0.0, 0.0, 1.0);
            float rNorm = clamp(1.0 - dist / rangeM, 0.0, 1.0);
            atten = (intensity / (1.0 + 0.22 * dist * dist)) * (rNorm * rNorm);
            if (lType == 2) {
                float cosT = dot(-L, normalize(uLightDir[i]));
                float outerC = uLightParams[i].w;
                atten *= smoothstep(outerC, min(outerC + 0.12, 0.999), cosT);
            } else if (lType == 3) {
                atten *= max(dot(-L, normalize(uLightDir[i])), 0.0);
            }
        }
        accum += uLightColor[i] * (max(dot(N, L), 0.0) * atten);
    }
    return accum;
}

void main() {
    vec4 worldPos = uModel * vec4(aPos, 1.0);
    vec3 N = normalize(mat3(transpose(inverse(uModel))) * aNormal);

    vWorldPos = worldPos.xyz;
    vWorldNormal = N;
    vLocalPos = aPos;
    vLocalNormal = normalize(aNormal);
    vVertColor = aColor;
    vTexCoord = aTexCoord;

    if (uUseBakedLight == 1) {
        vVertexLight = aBakedLight;
    } else {
        vVertexLight = ComputeEmotionEngineLighting(worldPos.xyz, N);
    }

    float dist = length(uCameraPos - worldPos.xyz);
    vFogFactor = clamp((dist - uFogStartMeters) / 68.0, 0.0, 1.0);

    vec4 clip = uViewProj * worldPos;
    if (uVertexSnapJitter > 0.005) {
        vec2 snapGrid = max(uGsResolution, vec2(320.0, 224.0)) * 0.5;
        vec2 ndc = clip.xy / clip.w;
        vec2 snapped = floor(ndc * snapGrid + 0.5) / snapGrid;
        ndc = mix(ndc, snapped, clamp(uVertexSnapJitter, 0.0, 1.0));
        clip.xy = ndc * clip.w;
    }
    gl_Position = clip;
}
)";

constexpr const char* kOgreInstancedLitVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in mat4 aInstanceMatrix;

uniform mat4 uViewProj;
uniform mat4 uModel;
uniform float uLocalScale;
uniform vec3 uCameraPos;
uniform vec2 uGsResolution;
uniform float uVertexSnapJitter;
uniform float uFogStartMeters;
uniform int uLightCount;
uniform vec3 uLightPos[8];
uniform vec3 uLightDir[8];
uniform vec3 uLightColor[8];
uniform vec4 uLightParams[8];

out vec3 vWorldPos;
out vec3 vWorldNormal;
out vec3 vLocalPos;
out vec3 vLocalNormal;
out vec3 vVertexLight;
out vec3 vVertColor;
out vec2 vTexCoord;
out float vFogFactor;

void main() {
    mat4 worldMat = uModel * aInstanceMatrix;
    vec4 worldPos = worldMat * vec4(aPos * uLocalScale, 1.0);
    vec3 N = normalize(mat3(transpose(inverse(worldMat))) * aNormal);

    vWorldPos = worldPos.xyz;
    vWorldNormal = N;
    vLocalPos = aPos;
    vLocalNormal = normalize(aNormal);
    vVertColor = vec3(1.0);
    vTexCoord = vec2(0.0);

    float hemi = N.z * 0.5 + 0.5;
    vec3 accum = mix(vec3(0.15, 0.15, 0.20), vec3(0.30, 0.30, 0.36), hemi);
    if (uLightCount == 0) {
        vec3 keyDir = normalize(vec3(0.55, -0.48, 0.82));
        vec3 fillDir = normalize(vec3(-0.65, 0.55, 0.25));
        accum += max(dot(N, keyDir), 0.0) * vec3(0.88, 0.84, 0.75);
        accum += max(dot(N, fillDir), 0.0) * vec3(0.24, 0.29, 0.42);
    } else {
        for (int i = 0; i < uLightCount && i < 8; ++i) {
            int lType = int(uLightParams[i].x + 0.5);
            float intensity = uLightParams[i].y;
            float rangeM = max(uLightParams[i].z, 0.5);
            vec3 L = (lType == 1) ? normalize(-uLightDir[i]) : normalize(uLightPos[i] - worldPos.xyz);
            float atten = (lType == 1) ? intensity * 0.16 : (intensity / (1.0 + 0.22 * dot(uLightPos[i] - worldPos.xyz, uLightPos[i] - worldPos.xyz)));
            accum += uLightColor[i] * (max(dot(N, L), 0.0) * atten);
        }
    }
    vVertexLight = accum;

    float dist = length(uCameraPos - worldPos.xyz);
    vFogFactor = clamp((dist - uFogStartMeters) / 68.0, 0.0, 1.0);

    vec4 clip = uViewProj * worldPos;
    if (uVertexSnapJitter > 0.005) {
        vec2 snapGrid = max(uGsResolution, vec2(320.0, 224.0)) * 0.5;
        vec2 ndc = clip.xy / clip.w;
        vec2 snapped = floor(ndc * snapGrid + 0.5) / snapGrid;
        ndc = mix(ndc, snapped, clamp(uVertexSnapJitter, 0.0, 1.0));
        clip.xy = ndc * clip.w;
    }
    gl_Position = clip;
}
)";

constexpr const char* kOgreLitFragmentShader = R"(
#version 330 core
in vec3 vWorldPos;
in vec3 vWorldNormal;
in vec3 vLocalPos;
in vec3 vLocalNormal;
in vec3 vVertexLight;
in vec3 vVertColor;
in vec2 vTexCoord;
in float vFogFactor;

uniform vec3 uCameraPos;
uniform vec3 uBaseColor;
uniform vec3 uSecondaryColor;
uniform int uUseVertColor;
uniform int uUseMeshUv;
uniform float uTime;

// Material properties
uniform int uSurfaceType; // 1=Base, 2=Metal, 3=Glass, 4=Water, 5=Emissive, 6=Fur, 7=Volume
uniform float uAlpha;
uniform int uAlphaMode;   // 0=Opaque, 1=AlphaTest, 2=AlphaBlend
uniform float uAlphaCutoff;
uniform float uRoughness;
uniform float uMetallic;
uniform float uGsSpecular;
uniform float uNormalStrength;
uniform float uParamA;
uniform float uParamB;
uniform float uParamC;
uniform int uUseBakedLight;

// Textures
uniform int uHasColorTex;
uniform int uHasAlphaTex;
uniform int uHasRoughTex;
uniform int uHasNormalTex;
uniform int uHasEnvTex;
uniform float uEnvExposure;
uniform float uEnvRotRad;

uniform vec2 uUvOffset;
uniform vec2 uUvScale;
uniform float uUvRotRad;
uniform float uRainFog;
uniform float uRainWetness;

// OGRE PS2 Showcase Engine Controls (Materials, Textures & EE Lighting)
uniform float uTexLodBias;
uniform float uMicroGrit;
uniform float uClearCoat;
uniform float uRimBoost;
uniform float uWrapDiffuse;
uniform float uShadowContrast;
uniform float uExposure;
uniform float uFogDensity;
uniform vec3 uFogColor;
uniform vec3 uColorGradeTint;
uniform float uGsDitherStrength;
uniform int uGs16BitQuantize;
uniform int uWireframe;
uniform vec3 uWireframeColor;

uniform sampler2D uColorTex;
uniform sampler2D uAlphaTex;
uniform sampler2D uRoughTex;
uniform sampler2D uNormalTex;
uniform sampler2D uEnvTex;

out vec4 FragColor;

float Bayer4x4(ivec2 p) {
    const int kBayer[16] = int[16](
         0,  8,  2, 10,
        12,  4, 14,  6,
         3, 11,  1,  9,
        15,  7, 13,  5
    );
    int idx = (p.y & 3) * 4 + (p.x & 3);
    return (float(kBayer[idx]) / 16.0) - 0.5;
}

vec2 ComputeTriplanarUV(vec3 p, vec3 n) {
    vec3 an = abs(n);
    if (an.z >= an.x && an.z >= an.y) return p.xy * 0.5 + 0.5;
    if (an.x >= an.y) return p.yz * 0.5 + 0.5;
    return p.xz * 0.5 + 0.5;
}

vec2 ApplyUvTransform(vec2 baseUv) {
    vec2 sc = vec2(abs(uUvScale.x) < 1e-4 ? 1.0 : uUvScale.x, abs(uUvScale.y) < 1e-4 ? 1.0 : uUvScale.y);
    vec2 p = (baseUv - vec2(0.5)) / sc;
    float c = cos(uUvRotRad);
    float s = sin(uUvRotRad);
    vec2 r = vec2(c * p.x - s * p.y, s * p.x + c * p.y);
    return r + vec2(0.5) - uUvOffset;
}

vec3 SampleEnvMap(vec3 dir) {
    if (uHasEnvTex == 1) {
        float ca = cos(uEnvRotRad);
        float sa = sin(uEnvRotRad);
        vec3 d = vec3(ca * dir.x - sa * dir.y, sa * dir.x + ca * dir.y, dir.z);
        float u = atan(d.y, d.x) / 6.2831853 + 0.5;
        float v = asin(clamp(d.z, -1.0, 1.0)) / 3.14159265 + 0.5;
        vec3 hdr = texture(uEnvTex, vec2(u, v)).rgb * uEnvExposure;
        return hdr / (1.0 + hdr); // GS soft Reinhard tone map
    }
    // Procedural PS2 studio reflection sphere map fallback
    float sky = dir.z * 0.5 + 0.5;
    vec3 ground = vec3(0.14, 0.15, 0.19);
    vec3 horizon = vec3(0.45, 0.52, 0.64);
    vec3 zenith = vec3(0.75, 0.84, 0.96);
    return mix(ground, mix(horizon, zenith, smoothstep(0.45, 0.95, sky)), smoothstep(0.35, 0.55, sky));
}

float Hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float ValueNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = Hash21(i);
    float b = Hash21(i + vec2(1.0, 0.0));
    float c = Hash21(i + vec2(0.0, 1.0));
    float d = Hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

void main() {
    if (uWireframe == 1) {
        FragColor = vec4(uWireframeColor, 1.0);
        return;
    }
    vec3 N = normalize(vWorldNormal);
    vec3 V = normalize(uCameraPos - vWorldPos);
    vec2 rawUv = (uUseMeshUv == 1) ? vTexCoord : ComputeTriplanarUV(vLocalPos, vLocalNormal);
    vec2 uv = ApplyUvTransform(rawUv);

    vec3 outColor = uBaseColor * vVertexLight;
    float outAlpha = 1.0;

    if (uSurfaceType <= 1 || uSurfaceType == 6) {
        // Base material (PS2 opaque / alpha-tested / alpha-blended + optional baked lighting)
        vec3 albedo = (uUseVertColor == 1) ? vVertColor : uBaseColor;
        float texAlpha = 1.0;
        if (uHasColorTex == 1) {
            vec4 texCol = texture(uColorTex, uv, uTexLodBias);
            albedo *= texCol.rgb;
            texAlpha = texCol.a;
        }
        float alphaVal = uAlpha * texAlpha;
        if (uHasAlphaTex == 1) {
            alphaVal *= texture(uAlphaTex, uv, uTexLodBias).r;
        }
        if (uAlphaMode == 1 && alphaVal < uAlphaCutoff) {
            discard;
        }
        outAlpha = (uAlphaMode == 2) ? alphaVal : 1.0;

        float rough = uRoughness;
        if (uHasRoughTex == 1) {
            rough = clamp(rough * texture(uRoughTex, uv, uTexLodBias).r * 1.4, 0.05, 1.0);
        }

        // Black / MGS3 procedural micro-detail grit breaking low-res GS bilinear softness
        if (uMicroGrit > 0.01) {
            float g1 = ValueNoise(vWorldPos.xy * 18.0 + vec2(vWorldPos.z * 7.5)) - 0.5;
            float g2 = ValueNoise(vWorldPos.xy * 52.0 - vec2(vWorldPos.z * 19.0)) - 0.5;
            float grit = (g1 * 0.14 + g2 * 0.09) * uMicroGrit;
            albedo = clamp(albedo * (1.0 + grit), 0.02, 1.25);
            rough = clamp(rough + grit * 0.45, 0.04, 1.0);
        }

        vec3 effN = N;
        if (uHasNormalTex == 1) {
            vec3 nMap = texture(uNormalTex, uv, uTexLodBias).xyz * 2.0 - 1.0;
            effN = normalize(N + vec3(nMap.x, nMap.y, 0.0) * uNormalStrength * 0.75);
        }

        vec3 contrastLight = pow(max(vVertexLight, vec3(0.01)), vec3(uShadowContrast));
        if (uUseBakedLight == 1) {
            outColor = albedo * contrastLight;
        } else {
            vec3 keyDir = normalize(vec3(0.55, -0.48, 0.82));
            vec3 H = normalize(keyDir + V);
            float specPow = mix(64.0, 6.0, rough);
            float specScale = uGsSpecular * (1.0 - rough * 0.6) + uRainWetness * 0.28;
            float spec = pow(max(dot(effN, H), 0.0), specPow) * specScale;
            float normalMod = (uHasNormalTex == 1) ? (0.7 + 0.35 * max(dot(effN, keyDir), 0.0)) : 1.0;

            // Tekken 5 / PoP wrap diffuse softening shadow terminator for skin & cloth warmth
            float wrapNdl = max((dot(effN, keyDir) + uWrapDiffuse) / (1.0 + uWrapDiffuse), 0.0);
            vec3 wrapFill = albedo * (wrapNdl * uWrapDiffuse * 0.42);
            outColor = albedo * contrastLight * (1.0 - uRainFog * 0.22) * normalMod + wrapFill + vec3(spec);
        }

        // Gran Turismo 4 / Wet Clear-Coat dual-lobe sharp varnish + env sheen
        if (uClearCoat > 0.01) {
            vec3 keyDir = normalize(vec3(0.55, -0.48, 0.82));
            vec3 H = normalize(keyDir + V);
            vec3 R = reflect(-V, effN);
            float fresnelCoat = pow(1.0 - max(dot(effN, V), 0.0), 4.0);
            float coatSpec = pow(max(dot(effN, H), 0.0), 112.0) * (uClearCoat * 1.15);
            vec3 coatEnv = SampleEnvMap(R) * (fresnelCoat * uClearCoat * 0.62);
            outColor += vec3(coatSpec) + coatEnv;
        }

        // God of War II / Tekken 5 Emotion Engine Fresnel rim highlight
        if (uRimBoost > 0.01) {
            float rim = pow(1.0 - max(dot(effN, V), 0.0), 2.6) * uRimBoost;
            outColor += mix(vec3(0.75, 0.84, 1.0), uBaseColor + vec3(0.28), 0.45) * (rim * 0.55);
        }
    } else if (uSurfaceType == 2) {
        // Metal: PS2 Sphere/Env Mapping + Fresnel + Anisotropic shine
        vec3 R = reflect(-V, N);
        vec3 envCol = SampleEnvMap(R);
        float fresnel = pow(1.0 - max(dot(N, V), 0.0), 3.0);
        vec3 tint = mix(vec3(1.0), uBaseColor, uMetallic);
        float roughBlur = mix(1.0, 0.45, uRoughness);
        vec3 specEnv = envCol * tint * uGsSpecular * roughBlur;
        float aniso = pow(1.0 - abs(dot(N, V)), 2.5) * uParamC * 0.25;
        outColor = uBaseColor * vVertexLight * (1.0 - uMetallic * 0.65) + specEnv + tint * (fresnel * 0.35 + aniso);
    } else if (uSurfaceType == 3) {
        // Glass: PS2 GS translucent Fresnel + env reflection
        vec3 R = reflect(-V, N);
        vec3 envCol = SampleEnvMap(R);
        float fresnel = pow(1.0 - max(dot(N, V), 0.0), 2.8) * uParamB;
        float spec = pow(max(dot(R, normalize(vec3(0.55, -0.48, 0.82))), 0.0), 42.0) * 0.85;
        outColor = mix(uBaseColor * 0.55, envCol * uBaseColor, 0.65) + vec3(spec + fresnel * 0.5);
        outAlpha = clamp(uAlpha + fresnel * 0.65, 0.08, 0.96);
    } else if (uSurfaceType == 4) {
        // Water: PS2 dual-scrolling wave ripples + Fresnel depth tint
        float spd = uParamA;
        float scl = max(uParamB, 0.2);
        float amp = uParamC;
        vec2 wuv = vWorldPos.xy * scl * 0.35;
        float n1 = ValueNoise(wuv + vec2(uTime * spd * 0.45, uTime * spd * 0.22));
        float n2 = ValueNoise(wuv * 1.7 - vec2(uTime * spd * 0.32, -uTime * spd * 0.38));
        float wave = (n1 - n2) * amp;
        vec3 wN = normalize(N + vec3(wave * 1.6, -wave * 1.4, 0.0));
        vec3 R = reflect(-V, wN);
        vec3 envCol = SampleEnvMap(R);
        float fresnel = pow(1.0 - max(dot(wN, V), 0.0), 3.0);
        vec3 waterCol = mix(uBaseColor, uSecondaryColor, clamp(fresnel + (n1 * 0.4), 0.0, 1.0));
        float glint = pow(max(dot(R, normalize(vec3(0.55, -0.48, 0.82))), 0.0), 36.0) * uGsSpecular;
        outColor = mix(waterCol * vVertexLight, envCol, fresnel * 0.55) + vec3(glint);
        outAlpha = clamp(uAlpha + fresnel * 0.3, 0.25, 0.98);
    } else if (uSurfaceType == 5) {
        // Emissive: PS2 GS overbright self-lit + Color/Video texture support
        vec3 emitBase = uBaseColor;
        if (uHasColorTex == 1) {
            emitBase *= texture(uColorTex, uv, uTexLodBias).rgb;
        }
        float pulse = (uParamB > 0.01) ? (0.65 + 0.35 * sin(uTime * uParamB * 6.2831853)) : 1.0;
        outColor = emitBase * uParamA * pulse;
        outAlpha = 1.0;
    } else if (uSurfaceType == 7) {
        // Volume: PS2 volumetric fog/haze falloff
        float facing = abs(dot(N, V));
        float thickness = pow(facing, max(uParamB, 0.2));
        float turb = 0.7 + 0.6 * ValueNoise(vWorldPos.xy * 1.2 + vec2(uTime * 0.25, vWorldPos.z * 0.8));
        float dens = clamp(thickness * uParamA * mix(1.0, turb, uParamC), 0.0, 0.95);
        outColor = uBaseColor * (0.45 + 0.55 * vVertexLight);
        outAlpha = dens;
    }
    if (uAlphaMode == 2 && (uSurfaceType == 2 || uSurfaceType == 5)) {
        outAlpha = clamp(uAlpha, 0.0, 1.0);
    }

    vec3 fogColor = mix(uFogColor * 0.22, uFogColor * 0.45, clamp(uRainFog, 0.0, 1.0));
    float effFog = clamp((vFogFactor * uFogDensity) + uRainFog * 0.42 * clamp(length(uCameraPos - vWorldPos) / 38.0, 0.0, 1.0), 0.0, 0.90);
    if (uSurfaceType != 5) {
        outColor = mix(outColor, fogColor, effFog);
    }

    // Emotion Engine ACES-like exposure & PS2 showcase color grade
    outColor = outColor * uExposure * uColorGradeTint;
    outColor = (outColor * (2.51 * outColor + 0.03)) / (outColor * (2.43 * outColor + 0.59) + 0.14);

    // PS2 GS DTHE 4x4 ordered dithering + optional 16-bit RGB555 quantization
    float dither = Bayer4x4(ivec2(gl_FragCoord.xy)) * (uGsDitherStrength / 31.0);
    outColor = clamp(outColor + dither, 0.0, 1.0);
    if (uGs16BitQuantize == 1) {
        outColor = floor(outColor * 31.0 + 0.5) / 31.0;
    }

    FragColor = vec4(outColor, outAlpha);
}
)";

// Shadow of the Colossus PS2 Fur Shell Shader
constexpr const char* kOgreFurVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;

uniform mat4 uViewProj;
uniform mat4 uModel;
uniform vec2 uGsResolution;
uniform float uShellLayer;   // [0..1]
uniform float uFurLength;    // meters
uniform float uFurDroop;

out vec3 vLocalPos;
out vec3 vLocalNormal;
out vec3 vWorldNormal;
out float vShellLayer;

void main() {
    vec3 N = normalize(aNormal);
    vec3 worldN = normalize(mat3(transpose(inverse(uModel))) * N);
    vec4 worldPos = uModel * vec4(aPos, 1.0);

    // Extrude shell along normal + subtle gravity droop on outer layers (SotC shell technique)
    worldPos.xyz += worldN * (uShellLayer * uFurLength);
    worldPos.z -= (uShellLayer * uShellLayer) * uFurLength * uFurDroop;

    vLocalPos = aPos;
    vLocalNormal = N;
    vWorldNormal = worldN;
    vShellLayer = uShellLayer;

    vec4 clip = uViewProj * worldPos;
    vec2 snapGrid = max(uGsResolution, vec2(320.0, 224.0)) * 0.5;
    vec2 ndc = clip.xy / clip.w;
    ndc = floor(ndc * snapGrid + 0.5) / snapGrid;
    clip.xy = ndc * clip.w;
    gl_Position = clip;
}
)";

constexpr const char* kOgreFurFragmentShader = R"(
#version 330 core
in vec3 vLocalPos;
in vec3 vLocalNormal;
in vec3 vWorldNormal;
in float vShellLayer;

uniform vec3 uRootColor;
uniform vec3 uTipColor;
uniform float uFurDensity;
uniform vec2 uUvOffset;
uniform vec2 uUvScale;
uniform float uUvRotRad;
uniform float uRainFog;
uniform float uRainWetness;
uniform int uWireframe;
uniform vec3 uWireframeColor;

out vec4 FragColor;

float Hash21(vec2 p) {
    p = fract(p * vec2(127.1, 311.7));
    p += dot(p, p + 34.5);
    return fract(p.x * p.y);
}

vec2 ComputeTriplanarUV(vec3 p, vec3 n) {
    vec3 an = abs(n);
    if (an.z >= an.x && an.z >= an.y) return p.xy;
    if (an.x >= an.y) return p.yz;
    return p.xz;
}

void main() {
    vec2 sc = vec2(abs(uUvScale.x) < 1e-4 ? 1.0 : uUvScale.x, abs(uUvScale.y) < 1e-4 ? 1.0 : uUvScale.y);
    vec2 rawUv = ComputeTriplanarUV(vLocalPos, vLocalNormal) / sc;
    float c = cos(uUvRotRad);
    float s = sin(uUvRotRad);
    vec2 uv = (vec2(c * rawUv.x - s * rawUv.y, s * rawUv.x + c * rawUv.y) - uUvOffset) * uFurDensity;
    float strand = Hash21(floor(uv));
    float taper = 1.0 - vShellLayer * 0.85;
    if (vShellLayer > 0.01 && strand > taper) {
        discard; // PS2 GS Alpha Test (ATST) fur strand cutout
    }
    if (uWireframe == 1) {
        FragColor = vec4(uWireframeColor, 1.0);
        return;
    }

    vec3 keyDir = normalize(vec3(0.55, -0.48, 0.82));
    float ndl = 0.45 + 0.55 * max(dot(normalize(vWorldNormal), keyDir), 0.0);
    float rootAo = mix(0.38, 1.0, vShellLayer);
    vec3 col = mix(uRootColor, uTipColor, vShellLayer) * ndl * rootAo;
    col = floor(clamp(col, 0.0, 1.0) * 31.0 + 0.5) / 31.0;
    FragColor = vec4(col, 1.0);
}
)";

// Equirectangular Sky Dome Shader (HDRI / Simil-HDRI)
constexpr const char* kOgreSkyVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
uniform mat4 uViewProj;
uniform vec3 uCameraPos;
out vec3 vDir;
void main() {
    vDir = aPos;
    vec4 pos = uViewProj * vec4(uCameraPos + aPos * 120.0, 1.0);
    gl_Position = pos.xyww;
}
)";

constexpr const char* kOgreSkyFragmentShader = R"(
#version 330 core
in vec3 vDir;
uniform sampler2D uEnvTex;
uniform float uExposure;
uniform float uRotRad;
out vec4 FragColor;

void main() {
    vec3 d = normalize(vDir);
    float ca = cos(uRotRad);
    float sa = sin(uRotRad);
    vec3 r = vec3(ca * d.x - sa * d.y, sa * d.x + ca * d.y, d.z);
    float u = atan(r.y, r.x) / 6.2831853 + 0.5;
    float v = asin(clamp(r.z, -1.0, 1.0)) / 3.14159265 + 0.5;
    vec3 hdr = texture(uEnvTex, vec2(u, v)).rgb * uExposure;
    vec3 col = hdr / (1.0 + hdr);
    col = floor(clamp(col, 0.0, 1.0) * 31.0 + 0.5) / 31.0;
    FragColor = vec4(col, 1.0);
}
)";

// PS2 GS Quarter-Res Pseudo-HDR Bloom Extract & Warm Blur Pass (SotC / PoP T2T)
constexpr const char* kOgreBloomFragmentShader = R"(
#version 330 core
in vec2 vUv;
uniform sampler2D uGsTexture;
uniform vec2 uGsResolution;
uniform float uBloomThreshold;
uniform float uBloomTintWarmth;
out vec4 FragColor;

void main() {
    vec2 texel = 1.0 / max(uGsResolution, vec2(1.0));
    vec3 sum = vec3(0.0);
    float totalW = 0.0;
    float thLo = max(uBloomThreshold - 0.18, 0.10);
    float thHi = uBloomThreshold + 0.36;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            float w = 1.0 / (1.0 + float(x * x + y * y) * 0.42);
            vec3 c = texture(uGsTexture, vUv + vec2(float(x), float(y)) * texel * 1.85).rgb;
            float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
            float mask = smoothstep(thLo, thHi, luma);
            sum += c * mask * w;
            totalW += w;
        }
    }
    vec3 bloomCol = sum / max(totalW, 1.0);
    vec3 warmTint = mix(vec3(1.0), vec3(1.22, 0.96, 0.68), clamp(uBloomTintWarmth, 0.0, 1.0));
    FragColor = vec4(bloomCol * warmTint, 1.0);
}
)";

// Analog RCA Composite Video + PS2 GS Defocus Blur + Bloom + CRT 448i Scanlines Post-Processing
constexpr const char* kOgreCrtVertexShader = R"(
#version 330 core
layout (location = 0) in vec2 aNdc;
out vec2 vUv;
void main() {
    vUv = aNdc * 0.5 + 0.5;
    gl_Position = vec4(aNdc, 0.0, 1.0);
}
)";

constexpr const char* kOgreCrtFragmentShader = R"(
#version 330 core
in vec2 vUv;

uniform sampler2D uGsTexture;
uniform sampler2D uBloomTexture;
uniform sampler2D uHistoryTexture;
uniform vec2 uGsResolution;
uniform vec2 uOutputResolution;
uniform float uTime;
uniform float uBloomIntensity;
uniform float uBlurIntensity;
uniform float uMotionBlur;
uniform vec2 uMotionVec;
uniform int uHasHistory;
uniform float uInterlaceScanlines;
uniform float uCrtCurvature;
uniform float uRcaChroma;

out vec4 FragColor;

vec3 RgbToYiq(vec3 c) {
    return vec3(
         0.299 * c.r + 0.587 * c.g + 0.114 * c.b,
         0.596 * c.r - 0.274 * c.g - 0.322 * c.b,
         0.211 * c.r - 0.523 * c.g + 0.312 * c.b
    );
}

vec3 YiqToRgb(vec3 yiq) {
    return vec3(
        yiq.x + 0.956 * yiq.y + 0.621 * yiq.z,
        yiq.x - 0.272 * yiq.y - 0.647 * yiq.z,
        yiq.x - 1.106 * yiq.y + 1.703 * yiq.z
    );
}

float Hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

vec3 SampleGsWithDefocus(vec2 uv, vec2 texel) {
    vec3 center = texture(uGsTexture, uv).rgb;
    if (uBlurIntensity <= 0.005) return center;
    float r = uBlurIntensity * 2.25;
    vec3 blur = center * 0.28;
    blur += texture(uGsTexture, uv + vec2( r * texel.x,  0.0)).rgb * 0.18;
    blur += texture(uGsTexture, uv + vec2(-r * texel.x,  0.0)).rgb * 0.18;
    blur += texture(uGsTexture, uv + vec2( 0.0,  r * texel.y)).rgb * 0.18;
    blur += texture(uGsTexture, uv + vec2( 0.0, -r * texel.y)).rgb * 0.18;
    return mix(center, blur, clamp(uBlurIntensity, 0.0, 1.0));
}

void main() {
    vec2 centered = vUv * 2.0 - 1.0;
    float curveScale = clamp(uCrtCurvature, 0.0, 0.45) * 4.0;
    vec2 offset = (centered.yx / 6.8) * curveScale;
    vec2 curvedUv = (centered + centered * offset * offset) * 0.5 + 0.5;

    if (curvedUv.x < 0.0 || curvedUv.x > 1.0 || curvedUv.y < 0.0 || curvedUv.y > 1.0) {
        FragColor = vec4(0.02, 0.02, 0.025, 1.0);
        return;
    }

    vec2 texel = 1.0 / max(uGsResolution, vec2(1.0));
    float lineJitter = (Hash12(vec2(floor(curvedUv.y * uGsResolution.y), floor(uTime * 30.0))) - 0.5) * 0.18 * uInterlaceScanlines * texel.x;
    vec2 uv = vec2(curvedUv.x + lineJitter, curvedUv.y);

    vec3 gsSample = SampleGsWithDefocus(uv, texel);
    if (uMotionBlur > 0.01 && uHasHistory == 1) {
        vec2 radialVel = (curvedUv - vec2(0.5)) * (length(uMotionVec) * 0.14 + 0.008) * uMotionBlur;
        vec2 vel = clamp(uMotionVec * 0.45 + radialVel, vec2(-0.08), vec2(0.08));
        vec3 hist0 = texture(uHistoryTexture, clamp(uv - vel * 0.35, 0.002, 0.998)).rgb;
        vec3 hist1 = texture(uHistoryTexture, clamp(uv - vel * 0.72, 0.002, 0.998)).rgb;
        vec3 hist2 = texture(uHistoryTexture, clamp(uv - vel * 1.10, 0.002, 0.998)).rgb;
        vec3 accumHist = hist0 * 0.45 + hist1 * 0.35 + hist2 * 0.20;
        gsSample = mix(gsSample, accumHist, clamp(uMotionBlur * 0.72, 0.0, 0.75));
    }

    float lumaCenter = RgbToYiq(gsSample).x;
    float lumaLeft   = RgbToYiq(SampleGsWithDefocus(uv - vec2(texel.x * 0.6, 0.0), texel)).x;
    float lumaRight  = RgbToYiq(SampleGsWithDefocus(uv + vec2(texel.x * 0.6, 0.0), texel)).x;
    float Y = mix(lumaCenter, lumaCenter * 0.72 + (lumaLeft + lumaRight) * 0.14, clamp(uRcaChroma * 4.0, 0.0, 1.0));

    vec2 iq = vec2(0.0);
    if (uRcaChroma > 0.005) {
        const float kWeights[5] = float[5](0.12, 0.22, 0.32, 0.22, 0.12);
        for (int i = -2; i <= 2; ++i) {
            vec2 sampleUv = uv + vec2((float(i) * (1.2 + uRcaChroma * 2.0) + 0.35) * texel.x, 0.0);
            iq += RgbToYiq(SampleGsWithDefocus(sampleUv, texel)).yz * kWeights[i + 2];
        }
    } else {
        iq = RgbToYiq(gsSample).yz;
    }

    vec3 color = clamp(YiqToRgb(vec3(Y, iq * (1.0 + uRcaChroma * 0.45))), 0.0, 1.0);

    // PS2 GS additive Bloom composite
    if (uBloomIntensity > 0.005) {
        vec3 bloom = texture(uBloomTexture, uv).rgb * (uBloomIntensity * 1.15);
        color = clamp(color + bloom, 0.0, 1.0);
    }

    if (uInterlaceScanlines > 0.01) {
        float interlacePhase = mod(floor(uTime * 59.94), 2.0) * 0.28;
        float scanPhase = (curvedUv.y * uGsResolution.y + interlacePhase) * 6.2831853;
        float scanline = 1.0 - (0.16 * uInterlaceScanlines) * (1.0 - cos(scanPhase));
        color *= scanline;
    }

    float triad = mod(floor(gl_FragCoord.x), 3.0);
    vec3 mask = mix(vec3(0.95), vec3(1.06), vec3(float(triad == 0.0), float(triad == 1.0), float(triad == 2.0)));
    color *= mix(vec3(1.0), mask, 0.35 * clamp(uInterlaceScanlines * 1.2 + uCrtCurvature * 2.0, 0.0, 1.0));

    float grain = (Hash12(gl_FragCoord.xy + fract(uTime * 17.3) * 100.0) - 0.5) * 0.018;
    float vigAmt = clamp(uCrtCurvature * 2.0 + 0.18, 0.15, 0.55);
    float vig = 1.0 - dot(centered * vigAmt, centered * vigAmt);
    color = clamp((color + grain) * clamp(vig, 0.62, 1.0), 0.0, 1.0);

    FragColor = vec4(color, 1.0);
}
)";

constexpr const char* kOutlineVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
uniform mat4 uViewProj;
uniform mat4 uModel;
uniform vec2 uViewportSize;
uniform float uOutlinePixels;
void main() {
    vec4 clipPos = uViewProj * uModel * vec4(aPos, 1.0);
    if (uOutlinePixels > 0.0) {
        mat3 nMat = transpose(inverse(mat3(uModel)));
        vec3 worldN = normalize(nMat * aNormal);
        vec4 clipN = uViewProj * vec4(worldN, 0.0);
        vec2 dir2 = clipN.xy;
        float len2 = length(dir2);
        if (len2 > 1e-5) {
            dir2 /= len2;
            vec2 ndcStep = (uOutlinePixels * 2.0) / max(uViewportSize, vec2(1.0));
            clipPos.xy += dir2 * ndcStep * clipPos.w;
        }
    }
    gl_Position = clipPos;
}
)";

constexpr const char* kInstancedOutlineVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in mat4 aInstanceMatrix;
uniform mat4 uViewProj;
uniform mat4 uModel;
uniform float uLocalScale;
uniform vec2 uViewportSize;
uniform float uOutlinePixels;
void main() {
    mat4 instModel = uModel * aInstanceMatrix;
    vec4 clipPos = uViewProj * instModel * vec4(aPos * uLocalScale, 1.0);
    if (uOutlinePixels > 0.0) {
        mat3 nMat = transpose(inverse(mat3(instModel)));
        vec3 worldN = normalize(nMat * aNormal);
        vec4 clipN = uViewProj * vec4(worldN, 0.0);
        vec2 dir2 = clipN.xy;
        float len2 = length(dir2);
        if (len2 > 1e-5) {
            dir2 /= len2;
            vec2 ndcStep = (uOutlinePixels * 2.0) / max(uViewportSize, vec2(1.0));
            clipPos.xy += dir2 * ndcStep * clipPos.w;
        }
    }
    gl_Position = clipPos;
}
)";

constexpr const char* kOutlineFragmentShader = R"(
#version 330 core
uniform vec4 uColor;
out vec4 FragColor;
void main() {
    FragColor = uColor;
}
)";

constexpr const char* kGridVertexShader = R"(
#version 330 core
layout (location = 0) in vec2 aNdc;
uniform mat4 uInvViewProj;
out vec3 vNearPoint;
out vec3 vFarPoint;
vec3 UnprojectPoint(float x, float y, float z) {
    vec4 p = uInvViewProj * vec4(x, y, z, 1.0);
    return p.xyz / p.w;
}
void main() {
    vNearPoint = UnprojectPoint(aNdc.x, aNdc.y, -1.0);
    vFarPoint  = UnprojectPoint(aNdc.x, aNdc.y,  1.0);
    gl_Position = vec4(aNdc, 0.0, 1.0);
}
)";

constexpr const char* kGridFragmentShader = R"(
#version 330 core
in vec3 vNearPoint;
in vec3 vFarPoint;
uniform mat4 uViewProj;
uniform vec3 uCameraPos;
out vec4 FragColor;

float GridLine(vec2 coord, float scale, float lineWidth) {
    vec2 scaled = coord * scale;
    vec2 deriv = fwidth(scaled);
    vec2 grid = abs(fract(scaled - 0.5) - 0.5) / max(deriv * lineWidth, vec2(1e-5));
    float line = min(grid.x, grid.y);
    return 1.0 - min(line, 1.0);
}

void main() {
    float denom = vFarPoint.z - vNearPoint.z;
    if (abs(denom) < 1e-6) discard;
    float t = -vNearPoint.z / denom;
    if (t <= 0.0) discard;

    vec3 worldPos = vNearPoint + t * (vFarPoint - vNearPoint);
    vec4 clipPos = uViewProj * vec4(worldPos, 1.0);
    float ndcDepth = clipPos.z / clipPos.w;
    if (ndcDepth > 1.0 || ndcDepth < -1.0) discard;
    gl_FragDepth = ndcDepth * 0.5 + 0.5;

    float minor = GridLine(worldPos.xy, 1.0, 1.0);
    float major = GridLine(worldPos.xy, 0.2, 1.35);

    vec3 color = mix(vec3(0.25, 0.27, 0.32), vec3(0.38, 0.41, 0.48), major);
    float alpha = max(minor * 0.26, major * 0.52);

    vec2 axisDeriv = fwidth(worldPos.xy);
    float xAxisMask = 1.0 - min(abs(worldPos.y) / max(axisDeriv.y * 1.6, 1e-5), 1.0);
    float yAxisMask = 1.0 - min(abs(worldPos.x) / max(axisDeriv.x * 1.6, 1e-5), 1.0);

    if (xAxisMask > 0.0) {
        color = mix(color, vec3(0.86, 0.30, 0.32), xAxisMask);
        alpha = max(alpha, xAxisMask * 0.85);
    }
    if (yAxisMask > 0.0) {
        color = mix(color, vec3(0.32, 0.78, 0.36), yAxisMask);
        alpha = max(alpha, yAxisMask * 0.85);
    }

    float dist = length(worldPos.xy - uCameraPos.xy);
    float distFade = 1.0 - smoothstep(28.0, 110.0, dist);
    vec3 rayDir = normalize(vFarPoint - vNearPoint);
    float angleFade = smoothstep(0.02, 0.14, abs(rayDir.z));

    alpha *= distFade * angleFade;
    if (alpha <= 0.005) discard;

    FragColor = vec4(color, alpha);
}
)";

constexpr const char* kLineVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
uniform mat4 uViewProj;
uniform mat4 uModel;
void main() {
    gl_Position = uViewProj * uModel * vec4(aPos, 1.0);
}
)";

constexpr const char* kLineFragmentShader = R"(
#version 330 core
uniform vec4 uColor;
out vec4 FragColor;
void main() {
    FragColor = uColor;
}
)";

constexpr const char* kRainDepthVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
uniform mat4 uViewProj;
uniform mat4 uModel;
uniform float uLocalScale;
void main() {
    float s = (abs(uLocalScale) < 1e-4) ? 1.0 : uLocalScale;
    gl_Position = uViewProj * uModel * vec4(aPos * s, 1.0);
}
)";

constexpr const char* kRainInstancedDepthVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 2) in mat4 aInstanceMatrix;
uniform mat4 uViewProj;
uniform mat4 uModel;
uniform float uLocalScale;
void main() {
    float s = (abs(uLocalScale) < 1e-4) ? 1.0 : uLocalScale;
    gl_Position = uViewProj * (uModel * aInstanceMatrix) * vec4(aPos * s, 1.0);
}
)";

constexpr const char* kRainDepthFragmentShader = R"(
#version 330 core
void main() {}
)";

constexpr const char* kRainVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
uniform mat4 uViewProj;
uniform mat4 uRainViewProj;
uniform mat4 uInvRainViewProj;
uniform sampler2D uRainDepthTex;
uniform int uHasRainOcclusion;
uniform int uPlaceOnRoof;
out vec3 vWorldPos;
void main() {
    vec3 wp = aPos;
    if (uPlaceOnRoof == 1 && uHasRainOcclusion == 1) {
        vec4 rc = uRainViewProj * vec4(wp.xy, 0.0, 1.0);
        vec2 ruv = (rc.xy / max(rc.w, 1e-5)) * 0.5 + 0.5;
        if (ruv.x >= 0.0 && ruv.x <= 1.0 && ruv.y >= 0.0 && ruv.y <= 1.0) {
            float d = texture(uRainDepthTex, ruv).r;
            if (d < 0.999) {
                vec4 rw = uInvRainViewProj * vec4(ruv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
                rw /= max(rw.w, 1e-5);
                wp = vec3(rw.x, rw.y, rw.z + 0.03);
            }
        }
    }
    vWorldPos = wp;
    gl_Position = uViewProj * vec4(wp, 1.0);
}
)";

constexpr const char* kRainFragmentShader = R"(
#version 330 core
in vec3 vWorldPos;
uniform sampler2D uRainDepthTex;
uniform mat4 uRainViewProj;
uniform int uHasRainOcclusion;
uniform int uPlaceOnRoof;
uniform vec4 uColor;
out vec4 FragColor;
void main() {
    if (uPlaceOnRoof == 0 && uHasRainOcclusion == 1) {
        vec4 clip = uRainViewProj * vec4(vWorldPos, 1.0);
        vec3 uvd = (clip.xyz / max(clip.w, 1e-5)) * 0.5 + 0.5;
        if (uvd.x >= 0.0 && uvd.x <= 1.0 && uvd.y >= 0.0 && uvd.y <= 1.0 &&
            uvd.z >= 0.0 && uvd.z <= 1.0) {
            float occDepth = texture(uRainDepthTex, uvd.xy).r;
            if (uvd.z > occDepth + 0.0025) {
                discard;
            }
        }
    }
    FragColor = uColor;
}
)";

constexpr const char* kCursorVertexShader = R"(
#version 330 core
layout (location = 0) in vec2 aOffsetPx;
layout (location = 1) in vec4 aColor;
uniform mat4 uViewProj;
uniform vec3 uWorldPos;
uniform vec2 uViewportSize;
out vec4 vColor;
void main() {
    vec4 clipCenter = uViewProj * vec4(uWorldPos, 1.0);
    if (clipCenter.w <= 0.001) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        vColor = vec4(0.0);
        return;
    }
    vec2 ndcOffset = (aOffsetPx * 2.0) / max(uViewportSize, vec2(1.0));
    gl_Position = vec4(clipCenter.xy + ndcOffset * clipCenter.w, clipCenter.z, clipCenter.w);
    vColor = aColor;
}
)";

constexpr const char* kCursorFragmentShader = R"(
#version 330 core
in vec4 vColor;
uniform float uAlphaScale;
out vec4 FragColor;
void main() {
    FragColor = vec4(vColor.rgb, vColor.a * uAlphaScale);
}
)";

// PS2 Multi-Blade Curved Grass Clump Instanced Shader
constexpr const char* kGrassVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aBladeLocal; // Clump-local offset & normalized height [0..1]
layout (location = 1) in vec3 aInstancePos; // world base XYZ
layout (location = 2) in vec4 aInstanceParams; // x=height, y=width, z=yaw, w=tint

uniform mat4 uViewProj;
uniform vec3 uCameraPos;
uniform vec2 uGsResolution;
uniform int uOgreMode;
uniform float uTime;
uniform float uWindStrength;
uniform float uWindSpeed;

out float vHeightFrac;
out float vTint;
out float vFog;

void main() {
    float h = aInstanceParams.x;
    float w = aInstanceParams.y;
    float yaw = aInstanceParams.z;
    float c = cos(yaw);
    float s = sin(yaw);

    // Slight per-tuft scale variety from tint so clumps overlap naturally without uniform rows
    float clumpScale = 0.85 + 0.35 * aInstanceParams.w;
    vec3 scaled = vec3(aBladeLocal.x * w * 1.65 * clumpScale, aBladeLocal.y * w * 1.65 * clumpScale, aBladeLocal.z * h * clumpScale);
    vec3 rotP = vec3(c * scaled.x - s * scaled.y, s * scaled.x + c * scaled.y, scaled.z);

    // Classic PS2 vertex-animated grass sway (strongest at blade tip)
    float tipW = aBladeLocal.z * aBladeLocal.z;
    float phase = uTime * uWindSpeed + aInstancePos.x * 0.55 + aInstancePos.y * 0.42;
    vec2 sway = vec2(sin(phase), cos(phase * 0.73)) * (uWindStrength * 0.36 * tipW);
    vec3 worldPos = aInstancePos + rotP + vec3(sway.x, sway.y, 0.0);

    vHeightFrac = clamp(aBladeLocal.z, 0.0, 1.0);
    vTint = aInstanceParams.w;
    float dist = length(uCameraPos - worldPos);
    vFog = clamp((dist - 22.0) / 72.0, 0.0, 1.0);

    vec4 clip = uViewProj * vec4(worldPos, 1.0);
    if (uOgreMode == 1) {
        vec2 snapGrid = max(uGsResolution, vec2(320.0, 224.0)) * 0.5;
        vec2 ndc = clip.xy / clip.w;
        ndc = floor(ndc * snapGrid + 0.5) / snapGrid;
        clip.xy = ndc * clip.w;
    }
    gl_Position = clip;
}
)";

constexpr const char* kGrassFragmentShader = R"(
#version 330 core
in float vHeightFrac;
in float vTint;
in float vFog;

uniform vec3 uBaseColor;
uniform vec3 uTipColor;
uniform int uOgreMode;
uniform float uRainFog;

out vec4 FragColor;

float Bayer4x4(ivec2 p) {
    const int kBayer[16] = int[16](
         0,  8,  2, 10,
        12,  4, 14,  6,
         3, 11,  1,  9,
        15,  7, 13,  5
    );
    int idx = (p.y & 3) * 4 + (p.x & 3);
    return (float(kBayer[idx]) / 16.0) - 0.5;
}

void main() {
    float rootAo = mix(0.46, 1.04, sqrt(clamp(vHeightFrac, 0.0, 1.0)));
    vec3 col = mix(uBaseColor * (0.76 + 0.36 * vTint), uTipColor * (0.86 + 0.30 * vTint), pow(vHeightFrac, 0.85)) * rootAo;
    col *= (1.0 - uRainFog * 0.22);
    if (uOgreMode == 1) {
        vec3 fogCol = mix(vec3(0.065, 0.070, 0.095), vec3(0.16, 0.19, 0.24), clamp(uRainFog, 0.0, 1.0));
        col = mix(col, fogCol, vFog);
        float dither = Bayer4x4(ivec2(gl_FragCoord.xy)) * (1.0 / 31.0);
        col = clamp(col + dither, 0.0, 1.0);
        col = floor(col * 31.0 + 0.5) / 31.0;
    }
    FragColor = vec4(col, 1.0);
}
)";

constexpr const char* kOgreGodRayVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;

uniform mat4 uViewProj;
uniform mat4 uModel;

out vec3 vLocalPos;
out vec3 vLocalNormal;
out vec3 vWorldPos;

void main() {
    vLocalPos = aPos;
    vLocalNormal = aNormal;
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    gl_Position = uViewProj * wp;
}
)";

constexpr const char* kOgreGodRayFragmentShader = R"(
#version 330 core
in vec3 vLocalPos;
in vec3 vLocalNormal;
in vec3 vWorldPos;

uniform vec3 uCameraLocalPos;
uniform vec3 uHalfExtents;
uniform vec3 uLightDirLocal;
uniform vec3 uGodRayColor;
uniform float uIntensity;
uniform float uBeamDensity;
uniform float uEdgeSoftness;
uniform float uDustSpeed;
uniform float uTime;
uniform int uOgreMode;

out vec4 FragColor;

float Bayer4x4(ivec2 p) {
    const int kBayer[16] = int[16](
         0,  8,  2, 10,
        12,  4, 14,  6,
         3, 11,  1,  9,
        15,  7, 13,  5
    );
    int idx = (p.y & 3) * 4 + (p.x & 3);
    return (float(kBayer[idx]) / 16.0) - 0.5;
}

float Hash12(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

void main() {
    vec3 rayDir = normalize(uLightDirLocal);
    vec3 viewDir = normalize(uCameraLocalPos - vLocalPos);
    float facing = abs(dot(normalize(vLocalNormal), viewDir));
    // Smooth grazing fade eliminates planar card popping (classic PS2 light-shaft trick)
    float planeFade = smoothstep(0.05, 0.55, facing);

    // Soft 3D volume feathering so box faces dissolve seamlessly
    vec3 margin = max(vec3(uEdgeSoftness), vec3(0.06));
    vec3 edge3 = smoothstep(vec3(0.0), margin, 1.0 - abs(vLocalPos));
    float boxFade = edge3.x * edge3.y * edge3.z;

    // Project onto plane perpendicular to light shaft vector in world meters
    vec3 worldPt = vLocalPos * max(uHalfExtents, vec3(0.25));
    vec3 rayScaled = normalize(rayDir * max(uHalfExtents, vec3(0.25)));
    float alongBeam = dot(vLocalPos, rayDir); // +1 toward light source, -1 away
    float beamHeightFade = smoothstep(-1.05, 0.72, alongBeam) * mix(0.45, 1.0, (alongBeam * 0.5 + 0.5));

    // Build orthonormal basis perpendicular to rayScaled
    vec3 upHint = (abs(rayScaled.z) < 0.90) ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangentA = normalize(cross(upHint, rayScaled));
    vec3 tangentB = normalize(cross(rayScaled, tangentA));
    float u = dot(worldPt, tangentA);
    float v = dot(worldPt, tangentB);

    // Multi-frequency PS2 cathedral/window light-shaft flutes
    float drift = uTime * (0.22 + 0.35 * uDustSpeed);
    float flute1 = 0.5 + 0.5 * sin(u * 2.4 + v * 1.15 + drift * 0.55);
    float flute2 = 0.5 + 0.5 * sin(u * 5.2 - v * 3.7 - drift * 0.40 + 1.3);
    float flute3 = 0.5 + 0.5 * cos(length(vec2(u * 1.3, v * 1.3)) * 3.1 + u * 1.8);
    float shafts = mix(0.32, 1.0, pow(flute1 * 0.55 + flute2 * 0.30 + flute3 * 0.15, 0.9 + uBeamDensity * 1.7));

    // Subtle drifting PS2 dust motes suspended in the shaft
    float dustCoord = alongBeam * 5.0 + uTime * max(uDustSpeed, 0.05) * 0.85;
    float dCell = Hash12(floor(vec2(u * 4.5 + dustCoord * 0.3, v * 4.5 - dustCoord * 0.45)));
    float dustMote = smoothstep(0.92, 0.995, dCell) * (0.5 + 0.5 * sin(uTime * 3.5 + dCell * 28.0));

    float density = boxFade * planeFade * beamHeightFade * (shafts + dustMote * 0.45 * uDustSpeed);
    vec3 shaftRgb = uGodRayColor * (0.78 + 0.35 * flute1 + 0.35 * dustMote) * uIntensity;
    float alpha = clamp(density * uIntensity * 0.165, 0.0, 0.55);

    if (uOgreMode == 1) {
        float dither = Bayer4x4(ivec2(gl_FragCoord.xy)) * (1.0 / 31.0);
        shaftRgb = clamp(shaftRgb + vec3(dither * 0.65), 0.0, 2.5);
    }
    FragColor = vec4(shaftRgb * alpha, alpha);
}
)";

struct VertexPN {
    float x, y, z;
    float nx, ny, nz;
};

struct CursorVertex {
    float ox, oy;
    float r, g, b, a;
};

void PushTriangle(
    std::vector<VertexPN>& out,
    const glm::vec3& a, const glm::vec3& na,
    const glm::vec3& b, const glm::vec3& nb,
    const glm::vec3& c, const glm::vec3& nc
) {
    out.push_back({a.x, a.y, a.z, na.x, na.y, na.z});
    out.push_back({b.x, b.y, b.z, nb.x, nb.y, nb.z});
    out.push_back({c.x, c.y, c.z, nc.x, nc.y, nc.z});
}

void UploadMeshPN(const std::vector<VertexPN>& verts, GLuint& vao, GLuint& vbo, GLsizei& count) {
    count = static_cast<GLsizei>(verts.size());
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(VertexPN)), verts.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(VertexPN), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(VertexPN), reinterpret_cast<void*>(3 * sizeof(float)));
    glBindVertexArray(0);
}

} // namespace

Renderer::~Renderer() {
    Shutdown();
}

bool Renderer::Initialize() {
    if (!litShader_.CompileFromSource(kLitVertexShader, kLitFragmentShader)) return false;
    if (!instancedLitShader_.CompileFromSource(kInstancedLitVertexShader, kLitFragmentShader)) return false;
    if (!ogreLitShader_.CompileFromSource(kOgreLitVertexShader, kOgreLitFragmentShader)) return false;
    if (!ogreInstancedLitShader_.CompileFromSource(kOgreInstancedLitVertexShader, kOgreLitFragmentShader)) return false;
    if (!ogreFurShader_.CompileFromSource(kOgreFurVertexShader, kOgreFurFragmentShader)) return false;
    if (!ogreGodRayShader_.CompileFromSource(kOgreGodRayVertexShader, kOgreGodRayFragmentShader)) return false;
    if (!ogreSkyShader_.CompileFromSource(kOgreSkyVertexShader, kOgreSkyFragmentShader)) return false;
    if (!ogreBloomShader_.CompileFromSource(kOgreCrtVertexShader, kOgreBloomFragmentShader)) return false;
    if (!ogreCrtShader_.CompileFromSource(kOgreCrtVertexShader, kOgreCrtFragmentShader)) return false;
    if (!outlineShader_.CompileFromSource(kOutlineVertexShader, kOutlineFragmentShader)) return false;
    if (!instancedOutlineShader_.CompileFromSource(kInstancedOutlineVertexShader, kOutlineFragmentShader)) return false;
    if (!gridShader_.CompileFromSource(kGridVertexShader, kGridFragmentShader)) return false;
    if (!lineShader_.CompileFromSource(kLineVertexShader, kLineFragmentShader)) return false;
    if (!cursorShader_.CompileFromSource(kCursorVertexShader, kCursorFragmentShader)) return false;
    if (!grassShader_.CompileFromSource(kGrassVertexShader, kGrassFragmentShader)) return false;
    if (!rainDepthShader_.CompileFromSource(kRainDepthVertexShader, kRainDepthFragmentShader)) return false;
    if (!rainInstancedDepthShader_.CompileFromSource(kRainInstancedDepthVertexShader, kRainDepthFragmentShader)) return false;
    if (!rainShader_.CompileFromSource(kRainVertexShader, kRainFragmentShader)) return false;

    // 512x512 Directional Rain Occlusion Depth Map FBO (blocks rain inside houses / under roofs)
    glGenFramebuffers(1, &rainDepthFbo_);
    glGenTextures(1, &rainDepthTex_);
    glBindTexture(GL_TEXTURE_2D, rainDepthTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, 512, 512, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const float borderWhite[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, borderWhite);
    glBindFramebuffer(GL_FRAMEBUFFER, rainDepthFbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, rainDepthTex_, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenBuffers(1, &instanceVbo_);
    glGenVertexArrays(1, &grassVao_);
    glGenBuffers(1, &grassVbo_);
    glGenBuffers(1, &grassInstVbo_);
    {
        // Five curved splayed grass blades forming one lush organic PS2 grass clump (15 triangles = 45 verts)
        std::vector<glm::vec3> bladeVerts;
        bladeVerts.reserve(45);
        struct BladeSpec {
            float ox, oy, ang, wScale, hScale, bend;
        };
        const BladeSpec specs[5] = {
            { 0.00f,  0.00f, 0.15f, 0.42f, 1.05f, 0.20f},
            { 0.55f,  0.30f, 1.05f, 0.38f, 0.90f, 0.34f},
            {-0.52f,  0.35f, 2.25f, 0.36f, 0.85f, 0.32f},
            {-0.40f, -0.52f, 3.65f, 0.40f, 0.95f, 0.36f},
            { 0.48f, -0.42f, 5.20f, 0.35f, 0.78f, 0.30f}
        };
        for (const auto& sp : specs) {
            const float ca = std::cos(sp.ang);
            const float sa = std::sin(sp.ang);
            const glm::vec2 right(ca * sp.wScale, sa * sp.wScale);
            const glm::vec2 fwd(-sa, ca);
            const glm::vec2 baseC(sp.ox, sp.oy);
            const glm::vec3 bL(baseC - right, 0.0f);
            const glm::vec3 bR(baseC + right, 0.0f);
            const glm::vec2 midC = baseC + fwd * (sp.bend * 0.42f);
            const glm::vec3 mL(midC - right * 0.62f, sp.hScale * 0.54f);
            const glm::vec3 mR(midC + right * 0.62f, sp.hScale * 0.54f);
            const glm::vec2 tipC = baseC + fwd * (sp.bend * 1.15f);
            const glm::vec3 tip(tipC, sp.hScale);
            bladeVerts.push_back(bL); bladeVerts.push_back(bR); bladeVerts.push_back(mR);
            bladeVerts.push_back(bL); bladeVerts.push_back(mR); bladeVerts.push_back(mL);
            bladeVerts.push_back(mL); bladeVerts.push_back(mR); bladeVerts.push_back(tip);
        }
        glBindVertexArray(grassVao_);
        glBindBuffer(GL_ARRAY_BUFFER, grassVbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(bladeVerts.size() * sizeof(glm::vec3)), bladeVerts.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), nullptr);
        glBindVertexArray(0);
    }
    glGenVertexArrays(1, &rainVao_);
    glGenBuffers(1, &rainVbo_);
    glBindVertexArray(rainVao_);
    glBindBuffer(GL_ARRAY_BUFFER, rainVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), nullptr);
    glBindVertexArray(0);

    glGenVertexArrays(1, &brushVao_);
    glGenBuffers(1, &brushVbo_);
    glBindVertexArray(brushVao_);
    glBindBuffer(GL_ARRAY_BUFFER, brushVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), nullptr);
    glBindVertexArray(0);

    CreateUnitMeshes();
    CreateGridGeometry();
    CreateAxisGeometry();
    CreateCursorGeometry();
    CreateLightGizmoGeometry();
    return true;
}

void Renderer::ClearDynamicAssets() {
    auto delMap = [](std::unordered_map<uint32_t, MeshBuffer>& map) {
        for (auto& [id, m] : map) {
            if (m.vao) glDeleteVertexArrays(1, &m.vao);
            if (m.vbo) glDeleteBuffers(1, &m.vbo);
        }
        map.clear();
    };
    delMap(dynamicMeshes_);
    delMap(dynamicCurves_);
    delMap(characterRestMeshes_);
    for (auto& [id, m] : multiSlotMeshes_) {
        if (m.vao) glDeleteVertexArrays(1, &m.vao);
        if (m.vbo) glDeleteBuffers(1, &m.vbo);
        if (m.ebo) glDeleteBuffers(1, &m.ebo);
    }
    multiSlotMeshes_.clear();
}

void Renderer::ClearBakedLighting() {
    for (auto& [id, b] : bakedBuffers_) {
        if (b.vbo) glDeleteBuffers(1, &b.vbo);
    }
    bakedBuffers_.clear();
}

void Renderer::UploadBakedLighting(uint32_t objectId, const std::vector<glm::vec3>& bakedColors) {
    if (bakedColors.empty()) return;
    auto& buf = bakedBuffers_[objectId];
    const GLsizei newCount = static_cast<GLsizei>(bakedColors.size());
    const bool allocNew = (!buf.vbo || buf.vertexCount != newCount);
    if (!buf.vbo) {
        glGenBuffers(1, &buf.vbo);
    }
    buf.vertexCount = newCount;
    glBindBuffer(GL_ARRAY_BUFFER, buf.vbo);
    if (allocNew) {
        glBufferData(
            GL_ARRAY_BUFFER,
            static_cast<GLsizeiptr>(bakedColors.size() * sizeof(glm::vec3)),
            bakedColors.data(),
            GL_DYNAMIC_DRAW
        );
    } else {
        glBufferSubData(
            GL_ARRAY_BUFFER,
            0,
            static_cast<GLsizeiptr>(bakedColors.size() * sizeof(glm::vec3)),
            bakedColors.data()
        );
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

bool Renderer::HasBakedLighting(uint32_t objectId) const {
    auto it = bakedBuffers_.find(objectId);
    return it != bakedBuffers_.end() && it->second.vbo != 0;
}

void Renderer::DestroyOgreFramebuffer() {
    if (ogreFbo_) { glDeleteFramebuffers(1, &ogreFbo_); ogreFbo_ = 0; }
    if (ogreColorTex_) { glDeleteTextures(1, &ogreColorTex_); ogreColorTex_ = 0; }
    if (ogreDepthStencilRbo_) { glDeleteRenderbuffers(1, &ogreDepthStencilRbo_); ogreDepthStencilRbo_ = 0; }
    if (ogreBloomFbo_) { glDeleteFramebuffers(1, &ogreBloomFbo_); ogreBloomFbo_ = 0; }
    if (ogreBloomTex_) { glDeleteTextures(1, &ogreBloomTex_); ogreBloomTex_ = 0; }
    if (ogreHistoryTex_) { glDeleteTextures(1, &ogreHistoryTex_); ogreHistoryTex_ = 0; }
    hasPrevOgreViewProj_ = false;
    ogreFbWidth_ = 0;
    ogreFbHeight_ = 0;
}

void Renderer::EnsureOgreFramebuffer(int targetWidth, int targetHeight) {
    if (targetWidth == ogreFbWidth_ && targetHeight == ogreFbHeight_ && ogreFbo_ != 0) {
        return;
    }

    DestroyOgreFramebuffer();
    ogreFbWidth_ = targetWidth;
    ogreFbHeight_ = targetHeight;

    glGenFramebuffers(1, &ogreFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, ogreFbo_);

    glGenTextures(1, &ogreColorTex_);
    glBindTexture(GL_TEXTURE_2D, ogreColorTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, targetWidth, targetHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ogreColorTex_, 0);

    glGenRenderbuffers(1, &ogreDepthStencilRbo_);
    glBindRenderbuffer(GL_RENDERBUFFER, ogreDepthStencilRbo_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, targetWidth, targetHeight);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, ogreDepthStencilRbo_);

    // Quarter-res PS2 Bloom FBO
    const int bw = std::max(targetWidth / 4, 64);
    const int bh = std::max(targetHeight / 4, 64);
    glGenFramebuffers(1, &ogreBloomFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, ogreBloomFbo_);
    glGenTextures(1, &ogreBloomTex_);
    glBindTexture(GL_TEXTURE_2D, ogreBloomTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, bw, bh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ogreBloomTex_, 0);

    // PS2 Accumulation History Texture for directional motion blur
    glGenTextures(1, &ogreHistoryTex_);
    glBindTexture(GL_TEXTURE_2D, ogreHistoryTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, targetWidth, targetHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Renderer::UploadSceneAssets(const Scene& scene) {
    ClearDynamicAssets();
    ClearBakedLighting();

    for (const auto& asset : scene.meshAssets) {
        if (!asset.vertices.empty()) {
            MeshBuffer buf;
            buf.vertexCount = static_cast<GLsizei>(asset.vertices.size());
            glGenVertexArrays(1, &buf.vao);
            glGenBuffers(1, &buf.vbo);
            glBindVertexArray(buf.vao);
            glBindBuffer(GL_ARRAY_BUFFER, buf.vbo);
            glBufferData(
                GL_ARRAY_BUFFER,
                static_cast<GLsizeiptr>(asset.vertices.size() * sizeof(MeshVertex)),
                asset.vertices.data(),
                GL_STATIC_DRAW
            );
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(0));
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(3 * sizeof(float)));
            glBindVertexArray(0);
            dynamicMeshes_[asset.id] = buf;
        }

        if (!asset.curveSegments.empty()) {
            MeshBuffer buf;
            buf.vertexCount = static_cast<GLsizei>(asset.curveSegments.size());
            glGenVertexArrays(1, &buf.vao);
            glGenBuffers(1, &buf.vbo);
            glBindVertexArray(buf.vao);
            glBindBuffer(GL_ARRAY_BUFFER, buf.vbo);
            glBufferData(
                GL_ARRAY_BUFFER,
                static_cast<GLsizeiptr>(asset.curveSegments.size() * sizeof(glm::vec3)),
                asset.curveSegments.data(),
                GL_STATIC_DRAW
            );
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), nullptr);
            glBindVertexArray(0);
            dynamicCurves_[asset.id] = buf;
        }
    }

    for (const auto& ch : scene.characterAssets) {
        if (ch.bindVertices.empty()) continue;
        std::vector<SkinnedRenderVertex> restVerts;
        if (ch.submeshes.empty()) {
            restVerts.resize(ch.bindVertices.size());
            for (size_t i = 0; i < ch.bindVertices.size(); ++i) {
                restVerts[i] = {ch.bindVertices[i].position, ch.bindVertices[i].normal, ch.bindVertices[i].color, ch.bindVertices[i].uv};
            }
        } else {
            for (const auto& sm : ch.submeshes) {
                if (!sm.visible) continue;
                const size_t start = sm.vertexStart;
                const size_t end = std::min(start + sm.vertexCount, ch.bindVertices.size());
                for (size_t i = start; i < end; ++i) {
                    restVerts.push_back({ch.bindVertices[i].position, ch.bindVertices[i].normal, ch.bindVertices[i].color, ch.bindVertices[i].uv});
                }
            }
        }
        if (restVerts.empty()) continue;
        MeshBuffer buf;
        buf.vertexCount = static_cast<GLsizei>(restVerts.size());
        glGenVertexArrays(1, &buf.vao);
        glGenBuffers(1, &buf.vbo);
        glBindVertexArray(buf.vao);
        glBindBuffer(GL_ARRAY_BUFFER, buf.vbo);
        glBufferData(
            GL_ARRAY_BUFFER,
            static_cast<GLsizeiptr>(restVerts.size() * sizeof(SkinnedRenderVertex)),
            restVerts.data(),
            GL_STATIC_DRAW
        );
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SkinnedRenderVertex), reinterpret_cast<void*>(0));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SkinnedRenderVertex), reinterpret_cast<void*>(3 * sizeof(float)));
        glEnableVertexAttribArray(5);
        glVertexAttribPointer(5, 3, GL_FLOAT, GL_FALSE, sizeof(SkinnedRenderVertex), reinterpret_cast<void*>(6 * sizeof(float)));
        glEnableVertexAttribArray(7);
        glVertexAttribPointer(7, 2, GL_FLOAT, GL_FALSE, sizeof(SkinnedRenderVertex), reinterpret_cast<void*>(9 * sizeof(float)));
        glBindVertexArray(0);
        characterRestMeshes_[ch.id] = buf;
    }
}

void Renderer::Shutdown() {
    ClearDynamicAssets();
    ClearBakedLighting();
    DestroyOgreFramebuffer();
    if (rainDepthFbo_) { glDeleteFramebuffers(1, &rainDepthFbo_); rainDepthFbo_ = 0; }
    if (rainDepthTex_) { glDeleteTextures(1, &rainDepthTex_); rainDepthTex_ = 0; }
    rainOcclusionReady_ = false;
    if (instanceVbo_) { glDeleteBuffers(1, &instanceVbo_); instanceVbo_ = 0; }
    auto delMesh = [](MeshBuffer& m) {
        if (m.vao) { glDeleteVertexArrays(1, &m.vao); m.vao = 0; }
        if (m.vbo) { glDeleteBuffers(1, &m.vbo); m.vbo = 0; }
        m.vertexCount = 0;
    };
    auto delVao = [](GLuint& vao) {
        if (vao) { glDeleteVertexArrays(1, &vao); vao = 0; }
    };
    auto delVbo = [](GLuint& vbo) {
        if (vbo) { glDeleteBuffers(1, &vbo); vbo = 0; }
    };

    delMesh(unitBox_);
    delMesh(unitSphere_);
    delMesh(unitCylinder_);
    delMesh(unitBarrel_);
    delMesh(unitHemisphere_);
    delMesh(godRaySlices_);
    delMesh(deformedSoftMesh_);
    delMesh(deformedCharMesh_);
    delMesh(deformedFluidMesh_);
    delMesh(bogeChunkMesh_);

    delVao(grassVao_); delVbo(grassVbo_); delVbo(grassInstVbo_);
    delVao(rainVao_); delVbo(rainVbo_);
    delVao(brushVao_); delVbo(brushVbo_);
    delVao(gridVao_); delVbo(gridVbo_);
    delVao(axisVao_); delVbo(axisVbo_);
    delVao(guideVao_); delVbo(guideVbo_);
    delVao(lightGizmoVao_); delVbo(lightGizmoVbo_);
    delVao(wireBoxVao_); delVbo(wireBoxVbo_);
    delVao(assignOverlayVao_); delVbo(assignOverlayVbo_);
    delVao(cursorRingVao_); delVbo(cursorRingVbo_);
    delVao(cursorCrossVao_); delVbo(cursorCrossVbo_);
}

void Renderer::CreateUnitMeshes() {
    {
        constexpr float h = 1.0f;
        const std::vector<VertexPN> box = {
            {-h,-h, h, 0,0,1}, { h,-h, h, 0,0,1}, { h, h, h, 0,0,1},
            {-h,-h, h, 0,0,1}, { h, h, h, 0,0,1}, {-h, h, h, 0,0,1},
            {-h, h,-h, 0,0,-1},{ h, h,-h, 0,0,-1},{ h,-h,-h, 0,0,-1},
            {-h, h,-h, 0,0,-1},{ h,-h,-h, 0,0,-1},{-h,-h,-h, 0,0,-1},
            { h,-h,-h, 1,0,0}, { h, h,-h, 1,0,0}, { h, h, h, 1,0,0},
            { h,-h,-h, 1,0,0}, { h, h, h, 1,0,0}, { h,-h, h, 1,0,0},
            {-h, h,-h,-1,0,0}, {-h,-h,-h,-1,0,0}, {-h,-h, h,-1,0,0},
            {-h, h,-h,-1,0,0}, {-h,-h, h,-1,0,0}, {-h, h, h,-1,0,0},
            { h, h,-h, 0,1,0}, {-h, h,-h, 0,1,0}, {-h, h, h, 0,1,0},
            { h, h,-h, 0,1,0}, {-h, h, h, 0,1,0}, { h, h, h, 0,1,0},
            {-h,-h,-h, 0,-1,0},{ h,-h,-h, 0,-1,0},{ h,-h, h, 0,-1,0},
            {-h,-h,-h, 0,-1,0},{ h,-h, h, 0,-1,0},{-h,-h, h, 0,-1,0},
        };
        UploadMeshPN(box, unitBox_.vao, unitBox_.vbo, unitBox_.vertexCount);
    }
    // PS2 Multi-Slice Volumetric GodRay Box Proxy (X, Y, Z overlapping slabs inside [-1, +1]^3)
    {
        std::vector<VertexPN> slices;
        auto addX = [&](float x) {
            PushTriangle(slices, {x,-1,-1},{1,0,0}, {x, 1,-1},{1,0,0}, {x, 1, 1},{1,0,0});
            PushTriangle(slices, {x,-1,-1},{1,0,0}, {x, 1, 1},{1,0,0}, {x,-1, 1},{1,0,0});
        };
        auto addY = [&](float y) {
            PushTriangle(slices, {-1,y,-1},{0,1,0}, { 1,y,-1},{0,1,0}, { 1,y, 1},{0,1,0});
            PushTriangle(slices, {-1,y,-1},{0,1,0}, { 1,y, 1},{0,1,0}, {-1,y, 1},{0,1,0});
        };
        auto addZ = [&](float z) {
            PushTriangle(slices, {-1,-1,z},{0,0,1}, { 1,-1,z},{0,0,1}, { 1, 1,z},{0,0,1});
            PushTriangle(slices, {-1,-1,z},{0,0,1}, { 1, 1,z},{0,0,1}, {-1, 1,z},{0,0,1});
        };
        constexpr int kSliceXY = 14;
        for (int i = 0; i < kSliceXY; ++i) {
            const float t = -0.90f + 1.80f * (static_cast<float>(i) / static_cast<float>(kSliceXY - 1));
            addX(t);
            addY(t);
        }
        constexpr int kSliceZ = 10;
        for (int i = 0; i < kSliceZ; ++i) {
            const float t = -0.88f + 1.76f * (static_cast<float>(i) / static_cast<float>(kSliceZ - 1));
            addZ(t);
        }
        UploadMeshPN(slices, godRaySlices_.vao, godRaySlices_.vbo, godRaySlices_.vertexCount);
    }
    {
        constexpr int kSlices = 28, kStacks = 16;
        std::vector<VertexPN> sphere;
        for (int i = 0; i < kStacks; ++i) {
            const float phi0 = -kPi * 0.5f + kPi * static_cast<float>(i) / kStacks;
            const float phi1 = -kPi * 0.5f + kPi * static_cast<float>(i + 1) / kStacks;
            for (int j = 0; j < kSlices; ++j) {
                const float theta0 = kTwoPi * static_cast<float>(j) / kSlices;
                const float theta1 = kTwoPi * static_cast<float>(j + 1) / kSlices;
                auto pt = [](float phi, float theta) {
                    const float cp = std::cos(phi);
                    return glm::vec3(cp * std::cos(theta), cp * std::sin(theta), std::sin(phi));
                };
                const glm::vec3 p00 = pt(phi0, theta0), p10 = pt(phi0, theta1);
                const glm::vec3 p11 = pt(phi1, theta1), p01 = pt(phi1, theta0);
                PushTriangle(sphere, p00, p00, p10, p10, p11, p11);
                PushTriangle(sphere, p00, p00, p11, p11, p01, p01);
            }
        }
        UploadMeshPN(sphere, unitSphere_.vao, unitSphere_.vbo, unitSphere_.vertexCount);
    }
    {
        constexpr int kSlices = 28;
        std::vector<VertexPN> barrel, cylinder;
        for (int j = 0; j < kSlices; ++j) {
            const float a0 = kTwoPi * static_cast<float>(j) / kSlices;
            const float a1 = kTwoPi * static_cast<float>(j + 1) / kSlices;
            const glm::vec3 n0(std::cos(a0), std::sin(a0), 0.0f);
            const glm::vec3 n1(std::cos(a1), std::sin(a1), 0.0f);
            const glm::vec3 b0(n0.x, n0.y, -1.0f), b1(n1.x, n1.y, -1.0f);
            const glm::vec3 t0(n0.x, n0.y,  1.0f), t1(n1.x, n1.y,  1.0f);
            PushTriangle(barrel, b0, n0, b1, n1, t1, n1);
            PushTriangle(barrel, b0, n0, t1, n1, t0, n0);
            PushTriangle(cylinder, b0, n0, b1, n1, t1, n1);
            PushTriangle(cylinder, b0, n0, t1, n1, t0, n0);
            PushTriangle(cylinder, {0,0,1}, {0,0,1}, t0, {0,0,1}, t1, {0,0,1});
            PushTriangle(cylinder, {0,0,-1}, {0,0,-1}, b1, {0,0,-1}, b0, {0,0,-1});
        }
        UploadMeshPN(barrel, unitBarrel_.vao, unitBarrel_.vbo, unitBarrel_.vertexCount);
        UploadMeshPN(cylinder, unitCylinder_.vao, unitCylinder_.vbo, unitCylinder_.vertexCount);
    }
    {
        constexpr int kSlices = 28, kStacks = 8;
        std::vector<VertexPN> hemi;
        for (int i = 0; i < kStacks; ++i) {
            const float phi0 = (kPi * 0.5f) * static_cast<float>(i) / kStacks;
            const float phi1 = (kPi * 0.5f) * static_cast<float>(i + 1) / kStacks;
            for (int j = 0; j < kSlices; ++j) {
                const float theta0 = kTwoPi * static_cast<float>(j) / kSlices;
                const float theta1 = kTwoPi * static_cast<float>(j + 1) / kSlices;
                auto pt = [](float phi, float theta) {
                    const float cp = std::cos(phi);
                    return glm::vec3(cp * std::cos(theta), cp * std::sin(theta), std::sin(phi));
                };
                const glm::vec3 p00 = pt(phi0, theta0), p10 = pt(phi0, theta1);
                const glm::vec3 p11 = pt(phi1, theta1), p01 = pt(phi1, theta0);
                PushTriangle(hemi, p00, p00, p10, p10, p11, p11);
                PushTriangle(hemi, p00, p00, p11, p11, p01, p01);
            }
        }
        UploadMeshPN(hemi, unitHemisphere_.vao, unitHemisphere_.vbo, unitHemisphere_.vertexCount);
    }
}

void Renderer::CreateGridGeometry() {
    const float quad[] = {-1.0f,-1.0f, 1.0f,-1.0f, 1.0f,1.0f, -1.0f,-1.0f, 1.0f,1.0f, -1.0f,1.0f};
    glGenVertexArrays(1, &gridVao_);
    glGenBuffers(1, &gridVbo_);
    glBindVertexArray(gridVao_);
    glBindBuffer(GL_ARRAY_BUFFER, gridVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    glBindVertexArray(0);
}

void Renderer::CreateAxisGeometry() {
    const float zLine[] = {0.0f, 0.0f, -30.0f, 0.0f, 0.0f, 30.0f};
    glGenVertexArrays(1, &axisVao_);
    glGenBuffers(1, &axisVbo_);
    glBindVertexArray(axisVao_);
    glBindBuffer(GL_ARRAY_BUFFER, axisVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(zLine), zLine, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    glBindVertexArray(0);

    glGenVertexArrays(1, &guideVao_);
    glGenBuffers(1, &guideVbo_);
    glBindVertexArray(guideVao_);
    glBindBuffer(GL_ARRAY_BUFFER, guideVbo_);
    glBufferData(GL_ARRAY_BUFFER, 6 * sizeof(float), zLine, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    glBindVertexArray(0);
}

void Renderer::CreateLightGizmoGeometry() {
    std::vector<glm::vec3> lines;
    // Direction shaft along -Z (local light direction) + arrowhead + horizontal ring
    lines.push_back({0.0f, 0.0f, 0.0f}); lines.push_back({0.0f, 0.0f, -1.15f});
    lines.push_back({0.0f, 0.0f, -1.15f}); lines.push_back({ 0.16f, 0.0f, -0.88f});
    lines.push_back({0.0f, 0.0f, -1.15f}); lines.push_back({-0.16f, 0.0f, -0.88f});
    lines.push_back({0.0f, 0.0f, -1.15f}); lines.push_back({0.0f,  0.16f, -0.88f});
    lines.push_back({0.0f, 0.0f, -1.15f}); lines.push_back({0.0f, -0.16f, -0.88f});

    constexpr int kSegs = 20;
    constexpr float kRingR = 0.28f;
    for (int i = 0; i < kSegs; ++i) {
        const float a0 = kTwoPi * static_cast<float>(i) / kSegs;
        const float a1 = kTwoPi * static_cast<float>(i + 1) / kSegs;
        lines.push_back({std::cos(a0) * kRingR, std::sin(a0) * kRingR, 0.0f});
        lines.push_back({std::cos(a1) * kRingR, std::sin(a1) * kRingR, 0.0f});
    }
    lightGizmoVertexCount_ = static_cast<GLsizei>(lines.size());
    glGenVertexArrays(1, &lightGizmoVao_);
    glGenBuffers(1, &lightGizmoVbo_);
    glBindVertexArray(lightGizmoVao_);
    glBindBuffer(GL_ARRAY_BUFFER, lightGizmoVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(lines.size() * sizeof(glm::vec3)), lines.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), nullptr);
    glBindVertexArray(0);

    // Wireframe unit box [-1..1]^3 (12 edges = 24 vertices) for Trigger Volumes
    const float wireBox[] = {
        -1,-1,-1,  1,-1,-1,   1,-1,-1,  1, 1,-1,   1, 1,-1, -1, 1,-1,  -1, 1,-1, -1,-1,-1,
        -1,-1, 1,  1,-1, 1,   1,-1, 1,  1, 1, 1,   1, 1, 1, -1, 1, 1,  -1, 1, 1, -1,-1, 1,
        -1,-1,-1, -1,-1, 1,   1,-1,-1,  1,-1, 1,   1, 1,-1,  1, 1, 1,  -1, 1,-1, -1, 1, 1,
    };
    glGenVertexArrays(1, &wireBoxVao_);
    glGenBuffers(1, &wireBoxVbo_);
    glBindVertexArray(wireBoxVao_);
    glBindBuffer(GL_ARRAY_BUFFER, wireBoxVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(wireBox), wireBox, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    glBindVertexArray(0);
}

void Renderer::CreateCursorGeometry() {
    std::vector<CursorVertex> ringVerts;
    constexpr int kSegments = 24;
    constexpr float kRadius = 11.0f;
    for (int i = 0; i < kSegments; ++i) {
        const float a0 = (static_cast<float>(i) / kSegments) * kTwoPi;
        const float a1 = (static_cast<float>(i + 1) / kSegments) * kTwoPi;
        const bool isRed = (i % 2 == 0);
        const float r = isRed ? 0.92f : 0.96f;
        const float g = isRed ? 0.24f : 0.96f;
        const float b = isRed ? 0.24f : 0.96f;
        ringVerts.push_back({std::cos(a0) * kRadius, std::sin(a0) * kRadius, r, g, b, 1.0f});
        ringVerts.push_back({std::cos(a1) * kRadius, std::sin(a1) * kRadius, r, g, b, 1.0f});
    }
    cursorRingVertexCount_ = static_cast<GLsizei>(ringVerts.size());
    glGenVertexArrays(1, &cursorRingVao_);
    glGenBuffers(1, &cursorRingVbo_);
    glBindVertexArray(cursorRingVao_);
    glBindBuffer(GL_ARRAY_BUFFER, cursorRingVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(ringVerts.size() * sizeof(CursorVertex)), ringVerts.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(CursorVertex), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(CursorVertex), reinterpret_cast<void*>(2 * sizeof(float)));
    glBindVertexArray(0);

    constexpr float kInner = 4.0f, kOuter = 17.0f;
    const std::vector<CursorVertex> crossVerts = {
        {-kOuter, 0.0f, 0.92f, 0.93f, 0.96f, 0.95f}, {-kInner, 0.0f, 0.92f, 0.93f, 0.96f, 0.95f},
        { kInner, 0.0f, 0.92f, 0.93f, 0.96f, 0.95f}, { kOuter, 0.0f, 0.92f, 0.93f, 0.96f, 0.95f},
        {0.0f, -kOuter, 0.92f, 0.93f, 0.96f, 0.95f}, {0.0f, -kInner, 0.92f, 0.93f, 0.96f, 0.95f},
        {0.0f,  kInner, 0.92f, 0.93f, 0.96f, 0.95f}, {0.0f,  kOuter, 0.92f, 0.93f, 0.96f, 0.95f},
    };
    cursorCrossVertexCount_ = static_cast<GLsizei>(crossVerts.size());
    glGenVertexArrays(1, &cursorCrossVao_);
    glGenBuffers(1, &cursorCrossVbo_);
    glBindVertexArray(cursorCrossVao_);
    glBindBuffer(GL_ARRAY_BUFFER, cursorCrossVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(crossVerts.size() * sizeof(CursorVertex)), crossVerts.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(CursorVertex), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(CursorVertex), reinterpret_cast<void*>(2 * sizeof(float)));
    glBindVertexArray(0);
}

void Renderer::UploadLightsToShader(const Shader& shader, const Scene& scene) {
    int count = 0;
    for (const auto& obj : scene.objects) {
        if (obj.shape != ShapeType::Light || count >= kMaxLights) continue;
        char nameBuf[32];
        const glm::vec3 dir = glm::normalize(obj.rotation * glm::vec3(0.0f, 0.0f, -1.0f));
        const float spotCosOuter = std::cos(glm::radians(obj.light.spotAngleDeg * 0.5f));

        std::snprintf(nameBuf, sizeof(nameBuf), "uLightPos[%d]", count);
        shader.SetVec3(nameBuf, obj.position);
        std::snprintf(nameBuf, sizeof(nameBuf), "uLightDir[%d]", count);
        shader.SetVec3(nameBuf, dir);
        std::snprintf(nameBuf, sizeof(nameBuf), "uLightColor[%d]", count);
        shader.SetVec3(nameBuf, obj.light.color);
        std::snprintf(nameBuf, sizeof(nameBuf), "uLightParams[%d]", count);
        shader.SetVec4(nameBuf, glm::vec4(
            static_cast<float>(obj.light.type),
            obj.light.intensity,
            obj.light.rangeMeters,
            spotCosOuter
        ));
        ++count;
    }
    shader.SetInt("uLightCount", count);
}

void Renderer::DrawSceneObjectGeometry(
    const Shader& shader,
    const glm::mat4& viewProj,
    const SceneObject& obj,
    float outlinePaddingMeters,
    GLuint bakedVbo
) {
    const glm::mat4 baseTransform =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation) *
        glm::scale(glm::mat4(1.0f), obj.scale);

    shader.SetMat4("uViewProj", viewProj);

    auto drawMesh = [&](const MeshBuffer& mesh, const glm::mat4& model) {
        shader.SetMat4("uModel", model);
        glBindVertexArray(mesh.vao);
        if (bakedVbo != 0) {
            glBindBuffer(GL_ARRAY_BUFFER, bakedVbo);
            glEnableVertexAttribArray(6);
            glVertexAttribPointer(6, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), nullptr);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
        }
        glDrawArrays(GL_TRIANGLES, 0, mesh.vertexCount);
        if (bakedVbo != 0) {
            glDisableVertexAttribArray(6);
        }
    };

    if (!obj.softBodyDeformedVertices.empty()) {
        if (deformedSoftMesh_.vao == 0) {
            glGenVertexArrays(1, &deformedSoftMesh_.vao);
            glGenBuffers(1, &deformedSoftMesh_.vbo);
            glBindVertexArray(deformedSoftMesh_.vao);
            glBindBuffer(GL_ARRAY_BUFFER, deformedSoftMesh_.vbo);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(0));
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(3 * sizeof(float)));
        } else {
            glBindVertexArray(deformedSoftMesh_.vao);
            glBindBuffer(GL_ARRAY_BUFFER, deformedSoftMesh_.vbo);
        }
        glBufferData(
            GL_ARRAY_BUFFER,
            static_cast<GLsizeiptr>(obj.softBodyDeformedVertices.size() * sizeof(MeshVertex)),
            obj.softBodyDeformedVertices.data(),
            GL_DYNAMIC_DRAW
        );
        deformedSoftMesh_.vertexCount = static_cast<GLsizei>(obj.softBodyDeformedVertices.size());
        const float padScale = outlinePaddingMeters > 0.0f ? 1.035f : 1.0f;
        const glm::mat4 sbModel =
            glm::translate(glm::mat4(1.0f), obj.position) *
            glm::scale(glm::mat4(1.0f), glm::vec3(padScale));
        drawMesh(deformedSoftMesh_, sbModel);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindVertexArray(0);
        return;
    }

    switch (obj.shape) {
    case ShapeType::Box:
    case ShapeType::GodRay: {
        const glm::vec3 scale = obj.halfExtents + glm::vec3(outlinePaddingMeters);
        drawMesh(unitBox_, glm::scale(baseTransform, scale));
        break;
    }
    case ShapeType::Trigger: {
        if (obj.meshAssetId != 0) {
            auto it = dynamicMeshes_.find(obj.meshAssetId);
            if (it != dynamicMeshes_.end() && it->second.vertexCount > 0) {
                const float padScale = outlinePaddingMeters > 0.0f ? 1.035f : 1.0f;
                drawMesh(it->second, glm::scale(baseTransform, glm::vec3(padScale)));
                break;
            }
        }
        const glm::vec3 scale = obj.halfExtents + glm::vec3(outlinePaddingMeters);
        drawMesh(unitBox_, glm::scale(baseTransform, scale));
        break;
    }
    case ShapeType::Sphere: {
        const float r = obj.halfExtents.x + outlinePaddingMeters;
        drawMesh(unitSphere_, glm::scale(baseTransform, glm::vec3(r)));
        break;
    }
    case ShapeType::Cylinder: {
        const float r = obj.halfExtents.x + outlinePaddingMeters;
        const float hh = obj.halfExtents.z + outlinePaddingMeters;
        drawMesh(unitCylinder_, glm::scale(baseTransform, glm::vec3(r, r, hh)));
        break;
    }
    case ShapeType::Capsule: {
        const float r = obj.halfExtents.x + outlinePaddingMeters;
        const float hh = obj.halfExtents.z;
        drawMesh(unitBarrel_, glm::scale(baseTransform, glm::vec3(r, r, hh)));
        const glm::mat4 topCap = glm::scale(glm::translate(baseTransform, glm::vec3(0.0f, 0.0f, hh)), glm::vec3(r));
        drawMesh(unitHemisphere_, topCap);
        const glm::mat4 flipX = glm::rotate(glm::mat4(1.0f), kPi, glm::vec3(1.0f, 0.0f, 0.0f));
        const glm::mat4 botCap = glm::scale(glm::translate(baseTransform, glm::vec3(0.0f, 0.0f, -hh)) * flipX, glm::vec3(r));
        drawMesh(unitHemisphere_, botCap);
        break;
    }
    case ShapeType::Mesh: {
        uint32_t assetId = obj.meshAssetId;
        if (const MeshFrame* mf = obj.FindMeshFrame(obj.evaluatedFrame)) {
            assetId = mf->meshAssetId;
        }
        auto it = dynamicMeshes_.find(assetId);
        if (it != dynamicMeshes_.end() && it->second.vertexCount > 0) {
            const float padScale = outlinePaddingMeters > 0.0f ? 1.035f : 1.0f;
            drawMesh(it->second, glm::scale(baseTransform, glm::vec3(padScale)));
        }
        break;
    }
    case ShapeType::Light: {
        const float r = 0.16f + outlinePaddingMeters;
        drawMesh(unitSphere_, glm::scale(baseTransform, glm::vec3(r)));
        break;
    }
    case ShapeType::Audio: {
        const float r = 0.22f + outlinePaddingMeters;
        drawMesh(unitSphere_, glm::scale(baseTransform, glm::vec3(r)));
        break;
    }
    case ShapeType::Character:
    case ShapeType::Npc: {
        const float padScale = outlinePaddingMeters > 0.0f ? 1.03f : 1.0f;
        const glm::mat4 cModel = glm::scale(baseTransform, glm::vec3(padScale));
        if (!obj.skinnedCharacterVertices.empty()) {
            if (deformedCharMesh_.vao == 0) {
                glGenVertexArrays(1, &deformedCharMesh_.vao);
                glGenBuffers(1, &deformedCharMesh_.vbo);
                glBindVertexArray(deformedCharMesh_.vao);
                glBindBuffer(GL_ARRAY_BUFFER, deformedCharMesh_.vbo);
                glEnableVertexAttribArray(0);
                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SkinnedRenderVertex), reinterpret_cast<void*>(0));
                glEnableVertexAttribArray(1);
                glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SkinnedRenderVertex), reinterpret_cast<void*>(3 * sizeof(float)));
                glEnableVertexAttribArray(5);
                glVertexAttribPointer(5, 3, GL_FLOAT, GL_FALSE, sizeof(SkinnedRenderVertex), reinterpret_cast<void*>(6 * sizeof(float)));
                glEnableVertexAttribArray(7);
                glVertexAttribPointer(7, 2, GL_FLOAT, GL_FALSE, sizeof(SkinnedRenderVertex), reinterpret_cast<void*>(9 * sizeof(float)));
            } else {
                glBindVertexArray(deformedCharMesh_.vao);
                glBindBuffer(GL_ARRAY_BUFFER, deformedCharMesh_.vbo);
            }
            glBufferData(
                GL_ARRAY_BUFFER,
                static_cast<GLsizeiptr>(obj.skinnedCharacterVertices.size() * sizeof(SkinnedRenderVertex)),
                obj.skinnedCharacterVertices.data(),
                GL_DYNAMIC_DRAW
            );
            deformedCharMesh_.vertexCount = static_cast<GLsizei>(obj.skinnedCharacterVertices.size());
            drawMesh(deformedCharMesh_, cModel);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
        } else {
            auto cit = characterRestMeshes_.find(obj.characterAssetId);
            if (cit != characterRestMeshes_.end() && cit->second.vertexCount > 0) {
                drawMesh(cit->second, cModel);
            } else {
                drawMesh(unitBox_, glm::scale(glm::translate(cModel, glm::vec3(0.0f, 0.0f, 0.9f)), glm::vec3(0.32f, 0.25f, 0.9f)));
            }
        }
        break;
    }
    case ShapeType::Curve:
    case ShapeType::Empty:
        break;
    }

    glBindVertexArray(0);
}

const Renderer::MultiSlotMeshBuffer* Renderer::EnsureMultiSlotMesh(const Scene& scene, const SceneObject& obj) {
    uint32_t effectiveAssetId = obj.meshAssetId;
    if (const MeshFrame* mf = obj.FindMeshFrame(obj.evaluatedFrame)) {
        effectiveAssetId = mf->meshAssetId;
    }

    auto existing = multiSlotMeshes_.find(obj.id);
    if (existing != multiSlotMeshes_.end()) {
        const MultiSlotMeshBuffer& buf = existing->second;
        if (buf.builtRevision == obj.faceSlotsRevision &&
            buf.builtMeshAssetId == effectiveAssetId &&
            buf.builtShape == obj.shape &&
            glm::all(glm::lessThan(glm::abs(buf.builtHalfExtents - obj.halfExtents), glm::vec3(1e-4f)))) {
            return &buf;
        }
    }

    std::vector<MeshVertex> tris;
    BuildObjectLocalTriangles(scene, obj, tris);
    if (tris.size() < 3) {
        return nullptr;
    }

    const size_t triCount = tris.size() / 3;
    std::vector<uint32_t> bucketIndices[9];
    for (size_t t = 0; t < triCount; ++t) {
        uint8_t s = (t < obj.faceMaterialSlots.size()) ? obj.faceMaterialSlots[t] : 0;
        if (s >= 9) s = 0;
        const uint32_t base = static_cast<uint32_t>(t * 3);
        bucketIndices[s].push_back(base + 0);
        bucketIndices[s].push_back(base + 1);
        bucketIndices[s].push_back(base + 2);
    }

    MultiSlotMeshBuffer& buf = multiSlotMeshes_[obj.id];
    if (buf.vao == 0) {
        glGenVertexArrays(1, &buf.vao);
        glGenBuffers(1, &buf.vbo);
        glGenBuffers(1, &buf.ebo);
    }

    std::vector<uint32_t> packedIndices;
    packedIndices.reserve(tris.size());
    buf.ranges.clear();
    for (uint8_t s = 0; s < 9; ++s) {
        if (bucketIndices[s].empty()) continue;
        MultiSlotRange r{};
        r.slotIdx = s;
        r.indexOffsetBytes = packedIndices.size() * sizeof(uint32_t);
        r.indexCount = static_cast<GLsizei>(bucketIndices[s].size());
        packedIndices.insert(packedIndices.end(), bucketIndices[s].begin(), bucketIndices[s].end());
        buf.ranges.push_back(r);
    }

    glBindVertexArray(buf.vao);
    glBindBuffer(GL_ARRAY_BUFFER, buf.vbo);
    glBufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(tris.size() * sizeof(MeshVertex)),
        tris.data(),
        GL_STATIC_DRAW
    );
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buf.ebo);
    glBufferData(
        GL_ELEMENT_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(packedIndices.size() * sizeof(uint32_t)),
        packedIndices.data(),
        GL_STATIC_DRAW
    );
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(3 * sizeof(float)));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    buf.builtRevision = obj.faceSlotsRevision;
    buf.builtMeshAssetId = effectiveAssetId;
    buf.builtShape = obj.shape;
    buf.builtHalfExtents = obj.halfExtents;
    return &buf;
}

void Renderer::DrawMaterialAssignerOverlay(
    const glm::mat4& viewProj,
    const Scene& scene,
    const SceneObject& obj,
    const TransformGuideOverlay& guide
) {
    std::vector<MeshVertex> tris;
    BuildObjectLocalTriangles(scene, obj, tris);
    if (tris.size() < 3) return;

    if (assignOverlayVao_ == 0) {
        glGenVertexArrays(1, &assignOverlayVao_);
        glGenBuffers(1, &assignOverlayVbo_);
        glBindVertexArray(assignOverlayVao_);
        glBindBuffer(GL_ARRAY_BUFFER, assignOverlayVbo_);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), nullptr);
        glBindVertexArray(0);
    }

    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation) *
        glm::scale(glm::mat4(1.0f), obj.scale);

    const size_t triCount = tris.size() / 3;
    std::vector<glm::vec3> selVerts;
    std::vector<glm::vec3> hoverVerts;
    std::vector<glm::vec3> slotRimVerts;
    selVerts.reserve(256);

    for (size_t t = 0; t < triCount; ++t) {
        const glm::vec3& p0 = tris[t * 3 + 0].position;
        const glm::vec3& p1 = tris[t * 3 + 1].position;
        const glm::vec3& p2 = tris[t * 3 + 2].position;
        const bool isSel = (t < guide.materialAssignSelectedFaces.size() && guide.materialAssignSelectedFaces[t] != 0);
        const bool isHov = (guide.materialAssignHoverFace >= 0 && static_cast<size_t>(guide.materialAssignHoverFace) == t);
        if (isSel) {
            selVerts.push_back(p0);
            selVerts.push_back(p1);
            selVerts.push_back(p2);
        } else if (isHov) {
            hoverVerts.push_back(p0);
            hoverVerts.push_back(p1);
            hoverVerts.push_back(p2);
        } else if (t < obj.faceMaterialSlots.size() && obj.faceMaterialSlots[t] > 0) {
            // Subtle slot tint indicator on assigned faces
            slotRimVerts.push_back(p0);
            slotRimVerts.push_back(p1);
            slotRimVerts.push_back(p1);
            slotRimVerts.push_back(p2);
            slotRimVerts.push_back(p2);
            slotRimVerts.push_back(p0);
        }
    }

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);

    // 1) Crisp subtle wireframe edges across the isolated object
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    glEnable(GL_POLYGON_OFFSET_LINE);
    glPolygonOffset(-1.2f, -1.2f);
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetMat4("uModel", model);
    lineShader_.SetVec4("uColor", glm::vec4(0.78f, 0.88f, 1.0f, 0.28f));
    DrawSceneObjectGeometry(lineShader_, viewProj, obj, 0.0f, 0);
    glDisable(GL_POLYGON_OFFSET_LINE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

    // 2) Hover face highlight (before selection so orange selected wins on top)
    if (!hoverVerts.empty()) {
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-2.0f, -2.0f);
        lineShader_.Bind();
        lineShader_.SetMat4("uViewProj", viewProj);
        lineShader_.SetMat4("uModel", model);
        lineShader_.SetVec4("uColor", glm::vec4(0.32f, 0.88f, 1.0f, 0.30f));
        glBindVertexArray(assignOverlayVao_);
        glBindBuffer(GL_ARRAY_BUFFER, assignOverlayVbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(hoverVerts.size() * sizeof(glm::vec3)), hoverVerts.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(hoverVerts.size()));
        glDisable(GL_POLYGON_OFFSET_FILL);
    }

    // 3) Selected faces highlight (Blender orange)
    if (!selVerts.empty()) {
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-2.4f, -2.4f);
        lineShader_.Bind();
        lineShader_.SetMat4("uViewProj", viewProj);
        lineShader_.SetMat4("uModel", model);
        lineShader_.SetVec4("uColor", glm::vec4(1.0f, 0.56f, 0.14f, 0.44f));
        glBindVertexArray(assignOverlayVao_);
        glBindBuffer(GL_ARRAY_BUFFER, assignOverlayVbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(selVerts.size() * sizeof(glm::vec3)), selVerts.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(selVerts.size()));
        glDisable(GL_POLYGON_OFFSET_FILL);
    }

    // 4) Non-zero slot wireframe accent so assigned multi-material boundaries are visible in Q mode
    if (!slotRimVerts.empty()) {
        lineShader_.Bind();
        lineShader_.SetMat4("uViewProj", viewProj);
        lineShader_.SetMat4("uModel", model);
        lineShader_.SetVec4("uColor", glm::vec4(0.42f, 0.96f, 0.58f, 0.52f));
        glBindVertexArray(assignOverlayVao_);
        glBindBuffer(GL_ARRAY_BUFFER, assignOverlayVbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(slotRimVerts.size() * sizeof(glm::vec3)), slotRimVerts.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(slotRimVerts.size()));
    }

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDepthMask(GL_TRUE);
}

void Renderer::DrawBogeChunks(
    const Shader& shader,
    const glm::mat4& viewProj,
    const SceneObject& obj,
    const glm::vec3& exteriorColor,
    const FrustumPlanes* cullingFrustum,
    float cullingMarginMeters
) {
    if (obj.boge.renderChunks.empty()) return;

    std::vector<MeshVertex> solidExtVerts;
    std::vector<MeshVertex> solidIntVerts;
    struct FadingChunkBatch {
        float opacity = 1.0f;
        std::vector<MeshVertex> extVerts;
        std::vector<MeshVertex> intVerts;
    };
    std::vector<FadingChunkBatch> fadingBatches;

    for (const auto& rc : obj.boge.renderChunks) {
        if (rc.vertices.size() < 3 || rc.opacity <= 0.005f) continue;
        if (cullingFrustum) {
            const glm::vec3 cw = glm::vec3(rc.worldTransform * glm::vec4(rc.centroid, 1.0f));
            if (!IsSphereInFrustum(*cullingFrustum, cw, std::max(rc.boundRadius, 1.25f) + cullingMarginMeters)) {
                continue;
            }
        }
        const glm::mat3 nMat = glm::transpose(glm::inverse(glm::mat3(rc.worldTransform)));
        const size_t triCount = rc.vertices.size() / 3;
        const bool isFading = (rc.opacity < 0.995f);
        if (isFading) {
            fadingBatches.emplace_back();
            fadingBatches.back().opacity = rc.opacity;
        }
        auto& extDst = isFading ? fadingBatches.back().extVerts : solidExtVerts;
        auto& intDst = isFading ? fadingBatches.back().intVerts : solidIntVerts;

        for (size_t t = 0; t < triCount; ++t) {
            const bool isInt = (t < rc.isInteriorTri.size() && rc.isInteriorTri[t] != 0);
            auto& dst = isInt ? intDst : extDst;
            for (int k = 0; k < 3; ++k) {
                const MeshVertex& sv = rc.vertices[t * 3 + k];
                MeshVertex wv;
                wv.position = glm::vec3(rc.worldTransform * glm::vec4(sv.position, 1.0f));
                wv.normal = glm::normalize(nMat * sv.normal);
                if (!std::isfinite(wv.normal.x)) wv.normal = glm::vec3(0.0f, 0.0f, 1.0f);
                dst.push_back(wv);
            }
        }
    }

    if (solidExtVerts.empty() && solidIntVerts.empty() && fadingBatches.empty()) return;

    if (bogeChunkMesh_.vao == 0) {
        glGenVertexArrays(1, &bogeChunkMesh_.vao);
        glGenBuffers(1, &bogeChunkMesh_.vbo);
        glBindVertexArray(bogeChunkMesh_.vao);
        glBindBuffer(GL_ARRAY_BUFFER, bogeChunkMesh_.vbo);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(0));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(3 * sizeof(float)));
    } else {
        glBindVertexArray(bogeChunkMesh_.vao);
        glBindBuffer(GL_ARRAY_BUFFER, bogeChunkMesh_.vbo);
    }

    shader.SetMat4("uViewProj", viewProj);
    shader.SetMat4("uModel", glm::mat4(1.0f));

    if (!solidExtVerts.empty() || !solidIntVerts.empty()) {
        shader.SetFloat("uAlpha", 1.0f);
        shader.SetInt("uAlphaMode", 0);
        if (!solidExtVerts.empty()) {
            shader.SetVec3("uBaseColor", exteriorColor);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(solidExtVerts.size() * sizeof(MeshVertex)), solidExtVerts.data(), GL_DYNAMIC_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(solidExtVerts.size()));
        }
        if (!solidIntVerts.empty()) {
            shader.SetVec3("uBaseColor", obj.boge.interiorColor);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(solidIntVerts.size() * sizeof(MeshVertex)), solidIntVerts.data(), GL_DYNAMIC_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(solidIntVerts.size()));
        }
    }

    if (!fadingBatches.empty()) {
        // Depth-prepass + GL_LEQUAL alpha blend ensures overlapping interior fracture faces fade organically without bleed-through
        for (const auto& fb : fadingBatches) {
            shader.SetFloat("uAlpha", fb.opacity);
            shader.SetInt("uAlphaMode", 2);

            glDisable(GL_BLEND);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glDepthMask(GL_TRUE);
            glDepthFunc(GL_LESS);
            if (!fb.extVerts.empty()) {
                glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(fb.extVerts.size() * sizeof(MeshVertex)), fb.extVerts.data(), GL_DYNAMIC_DRAW);
                glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(fb.extVerts.size()));
            }
            if (!fb.intVerts.empty()) {
                glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(fb.intVerts.size() * sizeof(MeshVertex)), fb.intVerts.data(), GL_DYNAMIC_DRAW);
                glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(fb.intVerts.size()));
            }

            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glDepthMask(GL_FALSE);
            glDepthFunc(GL_LEQUAL);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            if (!fb.extVerts.empty()) {
                shader.SetVec3("uBaseColor", exteriorColor);
                glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(fb.extVerts.size() * sizeof(MeshVertex)), fb.extVerts.data(), GL_DYNAMIC_DRAW);
                glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(fb.extVerts.size()));
            }
            if (!fb.intVerts.empty()) {
                shader.SetVec3("uBaseColor", obj.boge.interiorColor);
                glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(fb.intVerts.size() * sizeof(MeshVertex)), fb.intVerts.data(), GL_DYNAMIC_DRAW);
                glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(fb.intVerts.size()));
            }
        }
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        shader.SetFloat("uAlpha", 1.0f);
        shader.SetInt("uAlphaMode", 0);
    }

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

FrustumPlanes Renderer::ExtractFrustumPlanes(const glm::mat4& vp) {
    // GLM is column-major: vp[col][row]
    const glm::vec4 row0(vp[0][0], vp[1][0], vp[2][0], vp[3][0]);
    const glm::vec4 row1(vp[0][1], vp[1][1], vp[2][1], vp[3][1]);
    const glm::vec4 row2(vp[0][2], vp[1][2], vp[2][2], vp[3][2]);
    const glm::vec4 row3(vp[0][3], vp[1][3], vp[2][3], vp[3][3]);

    FrustumPlanes fp;
    fp.planes[0] = row3 + row0; // Left
    fp.planes[1] = row3 - row0; // Right
    fp.planes[2] = row3 + row1; // Bottom
    fp.planes[3] = row3 - row1; // Top
    fp.planes[4] = row3 + row2; // Near
    fp.planes[5] = row3 - row2; // Far

    for (auto& p : fp.planes) {
        const float len = glm::length(glm::vec3(p));
        if (len > 1e-6f) {
            p /= len;
        }
    }
    return fp;
}

bool Renderer::IsSphereInFrustum(const FrustumPlanes& frustum, const glm::vec3& worldCenter, float radiusWithMargin) {
    for (const auto& p : frustum.planes) {
        const float dist = p.x * worldCenter.x + p.y * worldCenter.y + p.z * worldCenter.z + p.w;
        if (dist < -radiusWithMargin) {
            return false;
        }
    }
    return true;
}

void Renderer::ComputeObjectWorldBounds(const Scene& scene, const SceneObject& obj, glm::vec3& outCenter, float& outRadius) {
    const glm::vec3 absScale = glm::abs(obj.scale);
    if (obj.boge.enabled && obj.boge.runtimeFractured && !obj.boge.renderChunks.empty()) {
        glm::vec3 bMin(1e9f), bMax(-1e9f);
        for (const auto& rc : obj.boge.renderChunks) {
            for (const auto& v : rc.vertices) {
                const glm::vec3 wp = glm::vec3(rc.worldTransform * glm::vec4(v.position, 1.0f));
                bMin = glm::min(bMin, wp);
                bMax = glm::max(bMax, wp);
            }
        }
        if (bMin.x <= bMax.x) {
            outCenter = (bMin + bMax) * 0.5f;
            outRadius = std::max(glm::length((bMax - bMin) * 0.5f), 0.5f);
            return;
        }
    }

    switch (obj.shape) {
    case ShapeType::Box:
    case ShapeType::Trigger:
        outCenter = obj.position;
        outRadius = glm::length(glm::abs(obj.halfExtents) * absScale);
        return;
    case ShapeType::Sphere:
        outCenter = obj.position;
        outRadius = std::abs(obj.halfExtents.x) * std::max({absScale.x, absScale.y, absScale.z});
        return;
    case ShapeType::Capsule:
    case ShapeType::Cylinder: {
        const float r = std::abs(obj.halfExtents.x) * std::max(absScale.x, absScale.y);
        const float hh = std::abs(obj.halfExtents.z) * absScale.z;
        outCenter = obj.position;
        outRadius = std::sqrt(r * r + (hh + r) * (hh + r));
        return;
    }
    case ShapeType::Mesh: {
        if (!obj.softBodyDeformedVertices.empty()) {
            glm::vec3 bMin(1e9f), bMax(-1e9f);
            for (const auto& v : obj.softBodyDeformedVertices) {
                bMin = glm::min(bMin, v.position);
                bMax = glm::max(bMax, v.position);
            }
            const glm::vec3 localC = (bMin + bMax) * 0.5f;
            outCenter = obj.position + localC;
            outRadius = glm::length((bMax - bMin) * 0.5f);
            return;
        }
        uint32_t assetId = obj.meshAssetId;
        if (const MeshFrame* mf = obj.FindMeshFrame(obj.evaluatedFrame)) {
            assetId = mf->meshAssetId;
        }
        if (const MeshAsset* asset = scene.FindMeshAsset(assetId)) {
            const glm::vec3 localC = (asset->boundsMin + asset->boundsMax) * 0.5f * obj.scale;
            const glm::vec3 localH = (asset->boundsMax - asset->boundsMin) * 0.5f * absScale;
            outCenter = obj.position + obj.rotation * localC;
            outRadius = glm::length(localH);
            return;
        }
        break;
    }
    case ShapeType::Character:
    case ShapeType::Npc:
        outCenter = obj.position + glm::vec3(0.0f, 0.0f, 1.0f);
        outRadius = 2.0f;
        return;
    case ShapeType::GodRay:
        outCenter = obj.position;
        outRadius = glm::length(obj.halfExtents * glm::max(absScale, glm::vec3(0.05f)));
        return;
    default:
        break;
    }
    outCenter = obj.position;
    outRadius = 2.0f;
}

void Renderer::DrawInstancedMesh(
    const Shader& shader,
    const glm::mat4& viewProj,
    const Scene& scene,
    const SceneObject& obj,
    const InstanceFrame& frame,
    float outlineScaleFactor,
    const FrustumPlanes* cullingFrustum,
    float cullingMarginMeters
) {
    if (frame.transforms.empty()) return;
    auto it = dynamicMeshes_.find(frame.prototypeAssetId);
    if (it == dynamicMeshes_.end() || it->second.vertexCount == 0) return;

    const glm::mat4 baseTransform =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation) *
        glm::scale(glm::mat4(1.0f), obj.scale);

    const std::vector<glm::mat4>* matsToDraw = &frame.transforms;
    if (cullingFrustum != nullptr) {
        glm::vec3 protoCenter(0.0f);
        float protoRadius = 1.0f;
        if (const MeshAsset* protoAsset = scene.FindMeshAsset(frame.prototypeAssetId)) {
            protoCenter = (protoAsset->boundsMin + protoAsset->boundsMax) * 0.5f;
            protoRadius = glm::length((protoAsset->boundsMax - protoAsset->boundsMin) * 0.5f);
        }

        visibleInstancesScratch_.clear();
        visibleInstancesScratch_.reserve(frame.transforms.size());
        for (const glm::mat4& rawMat : frame.transforms) {
            const glm::mat4 worldMat = baseTransform * rawMat;
            const glm::vec3 worldCenter = glm::vec3(worldMat * glm::vec4(protoCenter, 1.0f));
            const float sx = glm::length(glm::vec3(worldMat[0]));
            const float sy = glm::length(glm::vec3(worldMat[1]));
            const float sz = glm::length(glm::vec3(worldMat[2]));
            const float maxScale = std::max({sx, sy, sz, 0.01f});
            const float effRadius = protoRadius * maxScale + cullingMarginMeters;
            if (IsSphereInFrustum(*cullingFrustum, worldCenter, effRadius)) {
                visibleInstancesScratch_.push_back(rawMat);
            } else {
                ++lastCulledCount_;
            }
        }
        if (visibleInstancesScratch_.empty()) {
            return;
        }
        lastDrawnCount_ += static_cast<int>(visibleInstancesScratch_.size());
        matsToDraw = &visibleInstancesScratch_;
    } else {
        lastDrawnCount_ += static_cast<int>(frame.transforms.size());
    }

    shader.SetMat4("uViewProj", viewProj);
    shader.SetMat4("uModel", baseTransform);
    shader.SetFloat("uLocalScale", outlineScaleFactor);

    glBindVertexArray(it->second.vao);
    glBindBuffer(GL_ARRAY_BUFFER, instanceVbo_);
    glBufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(matsToDraw->size() * sizeof(glm::mat4)),
        matsToDraw->data(),
        GL_DYNAMIC_DRAW
    );

    for (GLuint col = 0; col < 4; ++col) {
        const GLuint loc = 2 + col;
        glEnableVertexAttribArray(loc);
        glVertexAttribPointer(
            loc, 4, GL_FLOAT, GL_FALSE, sizeof(glm::mat4),
            reinterpret_cast<void*>(static_cast<size_t>(col) * sizeof(glm::vec4))
        );
        glVertexAttribDivisor(loc, 1);
    }

    glDrawArraysInstanced(GL_TRIANGLES, 0, it->second.vertexCount, static_cast<GLsizei>(matsToDraw->size()));

    for (GLuint col = 0; col < 4; ++col) {
        const GLuint loc = 2 + col;
        glVertexAttribDivisor(loc, 0);
        glDisableVertexAttribArray(loc);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

void Renderer::DrawCurveObject(const glm::mat4& viewProj, const SceneObject& obj, bool selected) {
    auto it = dynamicCurves_.find(obj.meshAssetId);
    if (it == dynamicCurves_.end() || it->second.vertexCount == 0) return;

    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation) *
        glm::scale(glm::mat4(1.0f), obj.scale);

    glLineWidth(selected ? 3.0f : 2.0f);
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetMat4("uModel", model);
    lineShader_.SetVec4("uColor", selected ? glm::vec4(1.0f, 0.62f, 0.20f, 1.0f) : glm::vec4(0.95f, 0.78f, 0.35f, 0.95f));

    glBindVertexArray(it->second.vao);
    glDrawArrays(GL_LINES, 0, it->second.vertexCount);
    glBindVertexArray(0);
    glLineWidth(1.0f);
}

void Renderer::DrawLightGizmo(const glm::mat4& viewProj, const SceneObject& obj, bool selected) {
    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation);

    glLineWidth(selected ? 2.4f : 1.5f);
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetMat4("uModel", model);
    const glm::vec4 col = selected
        ? glm::vec4(1.0f, 0.70f, 0.24f, 0.95f)
        : glm::vec4(obj.light.color, 0.78f);
    lineShader_.SetVec4("uColor", col);

    glBindVertexArray(lightGizmoVao_);
    // Point light draws only the ring; directional lights draw shaft+arrow+ring
    const GLsizei first = (obj.light.type == LightType::Point) ? 10 : 0;
    glDrawArrays(GL_LINES, first, lightGizmoVertexCount_ - first);
    glBindVertexArray(0);
    glLineWidth(1.0f);
}

void Renderer::DrawTriggerVolume(const glm::mat4& viewProj, const SceneObject& obj, bool selected) {
    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation) *
        glm::scale(glm::mat4(1.0f), obj.scale * obj.halfExtents);

    const bool activeOverlap = (obj.trigger.activeOverlapCount > 0);
    glm::vec3 idleCol(0.24f, 0.92f, 0.56f);
    if (obj.trigger.action == TriggerActionType::WaterSwimVolume) {
        idleCol = glm::vec3(0.16f, 0.78f, 0.98f);
    } else if (obj.trigger.action == TriggerActionType::WallTouchIK) {
        idleCol = glm::vec3(0.76f, 0.42f, 1.0f);
    } else if (obj.trigger.action == TriggerActionType::InteractCharacter) {
        idleCol = glm::vec3(0.98f, 0.84f, 0.25f);
    }
    const glm::vec3 wireRgb = selected
        ? glm::vec3(1.0f, 0.70f, 0.22f)
        : (activeOverlap ? glm::vec3(0.95f, 0.85f, 0.22f) : idleCol);

    // Faint translucent tint inside the trigger volume
    glDepthMask(GL_FALSE);
    outlineShader_.Bind();
    outlineShader_.SetVec4("uColor", glm::vec4(wireRgb, activeOverlap ? 0.22f : 0.10f));
    DrawSceneObjectGeometry(outlineShader_, viewProj, obj, 0.0f, 0);
    glDepthMask(GL_TRUE);

    // Crisp wireframe outline (copies proxy mesh geometry when meshAssetId != 0, else box)
    glLineWidth(selected ? 2.8f : 1.8f);
    if (obj.meshAssetId != 0) {
        auto it = dynamicMeshes_.find(obj.meshAssetId);
        if (it != dynamicMeshes_.end() && it->second.vertexCount > 0) {
            glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
            lineShader_.Bind();
            lineShader_.SetVec4("uColor", glm::vec4(wireRgb, 0.95f));
            DrawSceneObjectGeometry(lineShader_, viewProj, obj, 0.0f, 0);
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
            glLineWidth(1.0f);
            return;
        }
    }
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetMat4("uModel", model);
    lineShader_.SetVec4("uColor", glm::vec4(wireRgb, 0.95f));
    glBindVertexArray(wireBoxVao_);
    glDrawArrays(GL_LINES, 0, 24);
    glBindVertexArray(0);
    glLineWidth(1.0f);
}

void Renderer::DrawGodRayGizmo(const glm::mat4& viewProj, const SceneObject& obj, bool selected) {
    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation) *
        glm::scale(glm::mat4(1.0f), obj.scale * obj.halfExtents);
    const glm::vec3 col = selected ? glm::vec3(1.0f, 0.72f, 0.22f) : glm::min(obj.godRay.color * 0.95f + glm::vec3(0.12f), glm::vec3(1.0f));
    glLineWidth(selected ? 2.6f : 1.5f);
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetMat4("uModel", model);
    lineShader_.SetVec4("uColor", glm::vec4(col, selected ? 0.95f : 0.68f));
    glBindVertexArray(wireBoxVao_);
    glDrawArrays(GL_LINES, 0, 24);
    glBindVertexArray(0);
    glLineWidth(1.0f);
}

void Renderer::DrawGodRayVolume(
    const glm::mat4& viewProj,
    const glm::vec3& camPos,
    bool ogreMode,
    const Scene& scene,
    const SceneObject& obj,
    float elapsedSeconds
) {
    if (godRaySlices_.vertexCount <= 0 || obj.godRay.intensity <= 0.005f) return;

    const glm::vec3 worldHalf = glm::max(obj.halfExtents * glm::abs(obj.scale), glm::vec3(0.15f));
    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(glm::normalize(obj.rotation)) *
        glm::scale(glm::mat4(1.0f), worldHalf);
    const glm::mat4 invModel = glm::inverse(model);
    const glm::vec3 camLocal = glm::vec3(invModel * glm::vec4(camPos, 1.0f));

    // Determine primary sun/directional ray vector in world space
    const float pitchR = glm::radians(std::clamp(obj.godRay.beamPitchDeg, 5.0f, 89.0f));
    const float yawR = glm::radians(obj.godRay.beamYawDeg);
    glm::vec3 lightOriginDirWorld(
        std::cos(pitchR) * std::cos(yawR),
        std::cos(pitchR) * std::sin(yawR),
        std::sin(pitchR)
    );
    if (obj.godRay.alignToSunLight) {
        const SceneObject* bestSun = nullptr;
        const SceneObject* bestAnyLight = nullptr;
        for (const auto& l : scene.objects) {
            if (l.shape != ShapeType::Light || l.light.intensity <= 0.01f) continue;
            if (l.light.type == LightType::Sun) {
                bestSun = &l;
                break;
            }
            if (!bestAnyLight) bestAnyLight = &l;
        }
        if (bestSun) {
            const glm::vec3 dirToSun = glm::normalize(bestSun->rotation * glm::vec3(0.0f, 0.0f, 1.0f));
            if (glm::length(dirToSun) > 0.1f) lightOriginDirWorld = dirToSun;
        } else if (bestAnyLight) {
            const glm::vec3 delta = bestAnyLight->position - obj.position;
            if (glm::length(delta) > 0.25f) lightOriginDirWorld = glm::normalize(delta);
        }
    }
    glm::vec3 lightDirLocal = glm::normalize(glm::vec3(glm::mat3(glm::inverse(glm::mat4_cast(glm::normalize(obj.rotation)))) * lightOriginDirWorld));
    if (!std::isfinite(lightDirLocal.x) || glm::length(lightDirLocal) < 0.05f) {
        lightDirLocal = glm::normalize(glm::vec3(0.35f, 0.25f, 0.90f));
    }

    ogreGodRayShader_.Bind();
    ogreGodRayShader_.SetMat4("uViewProj", viewProj);
    ogreGodRayShader_.SetMat4("uModel", model);
    ogreGodRayShader_.SetVec3("uCameraLocalPos", camLocal);
    ogreGodRayShader_.SetVec3("uHalfExtents", worldHalf);
    ogreGodRayShader_.SetVec3("uLightDirLocal", lightDirLocal);
    ogreGodRayShader_.SetVec3("uGodRayColor", obj.godRay.color);
    ogreGodRayShader_.SetFloat("uIntensity", obj.godRay.intensity);
    ogreGodRayShader_.SetFloat("uBeamDensity", obj.godRay.beamDensity);
    ogreGodRayShader_.SetFloat("uEdgeSoftness", obj.godRay.edgeSoftness);
    ogreGodRayShader_.SetFloat("uDustSpeed", obj.godRay.dustSpeed);
    ogreGodRayShader_.SetFloat("uTime", elapsedSeconds);
    ogreGodRayShader_.SetInt("uOgreMode", ogreMode ? 1 : 0);

    glBindVertexArray(godRaySlices_.vao);
    glDrawArrays(GL_TRIANGLES, 0, godRaySlices_.vertexCount);
    glBindVertexArray(0);
}

void Renderer::DrawAudioGizmo(const glm::mat4& viewProj, const SceneObject& obj, bool selected) {
    const bool localized = (obj.audio.spatialMode == AudioSpatialMode::Localized);
    const glm::vec3 baseCol = localized ? glm::vec3(1.0f, 0.48f, 0.82f) : glm::vec3(0.32f, 0.82f, 1.0f);
    const glm::vec4 col = selected
        ? glm::vec4(1.0f, 0.72f, 0.24f, 1.0f)
        : glm::vec4(baseCol, 0.90f);

    const glm::mat4 model = glm::translate(glm::mat4(1.0f), obj.position);
    glLineWidth(selected ? 2.5f : 1.5f);
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetVec4("uColor", col);

    // Draw sound wave ring(s) around source
    const float r1 = localized ? std::max(obj.audio.minDistanceMeters, 0.5f) : 0.45f;
    lineShader_.SetMat4("uModel", glm::scale(model, glm::vec3(r1 / 0.28f)));
    glBindVertexArray(lightGizmoVao_);
    glDrawArrays(GL_LINES, 10, lightGizmoVertexCount_ - 10);

    if (localized) {
        const float r2 = std::min(obj.audio.maxDistanceMeters, 6.0f);
        lineShader_.SetVec4("uColor", glm::vec4(baseCol, selected ? 0.55f : 0.25f));
        lineShader_.SetMat4("uModel", glm::scale(model, glm::vec3(r2 / 0.28f)));
        glDrawArrays(GL_LINES, 10, lightGizmoVertexCount_ - 10);
    }
    glBindVertexArray(0);
    glLineWidth(1.0f);
}

void Renderer::DrawSkyDome(
    const glm::mat4& viewProj,
    const glm::vec3& camPos,
    const EvaluatedOgreEnvironment& env,
    const TextureManager& textures
) {
    const GLuint envGlTex = textures.GetGlTexture(env.envTextureId);
    if (!env.active || envGlTex == 0) return;

    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);

    ogreSkyShader_.Bind();
    ogreSkyShader_.SetMat4("uViewProj", viewProj);
    ogreSkyShader_.SetVec3("uCameraPos", camPos);
    ogreSkyShader_.SetFloat("uExposure", env.exposure);
    ogreSkyShader_.SetFloat("uRotRad", glm::radians(env.rotationDeg));

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, envGlTex);
    ogreSkyShader_.SetInt("uEnvTex", 0);

    glBindVertexArray(unitBox_.vao);
    glDrawArrays(GL_TRIANGLES, 0, unitBox_.vertexCount);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);

    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
}

void Renderer::DrawTransformGuide(const glm::mat4& viewProj, const TransformGuideOverlay& guide) {
    if (!guide.active || guide.axisIndex < 0 || guide.axisIndex > 2) return;

    glm::vec3 axisDir(0.0f);
    axisDir[guide.axisIndex] = 1.0f;
    const glm::vec3 p0 = guide.origin - axisDir * 60.0f;
    const glm::vec3 p1 = guide.origin + axisDir * 60.0f;
    const float pts[6] = {p0.x, p0.y, p0.z, p1.x, p1.y, p1.z};

    const glm::vec4 axisColors[3] = {
        {0.94f, 0.30f, 0.30f, 0.90f},
        {0.34f, 0.86f, 0.36f, 0.90f},
        {0.32f, 0.58f, 0.96f, 0.90f},
    };

    glBindBuffer(GL_ARRAY_BUFFER, guideVbo_);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(pts), pts);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    glLineWidth(2.0f);
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetMat4("uModel", glm::mat4(1.0f));
    lineShader_.SetVec4("uColor", axisColors[guide.axisIndex]);
    glBindVertexArray(guideVao_);
    glDrawArrays(GL_LINES, 0, 2);
    glBindVertexArray(0);
    glLineWidth(1.0f);
}

void Renderer::DrawPaintBrushRing(const glm::mat4& viewProj, const TransformGuideOverlay& guide) {
    if (!guide.brushRingActive || brushVao_ == 0 || brushVbo_ == 0) return;
    constexpr int kSegs = 40;
    std::vector<glm::vec3> ringPts;
    ringPts.reserve(kSegs * 2);
    const float r = std::max(guide.brushRadiusMeters, 0.1f);
    for (int i = 0; i < kSegs; ++i) {
        const float a0 = kTwoPi * static_cast<float>(i) / static_cast<float>(kSegs);
        const float a1 = kTwoPi * static_cast<float>(i + 1) / static_cast<float>(kSegs);
        ringPts.emplace_back(guide.brushWorldPos.x + std::cos(a0) * r, guide.brushWorldPos.y + std::sin(a0) * r, guide.brushWorldPos.z + 0.04f);
        ringPts.emplace_back(guide.brushWorldPos.x + std::cos(a1) * r, guide.brushWorldPos.y + std::sin(a1) * r, guide.brushWorldPos.z + 0.04f);
    }

    glLineWidth(2.4f);
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetMat4("uModel", glm::mat4(1.0f));
    lineShader_.SetVec4("uColor", glm::vec4(0.38f, 0.96f, 0.48f, 0.95f));
    glBindVertexArray(brushVao_);
    glBindBuffer(GL_ARRAY_BUFFER, brushVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(ringPts.size() * sizeof(glm::vec3)), ringPts.data(), GL_DYNAMIC_DRAW);
    glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(ringPts.size()));
    glBindVertexArray(0);
    glLineWidth(1.0f);
}

void Renderer::RenderRainOcclusionMap(const glm::vec3& camPos, const Scene& scene) {
    if (!scene.rain.enabled || rainDepthFbo_ == 0 || rainDepthTex_ == 0) {
        rainOcclusionReady_ = false;
        return;
    }

    const Ps2RainSettings& rs = scene.rain;
    const glm::vec3 vel(rs.windXY.x, rs.windXY.y, -std::max(rs.fallSpeed, 4.0f));
    const glm::vec3 rainDir = vel / std::max(glm::length(vel), 1e-4f);
    const glm::vec3 skyEye = camPos - rainDir * 44.0f;
    const glm::vec3 upRef = (std::abs(rainDir.y) < 0.9f)
        ? glm::vec3(0.0f, 1.0f, 0.0f)
        : glm::vec3(1.0f, 0.0f, 0.0f);

    const glm::mat4 rainView = glm::lookAt(skyEye, camPos, upRef);
    const glm::mat4 rainProj = glm::ortho(-64.0f, 64.0f, -64.0f, 64.0f, 0.5f, 132.0f);
    rainViewProj_ = rainProj * rainView;
    invRainViewProj_ = glm::inverse(rainViewProj_);

    glBindFramebuffer(GL_FRAMEBUFFER, rainDepthFbo_);
    glViewport(0, 0, 512, 512);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);

    for (const auto& obj : scene.objects) {
        if (obj.shape == ShapeType::Curve || obj.shape == ShapeType::Empty ||
            obj.shape == ShapeType::Trigger || obj.shape == ShapeType::Light ||
            obj.shape == ShapeType::Audio || obj.shape == ShapeType::Fluid ||
            obj.pegoType == PegoPhysicsType::WaterVolume) {
            continue;
        }
        if (!obj.instanceFrames.empty()) {
            if (const InstanceFrame* iframe = obj.FindInstanceFrame(obj.evaluatedFrame)) {
                rainInstancedDepthShader_.Bind();
                DrawInstancedMesh(rainInstancedDepthShader_, rainViewProj_, scene, obj, *iframe, 1.0f, nullptr, 0.0f);
            }
        } else {
            rainDepthShader_.Bind();
            rainDepthShader_.SetFloat("uLocalScale", 1.0f);
            if (obj.boge.enabled && obj.boge.runtimeFractured) {
                if (!obj.boge.renderChunks.empty()) {
                    DrawBogeChunks(rainDepthShader_, rainViewProj_, obj, obj.color, nullptr, 0.0f);
                }
            } else {
                DrawSceneObjectGeometry(rainDepthShader_, rainViewProj_, obj, 0.0f, 0);
            }
        }
    }

    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    rainOcclusionReady_ = true;
}

void Renderer::DrawPs2Rain(const glm::mat4& viewProj, const glm::vec3& camPos, const Scene& scene, float elapsedSeconds) {
    if (!scene.rain.enabled || rainVao_ == 0 || rainVbo_ == 0) return;

    const Ps2RainSettings& rs = scene.rain;
    const int baseDrops = std::clamp(static_cast<int>(std::lround(180.0f + rs.intensity * 1120.0f)), 60, 1300);
    const glm::vec3 vel(rs.windXY.x, rs.windXY.y, -std::max(rs.fallSpeed, 4.0f));
    const float velLen = std::max(glm::length(vel), 1.0f);
    const glm::vec3 velDir = vel / velLen;
    const float baseStreak = std::clamp(rs.streakLengthMeters, 0.15f, 2.5f);

    auto wrapCoord = [](float val, float center, float span) {
        const float half = span * 0.5f;
        float rel = std::fmod(val - (center - half), span);
        if (rel < 0.0f) rel += span;
        return (center - half) + rel;
    };

    struct RainLayerSpec {
        float boxXY;
        float boxZ;
        int count;
        float streakScale;
        float alphaMul;
        float lineW;
        int seedOffset;
        bool drawSplashes;
        float splashSpan;
    };

    const int nearN = (baseDrops * 36) / 100;
    const int midN = (baseDrops * 36) / 100;
    const int farN = std::max(baseDrops - nearN - midN, 16);
    const RainLayerSpec layers[3] = {
        {18.0f,  14.0f, nearN, 1.00f, 1.00f, 1.20f,    0, true,  16.0f},
        {52.0f,  26.0f, midN,  1.35f, 0.62f, 1.00f, 1700, true,  38.0f},
        {124.0f, 44.0f, farN,  1.85f, 0.34f, 1.00f, 3900, false,  0.0f}
    };

    const float baseAlpha = std::clamp(rs.alpha * (0.4f + 0.6f * rs.intensity), 0.08f, 0.92f);
    const float baseZ = std::max(0.02f, camPos.z - 5.5f);
    const float splashFloorZ = (camPos.z > 0.5f && camPos.z < 12.0f) ? 0.03f : baseZ;

    glDepthMask(GL_FALSE);
    rainShader_.Bind();
    rainShader_.SetMat4("uViewProj", viewProj);
    rainShader_.SetMat4("uRainViewProj", rainViewProj_);
    rainShader_.SetMat4("uInvRainViewProj", invRainViewProj_);
    rainShader_.SetInt("uHasRainOcclusion", (rainOcclusionReady_ && rainDepthTex_ != 0) ? 1 : 0);
    if (rainOcclusionReady_ && rainDepthTex_ != 0) {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, rainDepthTex_);
        rainShader_.SetInt("uRainDepthTex", 0);
    }
    glBindVertexArray(rainVao_);
    glBindBuffer(GL_ARRAY_BUFFER, rainVbo_);

    std::vector<glm::vec3> lines;
    std::vector<glm::vec3> splashLines;
    for (int li = 0; li < 3; ++li) {
        const RainLayerSpec& L = layers[li];
        const glm::vec3 streakVec = velDir * (baseStreak * L.streakScale);
        lines.clear();
        splashLines.clear();
        lines.reserve(static_cast<size_t>(L.count) * 2);

        for (int i = 0; i < L.count; ++i) {
            const float fi = static_cast<float>(i + L.seedOffset);
            const float h1 = std::fmod(std::sin(fi * 12.9898f + 1.23f) * 43758.5453f, 1.0f);
            const float h2 = std::fmod(std::sin(fi * 78.233f + 4.56f) * 29758.1234f, 1.0f);
            const float h3 = std::fmod(std::sin(fi * 37.719f + 7.89f) * 19283.7465f, 1.0f);
            const glm::vec3 baseP(
                (h1 < 0.0f ? h1 + 1.0f : h1) * L.boxXY,
                (h2 < 0.0f ? h2 + 1.0f : h2) * L.boxXY,
                (h3 < 0.0f ? h3 + 1.0f : h3) * L.boxZ
            );
            const glm::vec3 moved = baseP + vel * elapsedSeconds;
            const glm::vec3 p(
                wrapCoord(moved.x, camPos.x, L.boxXY),
                wrapCoord(moved.y, camPos.y, L.boxXY),
                wrapCoord(moved.z, camPos.z, L.boxZ)
            );
            lines.push_back(p);
            lines.push_back(p - streakVec);
        }

        if (L.drawSplashes && rs.splashIntensity > 0.05f) {
            const int splashCount = std::clamp(static_cast<int>(rs.splashIntensity * rs.intensity * (li == 0 ? 48.0f : 36.0f)), 0, 56);
            splashLines.reserve(static_cast<size_t>(splashCount) * 8);
            for (int s = 0; s < splashCount; ++s) {
                const float sf = static_cast<float>(s + L.seedOffset);
                const float phase = std::fmod(elapsedSeconds * 3.8f + sf * 0.37f, 1.0f);
                const float hx = std::fmod(std::abs(std::sin(sf * 45.12f + std::floor(elapsedSeconds * 3.8f) * 7.1f) * 4375.5f), 1.0f) - 0.5f;
                const float hy = std::fmod(std::abs(std::cos(sf * 91.34f + std::floor(elapsedSeconds * 3.8f) * 3.7f) * 2911.3f), 1.0f) - 0.5f;
                const float rx = camPos.x + hx * L.splashSpan;
                const float ry = camPos.y + hy * L.splashSpan;
                const float rad = (0.06f + phase * (li == 0 ? 0.22f : 0.32f)) * rs.splashIntensity;
                splashLines.emplace_back(rx - rad, ry, splashFloorZ);
                splashLines.emplace_back(rx, ry + rad, splashFloorZ);
                splashLines.emplace_back(rx, ry + rad, splashFloorZ);
                splashLines.emplace_back(rx + rad, ry, splashFloorZ);
                splashLines.emplace_back(rx + rad, ry, splashFloorZ);
                splashLines.emplace_back(rx, ry - rad, splashFloorZ);
                splashLines.emplace_back(rx, ry - rad, splashFloorZ);
                splashLines.emplace_back(rx - rad, ry, splashFloorZ);
            }
        }

        glLineWidth(L.lineW);
        rainShader_.SetVec4("uColor", glm::vec4(rs.color, std::clamp(baseAlpha * L.alphaMul, 0.05f, 0.92f)));
        if (!lines.empty()) {
            rainShader_.SetInt("uPlaceOnRoof", 0);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(lines.size() * sizeof(glm::vec3)), lines.data(), GL_DYNAMIC_DRAW);
            glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(lines.size()));
        }
        if (!splashLines.empty()) {
            rainShader_.SetInt("uPlaceOnRoof", 1);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(splashLines.size() * sizeof(glm::vec3)), splashLines.data(), GL_DYNAMIC_DRAW);
            glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(splashLines.size()));
        }
    }

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindVertexArray(0);
    glLineWidth(1.0f);
    glDepthMask(GL_TRUE);
}

void Renderer::DrawGrassForObject(
    const glm::mat4& viewProj,
    const glm::vec3& camPos,
    bool ogreMode,
    const Scene& scene,
    const SceneObject& obj,
    float elapsedSeconds,
    const FrustumPlanes* cullingFrustum
) {
    if (!obj.grass.enabled || grassVao_ == 0 || grassInstVbo_ == 0) return;

    std::vector<GrassRenderTuft> visibleTufts;
    int culled = 0;
    CollectVisibleGrassTufts(scene, obj, camPos, cullingFrustum, false, visibleTufts, &culled);
    lastCulledCount_ += culled;
    if (visibleTufts.empty()) return;
    lastDrawnCount_ += static_cast<int>(visibleTufts.size());

    struct PackedTuftGpu {
        glm::vec3 pos;
        glm::vec4 params; // height, width, yaw, tint
    };
    std::vector<PackedTuftGpu> gpuBuf(visibleTufts.size());
    for (size_t i = 0; i < visibleTufts.size(); ++i) {
        const auto& t = visibleTufts[i];
        gpuBuf[i].pos = t.worldPos;
        gpuBuf[i].params = glm::vec4(t.heightMeters, t.widthMeters, t.yawRad, t.tint);
    }

    grassShader_.Bind();
    grassShader_.SetMat4("uViewProj", viewProj);
    grassShader_.SetVec3("uCameraPos", camPos);
    grassShader_.SetVec2("uGsResolution", glm::vec2(static_cast<float>(ogreFbWidth_ > 0 ? ogreFbWidth_ : 640), static_cast<float>(ogreFbHeight_ > 0 ? ogreFbHeight_ : 448)));
    grassShader_.SetInt("uOgreMode", ogreMode ? 1 : 0);
    grassShader_.SetFloat("uTime", elapsedSeconds);
    grassShader_.SetFloat("uWindStrength", obj.grass.windStrength);
    grassShader_.SetFloat("uWindSpeed", obj.grass.windSpeed);
    grassShader_.SetVec3("uBaseColor", obj.grass.baseColor);
    grassShader_.SetVec3("uTipColor", obj.grass.tipColor);
    grassShader_.SetFloat("uRainFog", scene.rain.enabled ? scene.rain.fogInfluence : 0.0f);

    glDisable(GL_CULL_FACE);
    glBindVertexArray(grassVao_);
    glBindBuffer(GL_ARRAY_BUFFER, grassInstVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(gpuBuf.size() * sizeof(PackedTuftGpu)), gpuBuf.data(), GL_DYNAMIC_DRAW);

    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(PackedTuftGpu), reinterpret_cast<void*>(0));
    glVertexAttribDivisor(1, 1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(PackedTuftGpu), reinterpret_cast<void*>(sizeof(glm::vec3)));
    glVertexAttribDivisor(2, 1);

    glDrawArraysInstanced(GL_TRIANGLES, 0, 45, static_cast<GLsizei>(gpuBuf.size()));

    glVertexAttribDivisor(1, 0);
    glVertexAttribDivisor(2, 0);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

void Renderer::DrawFegoFluidObject(
    const glm::mat4& viewProj,
    const glm::vec3& camPos,
    bool ogreMode,
    const Scene& scene,
    const SceneObject& obj,
    bool selected,
    bool playMode
) {
    if (obj.fluid.role != FegoFluidRole::Container) {
        if (playMode) return;
        glm::vec3 wireRgb(0.20f, 0.85f, 1.0f);
        if (obj.fluid.role == FegoFluidRole::Outflow) wireRgb = glm::vec3(1.0f, 0.36f, 0.24f);
        else if (obj.fluid.role == FegoFluidRole::Initial) wireRgb = glm::vec3(0.22f, 0.72f, 0.92f);
        else if (obj.fluid.role == FegoFluidRole::Effector) wireRgb = glm::vec3(0.92f, 0.42f, 0.96f);
        if (selected) wireRgb = glm::vec3(1.0f, 0.72f, 0.24f);

        const glm::mat4 model =
            glm::translate(glm::mat4(1.0f), obj.position) *
            glm::mat4_cast(obj.rotation) *
            glm::scale(glm::mat4(1.0f), obj.scale * obj.halfExtents);
        glLineWidth(selected ? 2.6f : 1.7f);
        lineShader_.Bind();
        lineShader_.SetMat4("uViewProj", viewProj);
        lineShader_.SetMat4("uModel", model);
        lineShader_.SetVec4("uColor", glm::vec4(wireRgb, 0.92f));
        glBindVertexArray(wireBoxVao_);
        glDrawArrays(GL_LINES, 0, 24);
        glBindVertexArray(0);
        glLineWidth(1.0f);
        return;
    }

    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation);

    if (!obj.fluidRenderVertices.empty()) {
        if (deformedFluidMesh_.vao == 0) {
            glGenVertexArrays(1, &deformedFluidMesh_.vao);
            glGenBuffers(1, &deformedFluidMesh_.vbo);
            glBindVertexArray(deformedFluidMesh_.vao);
            glBindBuffer(GL_ARRAY_BUFFER, deformedFluidMesh_.vbo);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(FegoFluidRenderVertex), reinterpret_cast<void*>(0));
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(FegoFluidRenderVertex), reinterpret_cast<void*>(3 * sizeof(float)));
            glEnableVertexAttribArray(5);
            glVertexAttribPointer(5, 3, GL_FLOAT, GL_FALSE, sizeof(FegoFluidRenderVertex), reinterpret_cast<void*>(6 * sizeof(float)));
        } else {
            glBindVertexArray(deformedFluidMesh_.vao);
            glBindBuffer(GL_ARRAY_BUFFER, deformedFluidMesh_.vbo);
        }
        glBufferData(
            GL_ARRAY_BUFFER,
            static_cast<GLsizeiptr>(obj.fluidRenderVertices.size() * sizeof(FegoFluidRenderVertex)),
            obj.fluidRenderVertices.data(),
            GL_DYNAMIC_DRAW
        );

        const Shader& sh = ogreMode ? ogreLitShader_ : litShader_;
        sh.Bind();
        sh.SetMat4("uViewProj", viewProj);
        sh.SetMat4("uModel", model);
        sh.SetVec3("uCameraPos", camPos);
        sh.SetVec3("uBaseColor", obj.fluid.shallowColor);
        sh.SetInt("uUseVertColor", 1);
        sh.SetInt("uWireframe", 0);
        if (!ogreMode) {
            sh.SetFloat("uAlpha", 1.0f);
            sh.SetInt("uHasColorTex", 0);
        }
        UploadLightsToShader(sh, scene);
        if (ogreMode) {
            sh.SetVec2("uGsResolution", glm::vec2(640.0f, 448.0f));
            sh.SetInt("uSurfaceType", obj.fluid.emissiveBoost > 0.35f ? 5 : 1);
            sh.SetFloat("uAlpha", obj.fluid.alpha);
            sh.SetInt("uAlphaMode", 2);
            sh.SetFloat("uRoughness", 0.14f);
            sh.SetFloat("uGsSpecular", 0.65f);
            sh.SetFloat("uParamA", 1.0f);
            sh.SetFloat("uParamB", 0.0f);
            sh.SetFloat("uParamC", 0.0f);
            sh.SetInt("uUseBakedLight", 0);
            sh.SetInt("uHasColorTex", 0);
            sh.SetInt("uHasAlphaTex", 0);
            sh.SetInt("uHasRoughTex", 0);
            sh.SetInt("uHasNormalTex", 0);
            sh.SetInt("uHasEnvTex", 0);
            sh.SetFloat("uRainFog", scene.rain.enabled ? scene.rain.fogInfluence : 0.0f);
            sh.SetFloat("uRainWetness", scene.rain.enabled ? scene.rain.wetnessGloss : 0.0f);
        }
        glDisable(GL_CULL_FACE);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(obj.fluidRenderVertices.size()));
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindVertexArray(0);
    }

    // Draw PS2 splashes
    if (!obj.fluidSplashPoints.empty() && brushVao_ != 0 && brushVbo_ != 0) {
        std::vector<glm::vec3> spLines;
        spLines.reserve(obj.fluidSplashPoints.size() * 4);
        const float r = std::clamp(obj.fluid.splashScale, 0.04f, 0.45f);
        for (const glm::vec3& p : obj.fluidSplashPoints) {
            spLines.emplace_back(p.x - r, p.y, p.z);
            spLines.emplace_back(p.x + r, p.y, p.z);
            spLines.emplace_back(p.x, p.y, p.z - r);
            spLines.emplace_back(p.x, p.y, p.z + r);
        }
        glLineWidth(2.0f);
        lineShader_.Bind();
        lineShader_.SetMat4("uViewProj", viewProj);
        lineShader_.SetMat4("uModel", model);
        lineShader_.SetVec4("uColor", glm::vec4(obj.fluid.foamColor, 0.90f));
        glBindVertexArray(brushVao_);
        glBindBuffer(GL_ARRAY_BUFFER, brushVbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(spLines.size() * sizeof(glm::vec3)), spLines.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(spLines.size()));
        glBindVertexArray(0);
        glLineWidth(1.0f);
    }

    if (!playMode) {
        const glm::mat4 wireModel =
            glm::translate(glm::mat4(1.0f), obj.position) *
            glm::mat4_cast(obj.rotation) *
            glm::scale(glm::mat4(1.0f), obj.scale * obj.halfExtents);
        glLineWidth(selected ? 2.6f : 1.3f);
        lineShader_.Bind();
        lineShader_.SetMat4("uViewProj", viewProj);
        lineShader_.SetMat4("uModel", wireModel);
        lineShader_.SetVec4("uColor", selected ? glm::vec4(1.0f, 0.72f, 0.24f, 0.95f) : glm::vec4(0.25f, 0.75f, 1.0f, 0.55f));
        glBindVertexArray(wireBoxVao_);
        glDrawArrays(GL_LINES, 0, 24);
        glBindVertexArray(0);
        glLineWidth(1.0f);
    }
}

void Renderer::RenderWorldContents(
    const Camera& camera,
    int targetWidth,
    int targetHeight,
    const Scene& scene,
    const OgreMaterialLibrary& materials,
    const TextureManager& textures,
    uint32_t selectedObjectId,
    bool ogreMode,
    float elapsedSeconds,
    const TransformGuideOverlay& guide,
    bool playMode
) {
    if (playMode) {
        selectedObjectId = 0;
    }
    if (ogreMode) {
        glClearColor(0.065f, 0.070f, 0.095f, 1.0f);
    } else {
        glClearColor(0.114f, 0.122f, 0.141f, 1.0f);
    }
    glClearStencil(0);
    glStencilMask(0xFF);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    if (ogreMode) {
        glDisable(GL_MULTISAMPLE);
    } else {
        glEnable(GL_MULTISAMPLE);
    }
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);

    const float aspect = static_cast<float>(targetWidth) / static_cast<float>(targetHeight);
    const glm::mat4 viewProj = camera.ProjectionMatrix(aspect) * camera.ViewMatrix();
    const glm::vec3 camPos = camera.Position();
    const glm::vec2 gsRes(static_cast<float>(targetWidth), static_cast<float>(targetHeight));
    const bool cullActive = playMode && scene.thirdPersonCamera.enabled && scene.thirdPersonCamera.cameraCullingEnabled;
    const float cullMargin = std::max(1.5f, scene.thirdPersonCamera.cullingMarginMeters);
    const FrustumPlanes viewFrustum = cullActive ? ExtractFrustumPlanes(viewProj) : FrustumPlanes{};
    lastCulledCount_ = 0;
    lastDrawnCount_ = 0;

    const EvaluatedOgreEnvironment env = ogreMode ? materials.EvaluateEnvironment() : EvaluatedOgreEnvironment{};
    const GLuint envGlTex = env.active ? textures.GetGlTexture(env.envTextureId) : 0;

    if (ogreMode && env.active && envGlTex != 0) {
        DrawSkyDome(viewProj, camPos, env, textures);
    }

    const SceneObject* selectedObj = nullptr;

    // Helper to bind OGRE surface parameters & textures
    const auto& og = scene.ogreSettings;
    auto bindOgreSurface = [&](const Shader& sh, const SceneObject& obj, const EvaluatedOgreSurface& surf, GLuint bakedVbo) {
        sh.SetVec3("uCameraPos", camPos);
        sh.SetVec2("uGsResolution", gsRes);
        sh.SetFloat("uVertexSnapJitter", og.vertexSnapJitter);
        sh.SetFloat("uFogStartMeters", og.fogStartMeters);
        sh.SetFloat("uTime", elapsedSeconds);
        sh.SetVec2("uUvOffset", obj.uvOffset);
        sh.SetVec2("uUvScale", obj.uvScale);
        sh.SetFloat("uUvRotRad", obj.uvRotationRad);
        sh.SetInt("uUseMeshUv", (obj.shape == ShapeType::Character || obj.shape == ShapeType::Npc) ? 1 : 0);
        const bool rainEnvActive = scene.rain.enabled && (guide.isolatedGrassPaintObjId == 0);
        sh.SetFloat("uRainFog", rainEnvActive ? scene.rain.fogInfluence : 0.0f);
        sh.SetFloat("uRainWetness", rainEnvActive ? scene.rain.wetnessGloss : 0.0f);

        sh.SetFloat("uTexLodBias", og.textureMipLodBias);
        sh.SetFloat("uShadowContrast", og.shadowContrast);
        sh.SetFloat("uExposure", og.exposure);
        sh.SetFloat("uFogDensity", og.fogDensity);
        sh.SetVec3("uFogColor", og.fogColor);
        sh.SetVec3("uColorGradeTint", og.colorGradeTint);
        sh.SetFloat("uGsDitherStrength", og.gsDitherStrength);
        sh.SetInt("uGs16BitQuantize", og.gs16BitQuantize ? 1 : 0);

        UploadLightsToShader(sh, scene);

        if (!surf.hasCustomSurface) {
            const glm::vec3 color = (obj.id == selectedObjectId) ? glm::min(obj.color + glm::vec3(0.07f), glm::vec3(1.0f)) : obj.color;
            sh.SetInt("uSurfaceType", 0);
            sh.SetVec3("uBaseColor", color);
            sh.SetVec3("uSecondaryColor", color);
            sh.SetFloat("uAlpha", 1.0f);
            sh.SetInt("uAlphaMode", 0);
            sh.SetFloat("uAlphaCutoff", 0.45f);
            sh.SetFloat("uRoughness", 0.55f);
            sh.SetFloat("uMetallic", 0.0f);
            sh.SetFloat("uGsSpecular", 0.22f);
            sh.SetFloat("uNormalStrength", 1.0f);
            sh.SetFloat("uClearCoat", og.globalClearCoat);
            sh.SetFloat("uRimBoost", og.rimLightIntensity);
            sh.SetFloat("uWrapDiffuse", og.globalWrapDiffuse);
            sh.SetFloat("uMicroGrit", og.surfaceMicroGrit);
            sh.SetFloat("uParamA", 0.0f);
            sh.SetFloat("uParamB", 0.0f);
            sh.SetFloat("uParamC", 0.0f);
            sh.SetInt("uUseBakedLight", 0);
            sh.SetInt("uHasColorTex", 0);
            sh.SetInt("uHasAlphaTex", 0);
            sh.SetInt("uHasRoughTex", 0);
            sh.SetInt("uHasNormalTex", 0);
        } else {
            sh.SetInt("uSurfaceType", static_cast<int>(surf.surfaceType));
            sh.SetVec3("uBaseColor", surf.color);
            sh.SetVec3("uSecondaryColor", surf.secondaryColor);
            sh.SetFloat("uAlpha", surf.alpha);
            sh.SetInt("uAlphaMode", static_cast<int>(surf.alphaMode));
            sh.SetFloat("uAlphaCutoff", surf.alphaCutoff);
            sh.SetFloat("uRoughness", surf.roughness);
            sh.SetFloat("uMetallic", surf.metallic);
            sh.SetFloat("uGsSpecular", surf.gsSpecular);
            sh.SetFloat("uNormalStrength", surf.normalStrength);
            sh.SetFloat("uClearCoat", std::clamp(surf.clearCoat + og.globalClearCoat * 0.65f, 0.0f, 1.5f));
            sh.SetFloat("uRimBoost", std::clamp(surf.rimBoost + og.rimLightIntensity * 0.75f, 0.0f, 2.0f));
            sh.SetFloat("uWrapDiffuse", std::clamp(surf.wrapDiffuse + og.globalWrapDiffuse * 0.70f, 0.0f, 1.0f));
            sh.SetFloat("uMicroGrit", std::clamp(surf.detailGrit * 0.5f + og.surfaceMicroGrit * 0.85f, 0.0f, 1.5f));
            sh.SetFloat("uParamA", surf.paramA);
            sh.SetFloat("uParamB", surf.paramB);
            sh.SetFloat("uParamC", surf.paramC);
            sh.SetInt("uUseBakedLight", (surf.useLightBaker && bakedVbo != 0) ? 1 : 0);

            auto bindTex = [&](const char* flagName, const char* samplerName, int unit, uint32_t texId) {
                const GLuint glTex = textures.GetGlTexture(texId);
                sh.SetInt(flagName, glTex ? 1 : 0);
                if (glTex) {
                    glActiveTexture(GL_TEXTURE0 + unit);
                    glBindTexture(GL_TEXTURE_2D, glTex);
                    sh.SetInt(samplerName, unit);
                }
            };
            bindTex("uHasColorTex", "uColorTex", 0, surf.colorTexId);
            bindTex("uHasAlphaTex", "uAlphaTex", 1, surf.alphaTexId);
            bindTex("uHasRoughTex", "uRoughTex", 2, surf.roughnessTexId);
            bindTex("uHasNormalTex", "uNormalTex", 3, surf.normalTexId);
        }

        sh.SetInt("uHasEnvTex", envGlTex ? 1 : 0);
        if (envGlTex) {
            glActiveTexture(GL_TEXTURE4);
            glBindTexture(GL_TEXTURE_2D, envGlTex);
            sh.SetInt("uEnvTex", 4);
            sh.SetFloat("uEnvExposure", env.exposure);
            sh.SetFloat("uEnvRotRad", glm::radians(env.rotationDeg));
        }
    };

    std::vector<const SceneObject*> transparentQueue;
    std::vector<const SceneObject*> godRayQueue;

    const bool paintIsolated = (guide.isolatedGrassPaintObjId != 0);
    const bool matAssignIsolated = (!playMode && guide.materialAssignObjId != 0);
    const bool isolatedAny = paintIsolated || matAssignIsolated;
    const SceneObject* matAssignObj = nullptr;
    const bool wireframe = guide.wireframeMode && !playMode;
    auto wireColorFor = [&](const SceneObject& obj, bool selected) -> glm::vec3 {
        if (selected) return glm::vec3(1.0f, 0.58f, 0.14f); // Blender orange selection wireframe
        if (obj.pegoType == PegoPhysicsType::WaterVolume) return glm::vec3(0.28f, 0.78f, 1.0f);
        if (obj.boge.enabled) return glm::vec3(0.92f, 0.72f, 0.44f);
        if (obj.shape == ShapeType::Character) return glm::vec3(0.55f, 0.88f, 1.0f);
        if (obj.shape == ShapeType::Npc) return glm::vec3(0.55f, 0.96f, 0.68f);
        if (obj.shape == ShapeType::GodRay) return glm::vec3(1.0f, 0.86f, 0.36f);
        return glm::vec3(0.76f, 0.80f, 0.86f);
    };

    auto bindNormalBaseSurface = [&](const Shader& sh, const SceneObject& obj, const EvaluatedOgreSurface& nSurf, bool selectedObjFlag) {
        sh.SetVec3("uCameraPos", camPos);
        sh.SetFloat("uAlpha", 1.0f);
        sh.SetInt("uUseVertColor", (obj.shape == ShapeType::Character || obj.shape == ShapeType::Npc) ? 1 : 0);
        sh.SetInt("uUseMeshUv", (obj.shape == ShapeType::Character || obj.shape == ShapeType::Npc) ? 1 : 0);
        UploadLightsToShader(sh, scene);
        const GLuint colorGl = (nSurf.hasCustomSurface && nSurf.colorTexId != 0) ? textures.GetGlTexture(nSurf.colorTexId) : 0;
        if (colorGl != 0) {
            sh.SetVec3("uBaseColor", nSurf.color);
            sh.SetInt("uHasColorTex", 1);
            sh.SetVec2("uUvOffset", obj.uvOffset);
            sh.SetVec2("uUvScale", obj.uvScale);
            sh.SetFloat("uUvRotRad", obj.uvRotationRad);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, colorGl);
            sh.SetInt("uColorTex", 0);
        } else {
            const glm::vec3 baseCol = nSurf.hasCustomSurface ? nSurf.color : obj.color;
            const glm::vec3 color = selectedObjFlag ? glm::min(baseCol + glm::vec3(0.07f), glm::vec3(1.0f)) : baseCol;
            sh.SetVec3("uBaseColor", color);
            sh.SetInt("uHasColorTex", 0);
        }
    };

    if (wireframe) {
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
    }

    // 1. Opaque scene objects & Light bulbs
    for (const auto& obj : scene.objects) {
        const bool isSelected = (!matAssignIsolated && obj.id != 0 && obj.id == selectedObjectId);
        if (isSelected) selectedObj = &obj;
        if (matAssignIsolated && obj.id == guide.materialAssignObjId) matAssignObj = &obj;

        if (paintIsolated && obj.id != guide.isolatedGrassPaintObjId) {
            continue;
        }
        if (matAssignIsolated && obj.id != guide.materialAssignObjId) {
            continue;
        }

        if (obj.shape == ShapeType::Curve || obj.shape == ShapeType::Empty ||
            obj.shape == ShapeType::Trigger) {
            continue;
        }

        if (obj.shape == ShapeType::Fluid) {
            if (!isolatedAny && obj.fluid.role == FegoFluidRole::Container) {
                transparentQueue.push_back(&obj);
            }
            continue;
        }

        if (obj.shape == ShapeType::GodRay) {
            if (!isolatedAny) {
                godRayQueue.push_back(&obj);
            }
            continue;
        }

        if (cullActive && obj.instanceFrames.empty() && obj.shape != ShapeType::Character &&
            obj.shape != ShapeType::Npc && obj.shape != ShapeType::Light && obj.shape != ShapeType::Audio &&
            !(obj.boge.enabled && obj.boge.runtimeFractured)) {
            glm::vec3 bCenter(0.0f);
            float bRadius = 1.0f;
            ComputeObjectWorldBounds(scene, obj, bCenter, bRadius);
            if (!IsSphereInFrustum(viewFrustum, bCenter, bRadius + cullMargin)) {
                ++lastCulledCount_;
                continue;
            }
        }

        if (obj.pegoType == PegoPhysicsType::WaterVolume) {
            transparentQueue.push_back(&obj);
            continue;
        }

        if (obj.shape == ShapeType::Light || obj.shape == ShapeType::Audio) {
            if (playMode) continue;
            if (isSelected) {
                glEnable(GL_STENCIL_TEST);
                glStencilFunc(GL_ALWAYS, 1, 0xFF);
                glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
                glStencilMask(0xFF);
            }
            const glm::vec3 gCol = (obj.shape == ShapeType::Light)
                ? obj.light.color
                : ((obj.audio.spatialMode == AudioSpatialMode::Localized)
                    ? glm::vec3(1.0f, 0.48f, 0.82f)
                    : glm::vec3(0.32f, 0.82f, 1.0f));
            outlineShader_.Bind();
            outlineShader_.SetVec4("uColor", glm::vec4(gCol, 1.0f));
            DrawSceneObjectGeometry(outlineShader_, viewProj, obj, 0.0f, 0);
            if (isSelected) glDisable(GL_STENCIL_TEST);
            continue;
        }

        const EvaluatedOgreSurface surf = materials.EvaluateSurface(obj.materialId);
        if (!matAssignIsolated && ogreMode && surf.hasCustomSurface && surf.alphaMode == GsAlphaMode::AlphaBlend) {
            transparentQueue.push_back(&obj);
            continue;
        }

        if (isSelected) {
            glEnable(GL_STENCIL_TEST);
            glStencilFunc(GL_ALWAYS, 1, 0xFF);
            glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
            glStencilMask(0xFF);
        }

        const bool useMultiSlot = obj.HasMultipleMaterialSlots() &&
            obj.instanceFrames.empty() &&
            obj.softBodyDeformedVertices.empty() &&
            !(obj.boge.enabled && obj.boge.runtimeFractured) &&
            obj.shape != ShapeType::Character &&
            obj.shape != ShapeType::Npc;

        if (useMultiSlot) {
            const MultiSlotMeshBuffer* msMesh = EnsureMultiSlotMesh(scene, obj);
            if (msMesh != nullptr && !msMesh->ranges.empty()) {
                const Shader& sh = ogreMode ? ogreLitShader_ : litShader_;
                sh.Bind();
                sh.SetInt("uWireframe", wireframe ? 1 : 0);
                sh.SetVec3("uWireframeColor", wireColorFor(obj, isSelected));
                sh.SetMat4("uViewProj", viewProj);
                const glm::mat4 model =
                    glm::translate(glm::mat4(1.0f), obj.position) *
                    glm::mat4_cast(obj.rotation) *
                    glm::scale(glm::mat4(1.0f), obj.scale);
                sh.SetMat4("uModel", model);
                GLuint bakedVbo = 0;
                if (ogreMode) {
                    auto bit = bakedBuffers_.find(obj.id);
                    if (bit != bakedBuffers_.end()) bakedVbo = bit->second.vbo;
                }
                glBindVertexArray(msMesh->vao);
                for (const MultiSlotRange& range : msMesh->ranges) {
                    const uint32_t slotMatId = obj.GetSlotMaterialId(range.slotIdx);
                    const EvaluatedOgreSurface slotSurf = materials.EvaluateSurface(slotMatId);
                    if (ogreMode) {
                        sh.SetInt("uUseVertColor", 0);
                        bindOgreSurface(sh, obj, slotSurf, bakedVbo);
                    } else {
                        bindNormalBaseSurface(sh, obj, slotSurf, isSelected);
                    }
                    const bool bindBake = (ogreMode && slotSurf.useLightBaker && bakedVbo != 0);
                    if (bindBake) {
                        glBindBuffer(GL_ARRAY_BUFFER, bakedVbo);
                        glEnableVertexAttribArray(6);
                        glVertexAttribPointer(6, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), nullptr);
                        glBindBuffer(GL_ARRAY_BUFFER, 0);
                    }
                    glDrawElements(
                        GL_TRIANGLES,
                        range.indexCount,
                        GL_UNSIGNED_INT,
                        reinterpret_cast<const void*>(range.indexOffsetBytes)
                    );
                    if (bindBake) {
                        glDisableVertexAttribArray(6);
                    }
                }
                glBindVertexArray(0);
                ++lastDrawnCount_;
            }
        } else if (ogreMode && surf.hasCustomSurface && surf.surfaceType == OgreNodeType::Fur && obj.instanceFrames.empty()) {
            // Shadow of the Colossus Multi-Pass Fur Shells
            ogreFurShader_.Bind();
            ogreFurShader_.SetInt("uWireframe", wireframe ? 1 : 0);
            ogreFurShader_.SetVec3("uWireframeColor", wireColorFor(obj, isSelected));
            ogreFurShader_.SetVec2("uGsResolution", gsRes);
            ogreFurShader_.SetVec3("uRootColor", surf.color);
            ogreFurShader_.SetVec3("uTipColor", surf.secondaryColor);
            ogreFurShader_.SetFloat("uFurLength", surf.paramA);
            ogreFurShader_.SetFloat("uFurDensity", surf.paramB);
            ogreFurShader_.SetFloat("uFurDroop", surf.paramC);
            ogreFurShader_.SetVec2("uUvOffset", obj.uvOffset);
            ogreFurShader_.SetVec2("uUvScale", obj.uvScale);
            ogreFurShader_.SetFloat("uUvRotRad", obj.uvRotationRad);

            const int shells = wireframe ? 1 : std::clamp(surf.furShellCount, 4, 16);
            for (int s = 0; s < shells; ++s) {
                const float layer = static_cast<float>(s) / static_cast<float>(std::max(shells - 1, 1));
                ogreFurShader_.SetFloat("uShellLayer", layer);
                DrawSceneObjectGeometry(ogreFurShader_, viewProj, obj, 0.0f, 0);
            }
            ++lastDrawnCount_;
        } else if (!obj.instanceFrames.empty()) {
            if (const InstanceFrame* iframe = obj.FindInstanceFrame(obj.evaluatedFrame)) {
                const Shader& sh = ogreMode ? ogreInstancedLitShader_ : instancedLitShader_;
                sh.Bind();
                sh.SetInt("uWireframe", wireframe ? 1 : 0);
                sh.SetVec3("uWireframeColor", wireColorFor(obj, isSelected));
                if (ogreMode) {
                    bindOgreSurface(sh, obj, surf, 0);
                } else {
                    const glm::vec3 color = isSelected ? glm::min(obj.color + glm::vec3(0.07f), glm::vec3(1.0f)) : obj.color;
                    sh.SetVec3("uCameraPos", camPos);
                    sh.SetVec3("uBaseColor", color);
                    sh.SetFloat("uAlpha", 1.0f);
                    sh.SetInt("uUseVertColor", 0);
                    sh.SetInt("uHasColorTex", 0);
                    UploadLightsToShader(sh, scene);
                }
                DrawInstancedMesh(sh, viewProj, scene, obj, *iframe, 1.0f, cullActive ? &viewFrustum : nullptr, cullMargin);
            }
        } else {
            const Shader& sh = ogreMode ? ogreLitShader_ : litShader_;
            sh.Bind();
            sh.SetInt("uWireframe", wireframe ? 1 : 0);
            sh.SetVec3("uWireframeColor", wireColorFor(obj, isSelected));
            GLuint bakedVbo = 0;
            if (ogreMode && surf.useLightBaker) {
                auto bit = bakedBuffers_.find(obj.id);
                if (bit != bakedBuffers_.end()) bakedVbo = bit->second.vbo;
            }
            if (ogreMode) {
                sh.SetInt("uUseVertColor", (obj.shape == ShapeType::Character || obj.shape == ShapeType::Npc) ? 1 : 0);
                bindOgreSurface(sh, obj, surf, bakedVbo);
            } else {
                bindNormalBaseSurface(sh, obj, surf, isSelected);
            }
            if (obj.boge.enabled && obj.boge.runtimeFractured) {
                if (!obj.boge.renderChunks.empty()) {
                    const glm::vec3 extColor = ogreMode
                        ? (surf.hasCustomSurface ? surf.color : obj.color)
                        : (isSelected ? glm::min(obj.color + glm::vec3(0.07f), glm::vec3(1.0f)) : obj.color);
                    if (!ogreMode) sh.SetInt("uHasColorTex", 0);
                    DrawBogeChunks(sh, viewProj, obj, extColor, cullActive ? &viewFrustum : nullptr, cullMargin);
                    ++lastDrawnCount_;
                }
            } else {
                DrawSceneObjectGeometry(sh, viewProj, obj, 0.0f, bakedVbo);
                ++lastDrawnCount_;
            }
        }

        if (isSelected) {
            glDisable(GL_STENCIL_TEST);
        }

        if (obj.shape == ShapeType::Mesh && obj.grass.enabled) {
            DrawGrassForObject(
                viewProj,
                camPos,
                ogreMode,
                scene,
                obj,
                elapsedSeconds,
                (cullActive && !isolatedAny) ? &viewFrustum : nullptr
            );
        }
    }

    if (wireframe) {
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        glDepthMask(GL_TRUE);
    }

    // 2. Translucent Grid, Curves, Light Gizmos, Transform Guides, FEGO Fluids, Rain & Paint Brush
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    if (!playMode && !isolatedAny) {
        DrawZAxis(viewProj);
        for (const auto& obj : scene.objects) {
            const bool isSel = (obj.id != 0 && obj.id == selectedObjectId);
            if (obj.shape == ShapeType::Curve) {
                DrawCurveObject(viewProj, obj, isSel);
            } else if (obj.shape == ShapeType::Light) {
                DrawLightGizmo(viewProj, obj, isSel);
            } else if (obj.shape == ShapeType::Trigger) {
                DrawTriggerVolume(viewProj, obj, isSel);
            } else if (obj.shape == ShapeType::Audio) {
                DrawAudioGizmo(viewProj, obj, isSel);
            } else if (obj.shape == ShapeType::GodRay) {
                DrawGodRayGizmo(viewProj, obj, isSel);
            } else if (obj.shape == ShapeType::Fluid && obj.fluid.role != FegoFluidRole::Container) {
                DrawFegoFluidObject(viewProj, camPos, ogreMode, scene, obj, isSel, playMode);
            }
        }
        DrawGrid(viewProj, camPos);
    } else if (!playMode && isolatedAny) {
        DrawGrid(viewProj, camPos);
    }

    if (!transparentQueue.empty() && !isolatedAny) {
        if (wireframe) {
            glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
        }
        glDepthMask(GL_FALSE);
        for (const SceneObject* tObj : transparentQueue) {
            const bool isSelected = (tObj->id != 0 && tObj->id == selectedObjectId);
            if (tObj->shape == ShapeType::Fluid) {
                DrawFegoFluidObject(viewProj, camPos, ogreMode, scene, *tObj, isSelected, playMode);
                continue;
            }
            if (isSelected && !wireframe) {
                glEnable(GL_STENCIL_TEST);
                glStencilFunc(GL_ALWAYS, 1, 0xFF);
                glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
                glStencilMask(0xFF);
            }
            EvaluatedOgreSurface surf = materials.EvaluateSurface(tObj->materialId);
            if (!surf.hasCustomSurface && tObj->pegoType == PegoPhysicsType::WaterVolume) {
                surf.hasCustomSurface = true;
                surf.surfaceType = OgreNodeType::Water;
                surf.color = glm::vec3(0.08f, 0.36f, 0.58f);
                surf.secondaryColor = glm::vec3(0.24f, 0.68f, 0.88f);
                surf.alpha = 0.52f;
                surf.alphaMode = GsAlphaMode::AlphaBlend;
                surf.roughness = 0.08f;
                surf.gsSpecular = 0.72f;
                surf.paramA = 0.45f;
                surf.paramB = 1.15f;
                surf.paramC = 0.65f;
            }
            ogreLitShader_.Bind();
            ogreLitShader_.SetInt("uWireframe", wireframe ? 1 : 0);
            ogreLitShader_.SetVec3("uWireframeColor", wireColorFor(*tObj, isSelected));
            ogreLitShader_.SetInt("uUseVertColor", (tObj->shape == ShapeType::Character || tObj->shape == ShapeType::Npc) ? 1 : 0);
            bindOgreSurface(ogreLitShader_, *tObj, surf, 0);
            const bool isWater = (tObj->pegoType == PegoPhysicsType::WaterVolume) && !wireframe;
            if (isWater) {
                glEnable(GL_CULL_FACE);
                glCullFace(GL_BACK);
            }
            DrawSceneObjectGeometry(ogreLitShader_, viewProj, *tObj, 0.0f, 0);
            if (isWater) {
                glDisable(GL_CULL_FACE);
            }
            if (isSelected && !wireframe) glDisable(GL_STENCIL_TEST);
        }
        glDepthMask(GL_TRUE);
        if (wireframe) {
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        }
    }

    if (!godRayQueue.empty() && !isolatedAny) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        for (const SceneObject* grObj : godRayQueue) {
            DrawGodRayVolume(viewProj, camPos, ogreMode, scene, *grObj, elapsedSeconds);
        }
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_TRUE);
    }

    if (!isolatedAny && scene.rain.enabled) {
        DrawPs2Rain(viewProj, camPos, scene, elapsedSeconds);
    }

    if (paintIsolated && guide.brushRingActive) {
        DrawPaintBrushRing(viewProj, guide);
    }

    if (matAssignIsolated && matAssignObj != nullptr) {
        DrawMaterialAssignerOverlay(viewProj, scene, *matAssignObj, guide);
    }

    if (!playMode && !isolatedAny) {
        DrawTransformGuide(viewProj, guide);
    }

    // 3. Subtle depth-tested selection silhouette outline (skipped in wireframe since selection is highlighted in orange lines)
    if (!playMode && !isolatedAny && !wireframe && selectedObj != nullptr &&
        selectedObj->shape != ShapeType::Curve && selectedObj->shape != ShapeType::Empty &&
        selectedObj->shape != ShapeType::Fluid && selectedObj->shape != ShapeType::Trigger &&
        selectedObj->shape != ShapeType::GodRay) {
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(GL_NOTEQUAL, 1, 0xFF);
        glStencilMask(0x00);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_FALSE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        const glm::vec2 vpSize(static_cast<float>(targetWidth), static_cast<float>(targetHeight));
        if (!selectedObj->instanceFrames.empty()) {
            if (const InstanceFrame* iframe = selectedObj->FindInstanceFrame(selectedObj->evaluatedFrame)) {
                instancedOutlineShader_.Bind();
                instancedOutlineShader_.SetVec2("uViewportSize", vpSize);
                instancedOutlineShader_.SetFloat("uOutlinePixels", 1.85f);
                instancedOutlineShader_.SetVec4("uColor", glm::vec4(1.0f, 0.64f, 0.20f, 0.62f));
                DrawInstancedMesh(instancedOutlineShader_, viewProj, scene, *selectedObj, *iframe, 1.0f, nullptr, 0.0f);
                instancedOutlineShader_.SetFloat("uOutlinePixels", 0.0f);
            }
        } else {
            outlineShader_.Bind();
            outlineShader_.SetVec2("uViewportSize", vpSize);
            outlineShader_.SetFloat("uOutlinePixels", 1.85f);
            outlineShader_.SetVec4("uColor", glm::vec4(1.0f, 0.64f, 0.20f, 0.62f));
            DrawSceneObjectGeometry(outlineShader_, viewProj, *selectedObj, 0.0f, 0);
            outlineShader_.SetFloat("uOutlinePixels", 0.0f);
        }

        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LESS);
        glStencilMask(0xFF);
        glDisable(GL_STENCIL_TEST);
    }

    // 4. 3D Cursor at world origin (0, 0, 0)
    if (!playMode) {
        DrawCursor3D(viewProj, targetWidth, targetHeight);
    }

    glDisable(GL_BLEND);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void Renderer::RenderScene(
    const Camera& camera,
    int fullFramebufferWidth,
    int fullFramebufferHeight,
    const ViewportRect& viewport,
    const Scene& scene,
    const OgreMaterialLibrary& materials,
    const TextureManager& textures,
    uint32_t selectedObjectId,
    RenderMode mode,
    float elapsedSeconds,
    float ogreBloomIntensity,
    float ogreBlurIntensity,
    const TransformGuideOverlay& guide,
    bool playMode
) {
    if (fullFramebufferWidth <= 0 || fullFramebufferHeight <= 0 ||
        viewport.width <= 0 || viewport.height <= 0) {
        return;
    }

    RenderRainOcclusionMap(camera.Position(), scene);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, fullFramebufferWidth, fullFramebufferHeight);
    glClearColor(0.08f, 0.09f, 0.11f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    if (mode == RenderMode::Normal) {
        glViewport(viewport.x, viewport.y, viewport.width, viewport.height);
        RenderWorldContents(camera, viewport.width, viewport.height, scene, materials, textures, selectedObjectId, false, elapsedSeconds, guide, playMode);
        return;
    }

    const auto& og = scene.ogreSettings;
    constexpr int kPs2VerticalLines = 448;
    const float aspect = static_cast<float>(viewport.width) / static_cast<float>(viewport.height);
    float widthScale = 1.0f;
    switch (og.gsResolution) {
    case OgreGsResolutionMode::Ntsc512x448i:      widthScale = 0.80f; break;
    case OgreGsResolutionMode::Ntsc640x448i:      widthScale = 1.00f; break;
    case OgreGsResolutionMode::Progressive640x448p: widthScale = 1.00f; break;
    case OgreGsResolutionMode::Wide800x448:       widthScale = 1.25f; break;
    }
    const int gsW = std::clamp(static_cast<int>(std::round(kPs2VerticalLines * aspect * widthScale)), 256, 1280);
    const int gsH = kPs2VerticalLines;

    EnsureOgreFramebuffer(gsW, gsH);

    // Camera screen-space velocity for PS2 accumulation motion blur
    const glm::mat4 curViewProj = camera.ProjectionMatrix(aspect) * camera.ViewMatrix();
    glm::vec2 motionVec(0.0f);
    if (hasPrevOgreViewProj_) {
        const glm::vec3 refWorld = camera.Target();
        const glm::vec4 curClip = curViewProj * glm::vec4(refWorld, 1.0f);
        const glm::vec4 prevClip = prevOgreViewProj_ * glm::vec4(refWorld, 1.0f);
        if (std::abs(curClip.w) > 1e-4f && std::abs(prevClip.w) > 1e-4f) {
            const glm::vec2 curNdc(curClip.x / curClip.w, curClip.y / curClip.w);
            const glm::vec2 prevNdc(prevClip.x / prevClip.w, prevClip.y / prevClip.w);
            motionVec = (curNdc - prevNdc) * 0.5f;
        }
    }

    glBindFramebuffer(GL_FRAMEBUFFER, ogreFbo_);
    glViewport(0, 0, gsW, gsH);
    RenderWorldContents(camera, gsW, gsH, scene, materials, textures, selectedObjectId, true, elapsedSeconds, guide, playMode);

    // Quarter-res PS2 Bloom extract & blur pass
    const float effBloom = std::max(ogreBloomIntensity, og.bloomIntensity);
    const int bw = std::max(gsW / 4, 64);
    const int bh = std::max(gsH / 4, 64);
    if (effBloom > 0.005f) {
        glBindFramebuffer(GL_FRAMEBUFFER, ogreBloomFbo_);
        glViewport(0, 0, bw, bh);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_STENCIL_TEST);
        ogreBloomShader_.Bind();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, ogreColorTex_);
        ogreBloomShader_.SetInt("uGsTexture", 0);
        ogreBloomShader_.SetVec2("uGsResolution", glm::vec2(static_cast<float>(gsW), static_cast<float>(gsH)));
        ogreBloomShader_.SetFloat("uBloomThreshold", og.bloomThreshold);
        ogreBloomShader_.SetFloat("uBloomTintWarmth", og.bloomTintWarmth);
        glBindVertexArray(gridVao_);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glBindVertexArray(0);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(viewport.x, viewport.y, viewport.width, viewport.height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);

    ogreCrtShader_.Bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, ogreColorTex_);
    ogreCrtShader_.SetInt("uGsTexture", 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, ogreBloomTex_);
    ogreCrtShader_.SetInt("uBloomTexture", 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, ogreHistoryTex_);
    ogreCrtShader_.SetInt("uHistoryTexture", 2);
    ogreCrtShader_.SetVec2("uGsResolution", glm::vec2(static_cast<float>(gsW), static_cast<float>(gsH)));
    ogreCrtShader_.SetVec2("uOutputResolution", glm::vec2(static_cast<float>(viewport.width), static_cast<float>(viewport.height)));
    ogreCrtShader_.SetFloat("uTime", elapsedSeconds);
    ogreCrtShader_.SetFloat("uBloomIntensity", effBloom);
    ogreCrtShader_.SetFloat("uBlurIntensity", std::max(ogreBlurIntensity, og.defocusBlur));
    ogreCrtShader_.SetFloat("uMotionBlur", og.motionBlurAmount);
    ogreCrtShader_.SetVec2("uMotionVec", motionVec);
    ogreCrtShader_.SetInt("uHasHistory", (hasPrevOgreViewProj_ && ogreHistoryTex_ != 0) ? 1 : 0);
    ogreCrtShader_.SetFloat("uInterlaceScanlines", og.interlaceScanlines);
    ogreCrtShader_.SetFloat("uCrtCurvature", og.crtCurvature);
    ogreCrtShader_.SetFloat("uRcaChroma", og.rcaCompositeChroma);

    glBindVertexArray(gridVao_);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);

    // Capture current GS color buffer into history texture for next frame's accumulation motion blur
    if (ogreHistoryTex_ != 0 && ogreFbo_ != 0) {
        glBindFramebuffer(GL_FRAMEBUFFER, ogreFbo_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, ogreHistoryTex_);
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, gsW, gsH);
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    prevOgreViewProj_ = curViewProj;
    hasPrevOgreViewProj_ = true;
}

void Renderer::DrawGrid(const glm::mat4& viewProj, const glm::vec3& cameraPos) {
    glDepthMask(GL_TRUE);
    gridShader_.Bind();
    gridShader_.SetMat4("uInvViewProj", glm::inverse(viewProj));
    gridShader_.SetMat4("uViewProj", viewProj);
    gridShader_.SetVec3("uCameraPos", cameraPos);

    glBindVertexArray(gridVao_);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
}

void Renderer::DrawZAxis(const glm::mat4& viewProj) {
    glLineWidth(1.25f);
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetMat4("uModel", glm::mat4(1.0f));
    lineShader_.SetVec4("uColor", glm::vec4(0.29f, 0.54f, 0.94f, 0.32f));

    glBindVertexArray(axisVao_);
    glDrawArrays(GL_LINES, 0, 2);
    glBindVertexArray(0);
    glLineWidth(1.0f);
}

void Renderer::DrawCursor3D(const glm::mat4& viewProj, int width, int height) {
    cursorShader_.Bind();
    cursorShader_.SetMat4("uViewProj", viewProj);
    cursorShader_.SetVec3("uWorldPos", glm::vec3(0.0f, 0.0f, 0.0f));
    cursorShader_.SetVec2("uViewportSize", glm::vec2(static_cast<float>(width), static_cast<float>(height)));

    glDepthMask(GL_FALSE);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_GREATER);
    cursorShader_.SetFloat("uAlphaScale", 0.48f);
    glLineWidth(1.6f);
    glBindVertexArray(cursorRingVao_);
    glDrawArrays(GL_LINES, 0, cursorRingVertexCount_);
    glBindVertexArray(cursorCrossVao_);
    glDrawArrays(GL_LINES, 0, cursorCrossVertexCount_);

    glDepthFunc(GL_LEQUAL);
    cursorShader_.SetFloat("uAlphaScale", 1.0f);
    glBindVertexArray(cursorRingVao_);
    glDrawArrays(GL_LINES, 0, cursorRingVertexCount_);
    glBindVertexArray(cursorCrossVao_);
    glDrawArrays(GL_LINES, 0, cursorCrossVertexCount_);

    glBindVertexArray(0);
    glLineWidth(1.0f);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
}

} // namespace oge
