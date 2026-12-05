#pragma once

// GLSL sources of every Normal / OGRE shader program (compiled in Renderer::Initialize).
// Moved verbatim from src/render/renderer.cpp during the Step 3 reorganisation (no behaviour change).

namespace oge::render_detail {

inline constexpr const char* kLitVertexShader = R"(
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

inline constexpr const char* kInstancedLitVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in mat4 aInstanceMatrix;
layout (location = 7) in vec2 aTexCoord;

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
    vTexCoord = aTexCoord;
    gl_Position = uViewProj * worldPos;
}
)";

inline constexpr const char* kLitFragmentShader = R"(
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
// Shared OGRE Emotion Engine VU1 lighting chunk (injected into OGRE vertex shaders at "#pragma oge_lighting").
// PS2 titles lit per vertex on VU1: hemisphere ambient + N lights clamped and summed, then the GS modulated
// the texture by that vertex colour. Here the light marked for the shadow map is kept apart so the pixel
// stage can attenuate only that light, and the dominant light direction feeds specular / clear coat / glints.
inline constexpr const char* kOgreLightingGlsl = R"(
uniform int uLightCount;
uniform vec3 uLightPos[8];
uniform vec3 uLightDir[8];
uniform vec3 uLightColor[8];
uniform vec4 uLightParams[8];     // x=type (0 point, 1 sun, 2 spot, 3 area), y=intensity, z=range, w=spot outer cos
uniform float uLightSpotInner[8]; // spot inner cos (from Spot Blend)
uniform vec3 uAmbientSky;
uniform vec3 uAmbientGround;
uniform int uShadowLightIndex;    // -1 = no shadow-mapped light
uniform vec3 uHourTint = vec3(1.0); // Day and night for scenes without lights

const vec3 kOgreDefaultKeyDir = vec3(0.5550, -0.4843, 0.8274);

float OgreLightAttenuation(int i, vec3 worldPos, out vec3 L) {
    int lType = int(uLightParams[i].x + 0.5);
    float intensity = uLightParams[i].y;
    if (lType == 1) {
        L = normalize(-uLightDir[i]);
        return intensity * 0.16;
    }
    float rangeM = max(uLightParams[i].z, 0.5);
    vec3 diff = uLightPos[i] - worldPos;
    float dist = length(diff);
    L = dist > 1e-4 ? (diff / dist) : vec3(0.0, 0.0, 1.0);
    float rNorm = clamp(1.0 - dist / rangeM, 0.0, 1.0);
    float atten = (intensity / (1.0 + 0.22 * dist * dist)) * (rNorm * rNorm);
    if (lType == 2) {
        float cosT = dot(-L, normalize(uLightDir[i]));
        float outerC = uLightParams[i].w;
        float innerC = max(uLightSpotInner[i], outerC + 0.001);
        atten *= smoothstep(outerC, innerC, cosT);
    } else if (lType == 3) {
        atten *= max(dot(-L, normalize(uLightDir[i])), 0.0);
    }
    return atten;
}

void ComputeEmotionEngineLighting(
    vec3 worldPos, vec3 N,
    out vec3 baseLight, out vec3 shadowLight, out vec3 keyDir, out vec3 keyColor
) {
    float hemi = N.z * 0.5 + 0.5;
    baseLight = mix(uAmbientGround, uAmbientSky, hemi);
    shadowLight = vec3(0.0);

    if (uLightCount == 0) {
        vec3 fillDir = normalize(vec3(-0.65, 0.55, 0.25));
        baseLight += max(dot(N, kOgreDefaultKeyDir), 0.0) * vec3(0.88, 0.84, 0.75) * uHourTint;
        baseLight += max(dot(N, fillDir), 0.0) * vec3(0.24, 0.29, 0.42) * uHourTint;
        keyDir = kOgreDefaultKeyDir;
        keyColor = vec3(1.0);
        return;
    }

    vec3 keyAccum = vec3(0.0);
    vec3 colorAccum = vec3(0.0);
    for (int i = 0; i < uLightCount && i < 8; ++i) {
        vec3 L;
        float atten = OgreLightAttenuation(i, worldPos, L);
        if (atten <= 1e-5) continue;
        vec3 contrib = uLightColor[i] * (max(dot(N, L), 0.0) * atten);
        if (i == uShadowLightIndex) {
            shadowLight += contrib;
        } else {
            baseLight += contrib;
        }
        float w = atten * dot(uLightColor[i], vec3(0.299, 0.587, 0.114));
        keyAccum += L * w;
        colorAccum += uLightColor[i] * atten;
    }
    keyDir = (length(keyAccum) > 1e-4) ? normalize(keyAccum) : kOgreDefaultKeyDir;
    keyColor = colorAccum;
}
)";

inline constexpr const char* kOgreLitVertexShader = R"(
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
uniform float uFogRangeMeters;
uniform int uUseBakedLight;
uniform mat4 uShadowViewProj;

#pragma oge_lighting

out vec3 vWorldPos;
out vec3 vWorldNormal;
out vec3 vLocalPos;
out vec3 vLocalNormal;
out vec3 vVertexLight;
out vec3 vShadowLight;
out vec3 vKeyDir;
out vec3 vKeyColor;
out vec4 vShadowCoord;
out vec3 vVertColor;
out vec2 vTexCoord;
out float vFogFactor;

void main() {
    vec4 worldPos = uModel * vec4(aPos, 1.0);
    vec3 N = normalize(mat3(transpose(inverse(uModel))) * aNormal);

    vWorldPos = worldPos.xyz;
    vWorldNormal = N;
    vLocalPos = aPos;
    vLocalNormal = normalize(aNormal);
    vVertColor = aColor;
    vTexCoord = aTexCoord;
    vShadowCoord = uShadowViewProj * worldPos;

    vec3 baseLight;
    vec3 shadowLight;
    ComputeEmotionEngineLighting(worldPos.xyz, N, baseLight, shadowLight, vKeyDir, vKeyColor);
    if (uUseBakedLight == 1) {
        // Baked vertex colours already contain every light and its raytraced shadows
        vVertexLight = aBakedLight;
        vShadowLight = vec3(0.0);
    } else {
        vVertexLight = baseLight;
        vShadowLight = shadowLight;
    }

    float dist = length(uCameraPos - worldPos.xyz);
    vFogFactor = clamp((dist - uFogStartMeters) / max(uFogRangeMeters, 1.0), 0.0, 1.0);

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

inline constexpr const char* kOgreInstancedLitVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in mat4 aInstanceMatrix;
layout (location = 7) in vec2 aTexCoord;

uniform mat4 uViewProj;
uniform mat4 uModel;
uniform float uLocalScale;
uniform vec3 uCameraPos;
uniform vec2 uGsResolution;
uniform float uVertexSnapJitter;
uniform float uFogStartMeters;
uniform float uFogRangeMeters;
uniform mat4 uShadowViewProj;

#pragma oge_lighting

out vec3 vWorldPos;
out vec3 vWorldNormal;
out vec3 vLocalPos;
out vec3 vLocalNormal;
out vec3 vVertexLight;
out vec3 vShadowLight;
out vec3 vKeyDir;
out vec3 vKeyColor;
out vec4 vShadowCoord;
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
    vTexCoord = aTexCoord;
    vShadowCoord = uShadowViewProj * worldPos;

    // Same VU1 light model as single meshes (range falloff + spot cone), so instances match their neighbours
    ComputeEmotionEngineLighting(worldPos.xyz, N, vVertexLight, vShadowLight, vKeyDir, vKeyColor);

    float dist = length(uCameraPos - worldPos.xyz);
    vFogFactor = clamp((dist - uFogStartMeters) / max(uFogRangeMeters, 1.0), 0.0, 1.0);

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

inline constexpr const char* kOgreLitFragmentShader = R"(
#version 330 core
in vec3 vWorldPos;
in vec3 vWorldNormal;
in vec3 vLocalPos;
in vec3 vLocalNormal;
in vec3 vVertexLight;
in vec3 vShadowLight;
in vec3 vKeyDir;
in vec3 vKeyColor;
in vec4 vShadowCoord;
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
// Rain shelter: surfaces hidden from the rain (under roofs, indoors) stay dry
uniform sampler2D uRainDepthTex;
uniform mat4 uRainViewProj;
uniform int uHasRainOcclusion;

float RainExposure() {
    if (uHasRainOcclusion == 0) return 1.0;
    vec4 c = uRainViewProj * vec4(vWorldPos, 1.0);
    vec3 p = (c.xyz / max(c.w, 1e-5)) * 0.5 + 0.5;
    if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0 || p.z < 0.0 || p.z > 1.0) return 1.0;
    float occ = texture(uRainDepthTex, p.xy).r;
    return (p.z > occ + 0.004) ? 0.0 : 1.0;
}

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

// Real-time shadow map (first Sun/Spot light with Cast Shadows)
uniform int uShadowEnabled;
uniform sampler2DShadow uShadowMap;
uniform vec2 uShadowTexel;
uniform float uShadowStrength;
uniform float uShadowSoftness;
uniform float uShadowBias;
uniform vec4 uShadowLightVec; // xyz = direction to light (w=0) or light position (w=1)

// NOGE: per-pixel physically based light (the OGRE vertex light is not used)
uniform int uNoge;
uniform float uNogeDoll;   // Characters: soft wrap light, warm terminator and a gentle rim
uniform float uNogeSpec;
uniform float uNogeSky;
uniform float uNogeSun;

#pragma oge_lighting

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

// Dithered 4-tap PCF on a low-res depth map: the ordered Bayer rotation mimics the GS DTHE look
// instead of the smooth blur of modern filtering, keeping shadow edges PS2-crisp.
float SampleShadowVisibility(vec3 N) {
    if (uShadowEnabled != 1 || vShadowCoord.w <= 1e-5) return 1.0;
    vec3 p = vShadowCoord.xyz / vShadowCoord.w * 0.5 + 0.5;
    if (p.z >= 1.0 || p.x <= 0.0 || p.y <= 0.0 || p.x >= 1.0 || p.y >= 1.0) return 1.0;
    vec3 toLight = (uShadowLightVec.w > 0.5) ? normalize(uShadowLightVec.xyz - vWorldPos) : normalize(uShadowLightVec.xyz);
    float ndl = clamp(dot(N, toLight), 0.0, 1.0);
    if (ndl <= 0.0) return 1.0; // Back-facing to the light: already unlit by N.L, avoid acne
    float bias = uShadowBias * (1.0 + 3.0 * (1.0 - ndl));
    float ang = (Bayer4x4(ivec2(gl_FragCoord.xy)) + 0.5) * 6.2831853;
    float c = cos(ang);
    float s = sin(ang);
    vec2 radius = uShadowTexel * (0.75 + uShadowSoftness * 2.5);
    vec2 taps[4] = vec2[4](vec2(-0.7, -0.35), vec2(0.35, -0.7), vec2(0.7, 0.35), vec2(-0.35, 0.7));
    float lit = 0.0;
    for (int i = 0; i < 4; ++i) {
        vec2 o = vec2(c * taps[i].x - s * taps[i].y, s * taps[i].x + c * taps[i].y) * radius;
        lit += texture(uShadowMap, vec3(p.xy + o, p.z - bias));
    }
    return lit * 0.25;
}

// Tangent frame from screen-space derivatives (no stored tangents needed), so tangent-space normal maps
// follow the real surface orientation and UV direction on any mesh.
vec3 PerturbNormal(vec3 N, vec2 uv, vec3 nMap, float strength) {
    vec3 dp1 = dFdx(vWorldPos);
    vec3 dp2 = dFdy(vWorldPos);
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float maxLen = max(dot(T, T), dot(B, B));
    if (maxLen < 1e-12) {
        return normalize(N + vec3(nMap.x, nMap.y, 0.0) * strength * 0.75);
    }
    float invmax = inversesqrt(maxLen);
    vec3 tsN = vec3(nMap.xy * strength, max(nMap.z, 0.05));
    return normalize(T * invmax * tsN.x + B * invmax * tsN.y + N * tsN.z);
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

// NOGE soft shadows: 12 fixed Poisson taps, each a hardware 2x2 comparison, so the edge is smooth and stable.
float NogeShadow(vec3 N) {
    if (uShadowEnabled != 1 || vShadowCoord.w <= 1e-5) return 1.0;
    vec3 p = vShadowCoord.xyz / vShadowCoord.w * 0.5 + 0.5;
    if (p.z >= 1.0 || p.x <= 0.0 || p.y <= 0.0 || p.x >= 1.0 || p.y >= 1.0) return 1.0;
    vec3 toLight = (uShadowLightVec.w > 0.5) ? normalize(uShadowLightVec.xyz - vWorldPos) : normalize(uShadowLightVec.xyz);
    float ndl = clamp(dot(N, toLight), 0.0, 1.0);
    float bias = uShadowBias * (1.0 + 2.5 * (1.0 - ndl));
    vec2 radius = uShadowTexel * (1.0 + uShadowSoftness * 3.5);
    const vec2 kDisk[12] = vec2[12](vec2(-0.326, -0.406), vec2(-0.840, -0.074), vec2(-0.696, 0.457), vec2(-0.203, 0.621),
                                    vec2(0.962, -0.195), vec2(0.473, -0.480), vec2(0.519, 0.767), vec2(0.185, -0.893),
                                    vec2(0.507, 0.064), vec2(0.896, 0.412), vec2(-0.322, -0.933), vec2(-0.792, -0.598));
    float lit = 0.0;
    for (int i = 0; i < 12; ++i) lit += texture(uShadowMap, vec3(p.xy + kDisk[i] * radius, p.z - bias));
    vec2 e = smoothstep(vec2(0.0), vec2(0.06), min(p.xy, 1.0 - p.xy)); // Fades out at the border of the map
    return mix(1.0, lit / 12.0, e.x * e.y);
}

vec3 NogeShade(vec3 N, vec3 V, vec3 albedo, float rough, float metal, float shadowVis) {
    rough = clamp(rough, 0.04, 1.0);
    float a = rough * rough, a2 = a * a;
    float NdV = max(dot(N, V), 1e-3);
    vec3 F0 = mix(vec3(0.04), albedo, metal);
    vec3 diffAlbedo = albedo * (1.0 - metal);
    float wrap = 0.5 * uNogeDoll;
    vec3 col = vec3(0.0);
    int count = uLightCount;
    for (int i = 0; i < 9; ++i) {
        vec3 L;
        vec3 radiance;
        float shadow = 1.0;
        if (count == 0) { // Scenes without lights: the same key and fill as OGRE
            if (i > 1) break;
            L = i == 0 ? kOgreDefaultKeyDir : normalize(vec3(-0.65, 0.55, 0.25));
            radiance = (i == 0 ? vec3(0.88, 0.84, 0.75) : vec3(0.24, 0.29, 0.42)) * uHourTint;
        } else {
            if (i >= count || i >= 8) break;
            float atten = OgreLightAttenuation(i, vWorldPos, L);
            if (atten <= 1e-5) continue;
            if (int(uLightParams[i].x + 0.5) == 1) atten *= uNogeSun;
            radiance = uLightColor[i] * atten;
            if (i == uShadowLightIndex) shadow = mix(1.0, shadowVis, clamp(uShadowStrength, 0.0, 1.0));
        }
        float ndlRaw = dot(N, L);
        float NdL = max(ndlRaw, 0.0);
        float diffuse = max((ndlRaw + wrap) / (1.0 + wrap), 0.0);
        vec3 H = normalize(L + V);
        float NdH = max(dot(N, H), 0.0);
        float VdH = max(dot(V, H), 0.0);
        float d = NdH * NdH * (a2 - 1.0) + 1.0;
        float D = a2 / (3.14159265 * d * d);
        float vis = 0.5 / max(NdL * sqrt(NdV * NdV * (1.0 - a2) + a2) + NdV * sqrt(NdL * NdL * (1.0 - a2) + a2), 1e-4);
        vec3 F = F0 + (1.0 - F0) * pow(1.0 - VdH, 5.0);
        vec3 spec = min(D * vis * 3.14159265, 24.0) * F * NdL * uNogeSpec;
        vec3 kd = (1.0 - F) * diffAlbedo;
        vec3 warm = albedo * vec3(1.0, 0.55, 0.42) * max(diffuse - NdL, 0.0) * 0.45 * uNogeDoll; // Light under the skin
        col += (kd * diffuse + warm + spec) * radiance * shadow;
    }
    // Light of the sky and the ground, and their reflection
    float hemi = N.z * 0.5 + 0.5;
    vec3 sky = mix(uAmbientGround, uAmbientSky, hemi) * uNogeSky;
    vec3 Fa = F0 + (max(vec3(1.0 - rough), F0) - F0) * pow(1.0 - NdV, 5.0);
    vec3 R = reflect(-V, N);
    // Reflection: the HDRI of the scene, or the sky and the ground around it
    vec3 env = uHasEnvTex == 1 ? SampleEnvMap(R) : mix(uAmbientGround * 1.6 + vec3(0.05), uAmbientSky * 2.4 + vec3(0.12), smoothstep(-0.25, 0.35, R.z)) * uHourTint;
    env = mix(env, sky * 1.6 + vec3(0.04), rough * 0.7); // A rough surface sees a blurred world
    col += diffAlbedo * sky * (1.0 - Fa * 0.5) + env * Fa * (1.0 - rough * 0.6) * uNogeSpec;
    // Gentle rim that separates the figure from the background
    col += mix(uAmbientSky, vec3(1.0), 0.5) * pow(1.0 - NdV, 3.0) * 0.35 * uNogeDoll * uNogeSky;
    return col;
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

    // Split VU1 lighting: everything except the shadow-mapped light, plus that light attenuated by the map
    float shadowVis = (uUseBakedLight == 1) ? 1.0 : SampleShadowVisibility(N);
    float shadowMul = mix(1.0, shadowVis, clamp(uShadowStrength, 0.0, 1.0));
    vec3 vertexLight = vVertexLight + vShadowLight * shadowMul;
    float keyLum = dot(vKeyColor, vec3(0.299, 0.587, 0.114));
    float shadowShare = clamp(dot(vShadowLight, vec3(0.333)) / max(dot(vertexLight + vShadowLight * (1.0 - shadowMul), vec3(0.333)), 1e-3) * 1.5, 0.0, 1.0);
    float specShadow = mix(1.0, shadowMul, shadowShare);
    vec3 keyDir = normalize(vKeyDir);
    // Highlight strength follows the real dominant light (capped like a GS 8-bit channel at 2x overbright)
    float keyStrength = clamp(keyLum, 0.0, 1.25) * specShadow;
    vec3 keyTint = mix(vec3(1.0), vKeyColor / max(max(vKeyColor.r, max(vKeyColor.g, vKeyColor.b)), 1e-3), 0.5);

    vec3 outColor = uBaseColor * vertexLight;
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
            effN = PerturbNormal(N, uv, nMap, uNormalStrength);
        }

        vec3 contrastLight = pow(max(vertexLight, vec3(0.01)), vec3(uShadowContrast));
        if (uNoge == 1 && uUseBakedLight == 0) {
            float wet = uRainWetness > 0.0 ? uRainWetness * RainExposure() : 0.0;
            outColor = NogeShade(effN, V, albedo, mix(rough, 0.12, wet), uMetallic, NogeShadow(effN)) * (1.0 - uRainFog * 0.22);
        } else if (uUseBakedLight == 1) {
            outColor = albedo * contrastLight;
        } else {
            vec3 H = normalize(keyDir + V);
            float specPow = mix(64.0, 6.0, rough);
            float specScale = uGsSpecular * (1.0 - rough * 0.6) + (uRainWetness > 0.0 ? uRainWetness * RainExposure() : 0.0) * 0.28;
            float spec = pow(max(dot(effN, H), 0.0), specPow) * specScale * keyStrength;
            float normalMod = (uHasNormalTex == 1) ? (0.7 + 0.35 * max(dot(effN, keyDir), 0.0)) : 1.0;

            // Tekken 5 / PoP wrap diffuse softening shadow terminator for skin & cloth warmth
            float wrapNdl = max((dot(effN, keyDir) + uWrapDiffuse) / (1.0 + uWrapDiffuse), 0.0);
            vec3 wrapFill = albedo * (wrapNdl * uWrapDiffuse * 0.42);
            outColor = albedo * contrastLight * (1.0 - uRainFog * 0.22) * normalMod + wrapFill * specShadow + keyTint * spec;
        }

        // Gran Turismo 4 / Wet Clear-Coat dual-lobe sharp varnish + env sheen
        if (uClearCoat > 0.01 && uNoge == 0) {
            vec3 H = normalize(keyDir + V);
            vec3 R = reflect(-V, effN);
            float fresnelCoat = pow(1.0 - max(dot(effN, V), 0.0), 4.0);
            float coatSpec = pow(max(dot(effN, H), 0.0), 112.0) * (uClearCoat * 1.15) * keyStrength;
            vec3 coatEnv = SampleEnvMap(R) * (fresnelCoat * uClearCoat * 0.62);
            outColor += keyTint * coatSpec + coatEnv;
        }

        // God of War II / Tekken 5 Emotion Engine Fresnel rim highlight
        if (uRimBoost > 0.01 && uNoge == 0) {
            float rim = pow(1.0 - max(dot(effN, V), 0.0), 2.6) * uRimBoost;
            outColor += mix(vec3(0.75, 0.84, 1.0), uBaseColor + vec3(0.28), 0.45) * (rim * 0.55);
        }
    } else if (uSurfaceType == 2) {
        // Metal: PS2 Sphere/Env Mapping + Fresnel + Anisotropic shine (+ optional color/roughness/normal textures)
        vec3 metalColor = uBaseColor;
        if (uHasColorTex == 1) {
            metalColor *= texture(uColorTex, uv, uTexLodBias).rgb;
        }
        float metalRough = uRoughness;
        if (uHasRoughTex == 1) {
            metalRough = clamp(metalRough * texture(uRoughTex, uv, uTexLodBias).r * 1.4, 0.03, 1.0);
        }
        vec3 mN = N;
        if (uHasNormalTex == 1) {
            vec3 nMap = texture(uNormalTex, uv, uTexLodBias).xyz * 2.0 - 1.0;
            mN = PerturbNormal(N, uv, nMap, uNormalStrength);
        }
        vec3 R = reflect(-V, mN);
        vec3 envCol = SampleEnvMap(R);
        float fresnel = pow(1.0 - max(dot(mN, V), 0.0), 3.0);
        vec3 tint = mix(vec3(1.0), metalColor, uMetallic);
        float roughBlur = mix(1.0, 0.45, metalRough);
        vec3 specEnv = envCol * tint * uGsSpecular * roughBlur;
        float aniso = pow(1.0 - abs(dot(mN, V)), 2.5) * uParamC * 0.25;
        vec3 Hm = normalize(keyDir + V);
        float metalSpec = pow(max(dot(mN, Hm), 0.0), mix(96.0, 10.0, metalRough)) * uGsSpecular * keyStrength;
        outColor = metalColor * vertexLight * (1.0 - uMetallic * 0.65) + specEnv + tint * (fresnel * 0.35 + aniso) + tint * keyTint * metalSpec;
        if (uNoge == 1) outColor = NogeShade(mN, V, metalColor, metalRough, max(uMetallic, 0.6), NogeShadow(mN)) + tint * aniso;
    } else if (uSurfaceType == 3) {
        // Glass: PS2 GS translucent Fresnel + env reflection
        vec3 R = reflect(-V, N);
        vec3 envCol = SampleEnvMap(R);
        float fresnel = pow(1.0 - max(dot(N, V), 0.0), 2.8) * uParamB;
        float spec = pow(max(dot(R, keyDir), 0.0), 42.0) * 0.85 * max(keyStrength, 0.35);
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
        float glint = pow(max(dot(R, keyDir), 0.0), 36.0) * uGsSpecular * max(keyStrength, 0.35);
        outColor = mix(waterCol * vertexLight, envCol, fresnel * 0.55) + keyTint * glint;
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
        outColor = uBaseColor * (0.45 + 0.55 * vertexLight);
        outAlpha = dens;
    }
    if (uAlphaMode == 2 && (uSurfaceType == 2 || uSurfaceType == 5)) {
        outAlpha = clamp(uAlpha, 0.0, 1.0);
    }

    // The chosen fog colour is used as-is (rain makes the haze slightly brighter and greyer)
    vec3 fogColor = mix(uFogColor * 0.85, mix(uFogColor, vec3(dot(uFogColor, vec3(0.333))), 0.4), clamp(uRainFog, 0.0, 1.0));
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
// SotC drew 6-8 alpha-tested shells offset along the normal; colour came from the per-vertex lighting
// (with baked AO) and the shells darkened toward the root. The shells here use the same VU1 light model,
// fog and GS output stage as every other OGRE surface so fur sits correctly in the scene lighting.
inline constexpr const char* kOgreFurVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;

uniform mat4 uViewProj;
uniform mat4 uModel;
uniform vec2 uGsResolution;
uniform vec3 uCameraPos;
uniform float uShellLayer;   // [0..1]
uniform float uFurLength;    // meters
uniform float uFurDroop;
uniform float uFogStartMeters;
uniform float uFogRangeMeters;

#pragma oge_lighting

out vec3 vLocalPos;
out vec3 vLocalNormal;
out vec3 vWorldNormal;
out vec3 vVertexLight;
out vec3 vKeyDir;
out float vShellLayer;
out float vFogFactor;

void main() {
    vec3 N = normalize(aNormal);
    vec3 worldN = normalize(mat3(transpose(inverse(uModel))) * N);
    vec4 worldPos = uModel * vec4(aPos, 1.0);

    // Extrude shell along normal + subtle gravity droop on outer layers (SotC shell technique)
    worldPos.xyz += worldN * (uShellLayer * uFurLength);
    worldPos.z -= (uShellLayer * uShellLayer) * uFurLength * uFurDroop;

    vec3 baseLight;
    vec3 shadowLight;
    vec3 keyColor;
    ComputeEmotionEngineLighting(worldPos.xyz, worldN, baseLight, shadowLight, vKeyDir, keyColor);
    vVertexLight = baseLight + shadowLight;

    vLocalPos = aPos;
    vLocalNormal = N;
    vWorldNormal = worldN;
    vShellLayer = uShellLayer;
    float dist = length(uCameraPos - worldPos.xyz);
    vFogFactor = clamp((dist - uFogStartMeters) / max(uFogRangeMeters, 1.0), 0.0, 1.0);

    vec4 clip = uViewProj * worldPos;
    vec2 snapGrid = max(uGsResolution, vec2(320.0, 224.0)) * 0.5;
    vec2 ndc = clip.xy / clip.w;
    ndc = floor(ndc * snapGrid + 0.5) / snapGrid;
    clip.xy = ndc * clip.w;
    gl_Position = clip;
}
)";

inline constexpr const char* kOgreFurFragmentShader = R"(
#version 330 core
in vec3 vLocalPos;
in vec3 vLocalNormal;
in vec3 vWorldNormal;
in vec3 vVertexLight;
in vec3 vKeyDir;
in float vShellLayer;
in float vFogFactor;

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
uniform float uShadowContrast;
uniform float uExposure;
uniform float uFogDensity;
uniform vec3 uFogColor;
uniform vec3 uColorGradeTint;
uniform float uGsDitherStrength;
uniform int uGs16BitQuantize;

out vec4 FragColor;

float Hash21(vec2 p) {
    p = fract(p * vec2(127.1, 311.7));
    p += dot(p, p + 34.5);
    return fract(p.x * p.y);
}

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

    // Per-strand tone variation + root occlusion (SotC baked AO in vertex colours) + soft wrap toward the key light
    float strandTone = 0.88 + 0.24 * Hash21(floor(uv) + vec2(17.0, 3.0));
    float rootAo = mix(0.38, 1.0, vShellLayer);
    float wrap = 0.80 + 0.20 * clamp(dot(normalize(vWorldNormal), normalize(vKeyDir)) * 0.5 + 0.5, 0.0, 1.0);
    vec3 light = pow(max(vVertexLight, vec3(0.01)), vec3(uShadowContrast));
    vec3 col = mix(uRootColor, uTipColor, vShellLayer) * strandTone * rootAo * wrap * light;
    col *= 1.0 - uRainWetness * 0.25 * (1.0 - vShellLayer); // wet fur clumps darker near the root

    // The chosen fog colour is used as-is (rain makes the haze slightly brighter and greyer)
    vec3 fogColor = mix(uFogColor * 0.85, mix(uFogColor, vec3(dot(uFogColor, vec3(0.333))), 0.4), clamp(uRainFog, 0.0, 1.0));
    col = mix(col, fogColor, clamp(vFogFactor * uFogDensity, 0.0, 0.90));

    col = col * uExposure * uColorGradeTint;
    col = (col * (2.51 * col + 0.03)) / (col * (2.43 * col + 0.59) + 0.14);
    col = clamp(col + Bayer4x4(ivec2(gl_FragCoord.xy)) * (uGsDitherStrength / 31.0), 0.0, 1.0);
    if (uGs16BitQuantize == 1) {
        col = floor(col * 31.0 + 0.5) / 31.0;
    }
    FragColor = vec4(col, 1.0);
}
)";

// Equirectangular Sky Dome Shader (HDRI / Simil-HDRI)
inline constexpr const char* kOgreSkyVertexShader = R"(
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

inline constexpr const char* kOgreSkyFragmentShader = R"(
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
inline constexpr const char* kOgreBloomFragmentShader = R"(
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
inline constexpr const char* kOgreCrtVertexShader = R"(
#version 330 core
layout (location = 0) in vec2 aNdc;
out vec2 vUv;
void main() {
    vUv = aNdc * 0.5 + 0.5;
    gl_Position = vec4(aNdc, 0.0, 1.0);
}
)";

// Pass 1 (at PS2 GS resolution): defocus + motion-blur accumulation + RCA composite chroma + bloom.
// These filters work in GS-texel units, so running them once per GS pixel (instead of once per
// window pixel) gives the same picture at a fraction of the cost.
inline constexpr const char* kOgreCompositeFragmentShader = R"(
#version 330 core
in vec2 vUv;

uniform sampler2D uGsTexture;
uniform sampler2D uBloomTexture;
uniform sampler2D uHistoryTexture;
uniform vec2 uGsResolution;
uniform float uBloomIntensity;
uniform float uBlurIntensity;
uniform float uMotionBlur;
uniform vec2 uMotionVec;
uniform int uHasHistory;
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
    vec2 texel = 1.0 / max(uGsResolution, vec2(1.0));
    vec2 uv = vUv;

    vec3 gsSample = SampleGsWithDefocus(uv, texel);
    if (uMotionBlur > 0.01 && uHasHistory == 1) {
        vec2 radialVel = (uv - vec2(0.5)) * (length(uMotionVec) * 0.14 + 0.008) * uMotionBlur;
        vec2 vel = clamp(uMotionVec * 0.45 + radialVel, vec2(-0.08), vec2(0.08));
        vec3 hist0 = texture(uHistoryTexture, clamp(uv - vel * 0.35, 0.002, 0.998)).rgb;
        vec3 hist1 = texture(uHistoryTexture, clamp(uv - vel * 0.72, 0.002, 0.998)).rgb;
        vec3 hist2 = texture(uHistoryTexture, clamp(uv - vel * 1.10, 0.002, 0.998)).rgb;
        vec3 accumHist = hist0 * 0.45 + hist1 * 0.35 + hist2 * 0.20;
        gsSample = mix(gsSample, accumHist, clamp(uMotionBlur * 0.72, 0.0, 0.75));
    }

    vec3 color;
    if (uRcaChroma > 0.005) {
        float lumaCenter = RgbToYiq(gsSample).x;
        float lumaLeft   = RgbToYiq(SampleGsWithDefocus(uv - vec2(texel.x * 0.6, 0.0), texel)).x;
        float lumaRight  = RgbToYiq(SampleGsWithDefocus(uv + vec2(texel.x * 0.6, 0.0), texel)).x;
        float Y = mix(lumaCenter, lumaCenter * 0.72 + (lumaLeft + lumaRight) * 0.14, clamp(uRcaChroma * 4.0, 0.0, 1.0));
        vec2 iq = vec2(0.0);
        const float kWeights[5] = float[5](0.12, 0.22, 0.32, 0.22, 0.12);
        for (int i = -2; i <= 2; ++i) {
            vec2 sampleUv = uv + vec2((float(i) * (1.2 + uRcaChroma * 2.0) + 0.35) * texel.x, 0.0);
            iq += RgbToYiq(SampleGsWithDefocus(sampleUv, texel)).yz * kWeights[i + 2];
        }
        color = clamp(YiqToRgb(vec3(Y, iq * (1.0 + uRcaChroma * 0.45))), 0.0, 1.0);
    } else {
        color = clamp(gsSample, 0.0, 1.0);
    }

    // PS2 GS additive Bloom composite
    if (uBloomIntensity > 0.005) {
        vec3 bloom = texture(uBloomTexture, uv).rgb * (uBloomIntensity * 1.15);
        color = clamp(color + bloom, 0.0, 1.0);
    }
    FragColor = vec4(color, 1.0);
}
)";

// Pass 2 (at window resolution): CRT curvature, line jitter, 448i scanlines, aperture mask, grain, vignette.
inline constexpr const char* kOgreCrtFragmentShader = R"(
#version 330 core
in vec2 vUv;

uniform sampler2D uCompositeTexture;
uniform vec2 uGsResolution;
uniform float uTime;
uniform float uInterlaceScanlines;
uniform float uCrtCurvature;

out vec4 FragColor;

float Hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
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

    vec3 color = texture(uCompositeTexture, uv).rgb;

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

inline constexpr const char* kOutlineVertexShader = R"(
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

inline constexpr const char* kInstancedOutlineVertexShader = R"(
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

inline constexpr const char* kOutlineFragmentShader = R"(
#version 330 core
uniform vec4 uColor;
out vec4 FragColor;
void main() {
    FragColor = uColor;
}
)";

inline constexpr const char* kGridVertexShader = R"(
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

inline constexpr const char* kGridFragmentShader = R"(
#version 330 core
in vec3 vNearPoint;
in vec3 vFarPoint;
uniform mat4 uViewProj;
uniform vec3 uCameraPos;
uniform int uGridAxis;        // Plane normal: 2 = floor (XY, default), 0 = YZ plane, 1 = XZ plane
uniform int uBackgroundGrid;  // 1 = side orthographic view: the grid sits behind every object
out vec4 FragColor;

float GridLine(vec2 coord, float scale, float lineWidth) {
    vec2 scaled = coord * scale;
    vec2 deriv = fwidth(scaled);
    vec2 grid = abs(fract(scaled - 0.5) - 0.5) / max(deriv * lineWidth, vec2(1e-5));
    float line = min(grid.x, grid.y);
    return 1.0 - min(line, 1.0);
}

void main() {
    int ax = clamp(uGridAxis, 0, 2);
    float denom = vFarPoint[ax] - vNearPoint[ax];
    if (abs(denom) < 1e-6) discard;
    float t = -vNearPoint[ax] / denom;
    if (t <= 0.0) discard;

    vec3 worldPos = vNearPoint + t * (vFarPoint - vNearPoint);
    vec4 clipPos = uViewProj * vec4(worldPos, 1.0);
    float ndcDepth = clipPos.z / clipPos.w;
    if (ndcDepth > 1.0 || ndcDepth < -1.0) discard;
    gl_FragDepth = (uBackgroundGrid == 1) ? 0.99999 : (ndcDepth * 0.5 + 0.5);

    // Plane coordinates and the colors of its two world axes (X red, Y green, Z blue)
    vec2 coord = (ax == 2) ? worldPos.xy : ((ax == 1) ? worldPos.xz : worldPos.yz);
    vec3 colA = (ax == 0) ? vec3(0.32, 0.78, 0.36) : vec3(0.86, 0.30, 0.32);   // line along coord.x
    vec3 colB = (ax == 2) ? vec3(0.32, 0.78, 0.36) : vec3(0.30, 0.52, 0.95);   // line along coord.y

    float minor = GridLine(coord, 1.0, 1.0);
    float major = GridLine(coord, 0.2, 1.35);

    vec3 color = mix(vec3(0.25, 0.27, 0.32), vec3(0.38, 0.41, 0.48), major);
    float alpha = max(minor * 0.26, major * 0.52);

    vec2 axisDeriv = fwidth(coord);
    float aAxisMask = 1.0 - min(abs(coord.y) / max(axisDeriv.y * 1.6, 1e-5), 1.0);
    float bAxisMask = 1.0 - min(abs(coord.x) / max(axisDeriv.x * 1.6, 1e-5), 1.0);

    if (aAxisMask > 0.0) {
        color = mix(color, colA, aAxisMask);
        alpha = max(alpha, aAxisMask * 0.85);
    }
    if (bAxisMask > 0.0) {
        color = mix(color, colB, bAxisMask);
        alpha = max(alpha, bAxisMask * 0.85);
    }

    if (uBackgroundGrid == 0) {
        float dist = length(worldPos.xy - uCameraPos.xy);
        float distFade = 1.0 - smoothstep(28.0, 110.0, dist);
        vec3 rayDir = normalize(vFarPoint - vNearPoint);
        float angleFade = smoothstep(0.02, 0.14, abs(rayDir[ax]));
        alpha *= distFade * angleFade;
    }
    if (alpha <= 0.005) discard;

    FragColor = vec4(color, alpha);
}
)";

inline constexpr const char* kLineVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;
uniform mat4 uViewProj;
uniform mat4 uModel;
void main() {
    gl_Position = uViewProj * uModel * vec4(aPos, 1.0);
}
)";

inline constexpr const char* kLineFragmentShader = R"(
#version 330 core
uniform vec4 uColor;
out vec4 FragColor;
void main() {
    FragColor = uColor;
}
)";

inline constexpr const char* kRainDepthVertexShader = R"(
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

inline constexpr const char* kRainInstancedDepthVertexShader = R"(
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

inline constexpr const char* kRainDepthFragmentShader = R"(
#version 330 core
void main() {}
)";

inline constexpr const char* kRainVertexShader = R"(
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

inline constexpr const char* kRainFragmentShader = R"(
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

inline constexpr const char* kCursorVertexShader = R"(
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

inline constexpr const char* kCursorFragmentShader = R"(
#version 330 core
in vec4 vColor;
uniform float uAlphaScale;
out vec4 FragColor;
void main() {
    FragColor = vec4(vColor.rgb, vColor.a * uAlphaScale);
}
)";

// PS2 Multi-Blade Curved Grass Clump Instanced Shader
inline constexpr const char* kGrassVertexShader = R"(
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
uniform vec4 uPushers[8];   // interactive grass: xyz = feet/bottom point, w = radius
uniform int uPusherCount;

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

    // Interactive grass: characters, NPCs and moving bodies push the blades aside and flatten them
    // (keep in sync with ComputeGrassPushOffset in env_systems.cpp)
    vec2 bend = vec2(0.0);
    for (int i = 0; i < uPusherCount && i < 8; ++i) {
        vec4 p = uPushers[i];
        if (p.z > aInstancePos.z + h || p.z < aInstancePos.z - 0.6) continue;
        vec2 d = aInstancePos.xy - p.xy;
        float dist = length(d);
        float r = max(p.w, 0.05);
        float f = 1.0 - smoothstep(r * 0.35, r, dist);
        vec2 dir = dist > 0.001 ? d / dist : vec2(1.0, 0.0);
        bend += dir * f;
    }
    float bl = length(bend);
    if (bl > 1.0) bend /= bl;
    float hf = clamp(aBladeLocal.z, 0.0, 1.0);
    worldPos.xy += bend * (h * 0.75 * hf * hf);
    worldPos.z -= length(bend) * h * 0.45 * hf;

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

inline constexpr const char* kGrassFragmentShader = R"(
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

// GodRay volume: the box is drawn once (back faces) and every pixel marches its view ray through it.
// Each step evaluates the PS2 light-shaft pattern, fades at the box edges, stops at scene geometry
// (scene depth) and is darkened where the sun's shadow map says the light is blocked, so beams are cut
// by walls and window frames. One pass instead of dozens of overlapping slices.
inline constexpr const char* kOgreGodRayVertexShader = R"(
#version 330 core
layout (location = 0) in vec3 aPos;

uniform mat4 uViewProj;
uniform mat4 uModel;

out vec3 vWorldPos;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    gl_Position = uViewProj * wp;
}
)";

inline constexpr const char* kOgreGodRayFragmentShader = R"(
#version 330 core
in vec3 vWorldPos;

uniform mat4 uInvModel;
uniform vec3 uCameraPos;
uniform vec4 uOrthoView;          // xyz = view direction, w = 1 for an orthographic camera
uniform vec3 uHalfExtents;
uniform vec3 uLightDirLocal;
uniform vec3 uGodRayColor;
uniform float uIntensity;
uniform float uBeamDensity;
uniform float uEdgeSoftness;
uniform float uDustSpeed;
uniform float uTime;
uniform int uOgreMode;
uniform int uSteps;

uniform sampler2D uSceneDepth;
uniform int uHasSceneDepth;
uniform vec4 uViewportRect;      // x, y, w, h of the render target viewport
uniform mat4 uInvViewProj;

uniform int uUseShadow;
uniform sampler2DShadow uShadowMap;
uniform mat4 uShadowViewProj;
uniform float uShadowBias;

out vec4 FragColor;

float Bayer4x4(ivec2 p) {
    const int kBayer[16] = int[16](
         0,  8,  2, 10,
        12,  4, 14,  6,
         3, 11,  1,  9,
        15,  7, 13,  5
    );
    int idx = (p.y & 3) * 4 + (p.x & 3);
    return float(kBayer[idx]) / 16.0;
}

float Hash12(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float ShadowVisibility(vec3 worldPos) {
    vec4 sc = uShadowViewProj * vec4(worldPos, 1.0);
    if (sc.w <= 1e-5) return 1.0;
    vec3 p = sc.xyz / sc.w * 0.5 + 0.5;
    if (p.z >= 1.0 || p.x <= 0.0 || p.y <= 0.0 || p.x >= 1.0 || p.y >= 1.0) return 1.0;
    return texture(uShadowMap, vec3(p.xy, p.z - uShadowBias * 2.0));
}

void main() {
    vec3 ro = uCameraPos;
    vec3 rd = normalize(vWorldPos - uCameraPos);
    if (uOrthoView.w > 0.5) {
        // Orthographic view: parallel rays along the view direction
        rd = normalize(uOrthoView.xyz);
        ro = vWorldPos - rd * 1000.0;
    }
    vec3 roL = (uInvModel * vec4(ro, 1.0)).xyz;
    vec3 rdL = mat3(uInvModel) * rd;   // Not normalized: t stays in world meters

    // Ray / unit-box intersection in local space
    vec3 safeRd = sign(rdL) * max(abs(rdL), vec3(1e-6)) + vec3(equal(rdL, vec3(0.0))) * 1e-6;
    vec3 inv = 1.0 / safeRd;
    vec3 t0 = (vec3(-1.0) - roL) * inv;
    vec3 t1 = (vec3( 1.0) - roL) * inv;
    vec3 tMinV = min(t0, t1);
    vec3 tMaxV = max(t0, t1);
    float tNear = max(max(max(tMinV.x, tMinV.y), tMinV.z), 0.0);
    float tFar = min(min(tMaxV.x, tMaxV.y), tMaxV.z);

    // Stop at the visible scene surface
    if (uHasSceneDepth == 1) {
        vec2 suv = (gl_FragCoord.xy - uViewportRect.xy) / max(uViewportRect.zw, vec2(1.0));
        float d = texture(uSceneDepth, suv).r;
        if (d < 1.0) {
            vec4 ndc = vec4(suv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
            vec4 wp = uInvViewProj * ndc;
            wp /= wp.w;
            tFar = min(tFar, dot(wp.xyz - ro, rd));
        }
    }
    if (tFar <= tNear + 1e-4) discard;

    vec3 L = normalize(uLightDirLocal);
    vec3 halfE = max(uHalfExtents, vec3(0.25));
    vec3 upHint = (abs(L.z) < 0.90) ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangentA = normalize(cross(upHint, L));
    vec3 tangentB = normalize(cross(L, tangentA));
    vec3 margin = max(vec3(uEdgeSoftness), vec3(0.06));
    float drift = uTime * (0.22 + 0.35 * uDustSpeed);
    float shaftPow = 0.9 + uBeamDensity * 1.7;

    int steps = max(uSteps, 4);
    float dt = (tFar - tNear) / float(steps);
    float stepLocal = length(rdL) * dt;          // Path length in box units (scale independent)
    // Interleaved gradient noise: per-pixel start offset that hides step banding without a visible grid
    float jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));

    float accum = 0.0;
    float tintAccum = 0.0;
    for (int i = 0; i < 64; ++i) {
        if (i >= steps) break;
        float t = tNear + (float(i) + jitter) * dt;
        vec3 pL = roL + rdL * t;

        vec3 edge3 = smoothstep(vec3(0.0), margin, 1.0 - abs(pL));
        float boxFade = edge3.x * edge3.y * edge3.z;
        if (boxFade <= 0.001) continue;

        float alongBeam = dot(pL, L);   // +1 toward the light, -1 away
        float beamFade = smoothstep(-1.05, 0.72, alongBeam) * mix(0.45, 1.0, alongBeam * 0.5 + 0.5);

        vec3 pM = pL * halfE;
        float u = dot(pM, tangentA);
        float v = dot(pM, tangentB);
        float flute1 = 0.5 + 0.5 * sin(u * 2.4 + v * 1.15 + drift * 0.55);
        float flute2 = 0.5 + 0.5 * sin(u * 5.2 - v * 3.7 - drift * 0.40 + 1.3);
        float flute3 = 0.5 + 0.5 * cos(length(vec2(u * 1.3, v * 1.3)) * 3.1 + u * 1.8);
        float shafts = mix(0.12, 1.0, pow(flute1 * 0.55 + flute2 * 0.30 + flute3 * 0.15, shaftPow));

        float dustCoord = alongBeam * 5.0 + uTime * max(uDustSpeed, 0.05) * 0.85;
        float dCell = Hash12(floor(vec2(u * 4.5 + dustCoord * 0.3, v * 4.5 - dustCoord * 0.45)));
        float dustMote = smoothstep(0.92, 0.995, dCell) * (0.5 + 0.5 * sin(uTime * 3.5 + dCell * 28.0));

        float vis = (uUseShadow == 1) ? ShadowVisibility(ro + rd * t) : 1.0;
        float dens = boxFade * beamFade * (shafts + dustMote * 0.45 * uDustSpeed) * vis * stepLocal;
        accum += dens;
        tintAccum += dens * (0.78 + 0.35 * flute1 + 0.35 * dustMote);
    }
    if (accum <= 1e-5) discard;

    // Soft-saturating response: thin beams stay visible, a fully lit volume never burns to white
    float optical = accum * uIntensity * 2.6;
    float alpha = 0.45 * (1.0 - exp(-optical));
    vec3 shaftRgb = uGodRayColor * (tintAccum / accum);

    if (uOgreMode == 1) {
        float dither = (Bayer4x4(ivec2(gl_FragCoord.xy)) - 0.5) * (1.0 / 31.0);
        shaftRgb = clamp(shaftRgb + vec3(dither * 0.65), 0.0, 2.5);
    }
    // Additive (blend ONE, ONE): light added on top of the scene
    FragColor = vec4(shaftRgb * alpha, alpha);
}
)";

} // namespace oge::render_detail
