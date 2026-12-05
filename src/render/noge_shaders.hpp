#pragma once

// NOGE post-processing. All passes draw the full-screen quad of kOgreCrtVertexShader (vUv 0..1).
// Order: scene -> ambient occlusion (half size) -> its blur -> sky, air and low fog -> bloom chain ->
// colour (grade + vignette) -> anti-aliasing -> upscale (FSR 1 style) -> sharpen (RCAS).

namespace oge::render_detail {

// Ambient obscurance from the depth buffer, at half size. View-space positions come from the depth.
inline constexpr const char* kNogeAoFragmentShader = R"(
#version 330 core
in vec2 vUv;
uniform sampler2D uDepth;
uniform mat4 uInvProj;
uniform vec2 uTexel;        // Of the depth texture
uniform float uRadius;      // Metres
uniform float uProjScale;   // Pixels of one metre at one metre of distance
out vec4 FragColor;

vec3 ViewPos(vec2 uv) {
    float d = texture(uDepth, uv).r;
    vec4 p = uInvProj * vec4(uv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    return p.xyz / p.w;
}

void main() {
    float d = texture(uDepth, vUv).r;
    if (d >= 0.99999) { FragColor = vec4(1.0); return; }
    vec3 P = ViewPos(vUv);
    vec3 N = normalize(cross(ViewPos(vUv + vec2(uTexel.x, 0.0)) - P, ViewPos(vUv + vec2(0.0, uTexel.y)) - P));
    if (dot(N, P) > 0.0) N = -N;
    float rPx = uRadius * uProjScale / max(-P.z, 0.1);
    if (rPx < 1.0) { FragColor = vec4(1.0); return; }
    rPx = min(rPx, 120.0);
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    float sum = 0.0;
    const int kSamples = 12;
    for (int i = 0; i < kSamples; ++i) {
        float t = (float(i) + noise) / float(kSamples);
        float ang = (float(i) * 2.39996 + noise * 6.2831853);
        vec2 uv = vUv + vec2(cos(ang), sin(ang)) * (t * rPx) * uTexel;
        vec3 v = ViewPos(uv) - P;
        float vv = dot(v, v);
        float vn = dot(v, N);
        float fall = max(0.0, 1.0 - vv / (uRadius * uRadius * 4.0));
        sum += max(0.0, vn + P.z * 0.002) / (vv + 0.01) * fall;
    }
    float ao = max(0.0, 1.0 - 2.0 * uRadius * 0.35 * sum / float(kSamples));
    FragColor = vec4(ao, ao, ao, 1.0);
}
)";

// Blur that does not cross depth edges.
inline constexpr const char* kNogeAoBlurFragmentShader = R"(
#version 330 core
in vec2 vUv;
uniform sampler2D uAo;
uniform sampler2D uDepth;
uniform vec2 uTexel;        // Of the AO texture
out vec4 FragColor;
void main() {
    float d0 = texture(uDepth, vUv).r;
    float sum = 0.0, w = 0.0;
    for (int y = -2; y <= 1; ++y) {
        for (int x = -2; x <= 1; ++x) {
            vec2 uv = vUv + (vec2(x, y) + 0.5) * uTexel;
            float d = texture(uDepth, uv).r;
            float k = 1.0 / (1.0 + abs(d - d0) * 4000.0);
            sum += texture(uAo, uv).r * k;
            w += k;
        }
    }
    float ao = sum / max(w, 1e-4);
    FragColor = vec4(ao, ao, ao, 1.0);
}
)";

// Sky, light of the air (aerial perspective) and the low fog that moves away from who walks through it.
inline constexpr const char* kNogeAtmosphereFragmentShader = R"(
#version 330 core
in vec2 vUv;
uniform sampler2D uColor;
uniform sampler2D uDepth;
uniform sampler2D uAo;
uniform sampler2D uFog;      // Density of the low fog around the focus (1 = full)
uniform mat4 uInvViewProj;
uniform vec3 uCameraPos;
uniform vec3 uSunDir;        // Towards the sun
uniform vec3 uSunColor;
uniform int uDrawSky;
uniform int uAerial;         // 0 when the terrain already has its own haze
uniform float uAoStrength;
uniform float uAtmosphere;
uniform float uHaze;
uniform float uLowFog;
uniform float uLowFogHeight;
uniform float uLowFogBase;
uniform vec3 uLowFogColor;
uniform vec3 uFogCenter;     // xy: centre of the fog texture, z: its size in metres
uniform float uTime;
uniform float uNight;
out vec4 FragColor;

vec3 Sky(vec3 dir) {
    float up = clamp(dir.z, -1.0, 1.0);
    float sunUp = clamp(uSunDir.z, -0.3, 1.0);
    float dusk = clamp(1.0 - abs(sunUp - 0.08) * 4.0, 0.0, 1.0);
    vec3 zenith = mix(vec3(0.20, 0.42, 0.82), vec3(0.03, 0.05, 0.12), uNight);
    vec3 horizon = mix(vec3(0.72, 0.82, 0.93), vec3(0.08, 0.10, 0.18), uNight);
    horizon = mix(horizon, vec3(0.98, 0.62, 0.40), dusk * 0.7 * (1.0 - uNight));
    float t = pow(clamp(up, 0.0, 1.0), 0.45);
    vec3 col = mix(horizon, zenith, t);
    col = mix(col, horizon * 0.55 + vec3(0.06, 0.06, 0.07), clamp(-up * 3.0, 0.0, 1.0)); // Below the horizon
    float mu = max(dot(dir, normalize(uSunDir)), 0.0);
    col += uSunColor * (pow(mu, 8.0) * 0.25 + pow(mu, 64.0) * 0.5) * (1.0 - uNight * 0.7); // Mie halo
    col += uSunColor * smoothstep(0.9994, 0.9998, mu) * 2.0 * step(0.0, uSunDir.z);    // Sun disc
    return col;
}

float Hash(vec2 p) { return fract(sin(dot(p, vec2(41.3, 289.1))) * 43758.5453); }
float Noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(Hash(i), Hash(i + vec2(1, 0)), f.x), mix(Hash(i + vec2(0, 1)), Hash(i + vec2(1, 1)), f.x), f.y);
}

float FogDensity(vec3 p) {
    vec2 uv = (p.xy - uFogCenter.xy) / uFogCenter.z + 0.5;
    float field = (uv.x > 0.0 && uv.y > 0.0 && uv.x < 1.0 && uv.y < 1.0) ? texture(uFog, uv).r : 1.0;
    float wisps = 0.65 + 0.7 * Noise(p.xy * 0.35 + vec2(uTime * 0.07, uTime * 0.04)) * Noise(p.xy * 0.9 - vec2(uTime * 0.05, 0.0));
    float h = clamp((p.z - uLowFogBase) / uLowFogHeight, 0.0, 1.0);
    return field * wisps * (1.0 - h * h);
}

void main() {
    vec3 col = texture(uColor, vUv).rgb;
    float d = texture(uDepth, vUv).r;
    vec4 wp = uInvViewProj * vec4(vUv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    vec3 P = wp.xyz / wp.w;
    vec3 ray = P - uCameraPos;
    float dist = length(ray);
    vec3 dir = ray / max(dist, 1e-4);
    bool sky = d >= 0.99999;
    float airAmount = (1.0 - exp(-(dist * uAtmosphere) / max(uHaze, 1.0))) * exp(-max(P.z - uCameraPos.z, 0.0) / 400.0);
    if (sky) {
        if (uDrawSky == 1) col = Sky(dir) + col * 0.6; // What is here is the editor grid over black
        dist = 400.0;
    } else {
        float ao = texture(uAo, vUv).r;
        float luma = dot(col, vec3(0.299, 0.587, 0.114));
        col *= mix(1.0, ao, uAoStrength * (1.0 - 0.45 * luma)); // Bright direct light hides the occlusion a little
        if (uAerial == 1) {
            vec3 air = Sky(normalize(vec3(dir.xy, max(dir.z, 0.02))));
            col = mix(col, air, clamp(airAmount, 0.0, 0.92));
        }
    }
    if (uLowFog > 0.001) { // March through the layer of fog near the ground
        float top = uLowFogBase + uLowFogHeight;
        float a = 0.0, b = sky ? 60.0 : dist;
        if (abs(dir.z) > 1e-4) {
            float t0 = (uLowFogBase - uCameraPos.z) / dir.z, t1 = (top - uCameraPos.z) / dir.z;
            a = max(min(t0, t1), 0.0);
            b = min(max(t0, t1), b);
        } else if (uCameraPos.z < uLowFogBase || uCameraPos.z > top) {
            b = 0.0;
        }
        b = min(b, a + 40.0);
        if (b > a) {
            float sum = 0.0;
            float jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
            for (int i = 0; i < 6; ++i) sum += FogDensity(uCameraPos + dir * mix(a, b, (float(i) + jitter) / 6.0));
            float amount = 1.0 - exp(-sum / 6.0 * (b - a) * uLowFog * 0.45);
            vec3 lit = uLowFogColor * mix(vec3(1.0), uSunColor, 0.25) * (1.0 - uNight * 0.6);
            col = mix(col, lit, clamp(amount, 0.0, 0.85));
        }
    }
    FragColor = vec4(col, 1.0);
}
)";

// Bloom: first step keeps only what is bright; later steps halve the size.
inline constexpr const char* kNogeBloomDownFragmentShader = R"(
#version 330 core
in vec2 vUv;
uniform sampler2D uSource;
uniform vec2 uTexel;        // Of the source
uniform int uPrefilter;
uniform float uThreshold;
out vec4 FragColor;
void main() {
    vec3 c = texture(uSource, vUv + uTexel * vec2(-1.0, -1.0)).rgb + texture(uSource, vUv + uTexel * vec2(1.0, -1.0)).rgb +
             texture(uSource, vUv + uTexel * vec2(-1.0, 1.0)).rgb + texture(uSource, vUv + uTexel * vec2(1.0, 1.0)).rgb;
    c = c * 0.125 + texture(uSource, vUv).rgb * 0.5;
    if (uPrefilter == 1) {
        float l = max(c.r, max(c.g, c.b));
        float soft = clamp(l - uThreshold + 0.15, 0.0, 0.3);
        soft = soft * soft / 1.2;
        c *= max(soft, l - uThreshold) / max(l, 1e-4);
    }
    FragColor = vec4(c, 1.0);
}
)";

inline constexpr const char* kNogeBloomUpFragmentShader = R"(
#version 330 core
in vec2 vUv;
uniform sampler2D uSource;
uniform vec2 uTexel;
out vec4 FragColor;
void main() { // 3x3 tent, added on top of the bigger level
    vec3 c = texture(uSource, vUv).rgb * 4.0;
    c += (texture(uSource, vUv + vec2(uTexel.x, 0.0)).rgb + texture(uSource, vUv - vec2(uTexel.x, 0.0)).rgb +
          texture(uSource, vUv + vec2(0.0, uTexel.y)).rgb + texture(uSource, vUv - vec2(0.0, uTexel.y)).rgb) * 2.0;
    c += texture(uSource, vUv + uTexel).rgb + texture(uSource, vUv - uTexel).rgb +
         texture(uSource, vUv + vec2(uTexel.x, -uTexel.y)).rgb + texture(uSource, vUv + vec2(-uTexel.x, uTexel.y)).rgb;
    FragColor = vec4(c / 16.0, 1.0);
}
)";

// Colour: bloom, white balance, contrast, saturation and vignette. Luma goes to alpha for the anti-aliasing.
inline constexpr const char* kNogeGradeFragmentShader = R"(
#version 330 core
in vec2 vUv;
uniform sampler2D uColor;
uniform sampler2D uBloom;
uniform float uBloomAmount;
uniform float uSaturation;
uniform float uContrast;
uniform float uWarmth;
uniform float uVignette;
out vec4 FragColor;
void main() {
    vec3 c = texture(uColor, vUv).rgb + texture(uBloom, vUv).rgb * uBloomAmount;
    c *= vec3(1.0 + 0.08 * uWarmth, 1.0 + 0.01 * uWarmth, 1.0 - 0.10 * uWarmth);
    c = c / (1.0 + max(c - 1.0, 0.0)); // Soft shoulder for what bloom pushed over white
    c = clamp((c - 0.5) * uContrast + 0.5, 0.0, 1.0);
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    c = clamp(mix(vec3(l), c, uSaturation), 0.0, 1.0);
    vec2 q = vUv - 0.5;
    c *= 1.0 - uVignette * smoothstep(0.2, 0.75, dot(q, q) * 2.0);
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
    c += noise / 255.0; // Removes banding in the sky and the fog
    FragColor = vec4(c, sqrt(dot(c, vec3(0.299, 0.587, 0.114))));
}
)";

// Edge anti-aliasing (FXAA 3.11 "console" quality, luma in alpha).
inline constexpr const char* kNogeAaFragmentShader = R"(
#version 330 core
in vec2 vUv;
uniform sampler2D uSource;
uniform vec2 uTexel;
out vec4 FragColor;
void main() {
    vec4 m = texture(uSource, vUv);
    float lNW = texture(uSource, vUv + uTexel * vec2(-0.5, -0.5)).a;
    float lNE = texture(uSource, vUv + uTexel * vec2(0.5, -0.5)).a;
    float lSW = texture(uSource, vUv + uTexel * vec2(-0.5, 0.5)).a;
    float lSE = texture(uSource, vUv + uTexel * vec2(0.5, 0.5)).a;
    float lM = m.a;
    float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
    float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
    if (lMax - lMin < max(0.04, lMax * 0.125)) { FragColor = vec4(m.rgb, 1.0); return; }
    vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), (lNW + lSW) - (lNE + lSE));
    float reduce = max((lNW + lNE + lSW + lSE) * 0.03125, 1.0 / 128.0);
    float rcp = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * rcp, vec2(-8.0), vec2(8.0)) * uTexel;
    vec3 a = 0.5 * (texture(uSource, vUv - dir / 6.0).rgb + texture(uSource, vUv + dir / 6.0).rgb);
    vec3 b = a * 0.5 + 0.25 * (texture(uSource, vUv - dir * 0.5).rgb + texture(uSource, vUv + dir * 0.5).rgb);
    float lB = sqrt(dot(b, vec3(0.299, 0.587, 0.114)));
    FragColor = vec4((lB < lMin || lB > lMax) ? a : b, 1.0);
}
)";

// Upscale in the spirit of FSR 1 EASU: sharp bicubic (Catmull-Rom) without ringing, clamped to the
// four nearest texels. With the same size it only copies.
inline constexpr const char* kNogeUpscaleFragmentShader = R"(
#version 330 core
in vec2 vUv;
uniform sampler2D uSource;
uniform vec2 uSourceSize;
out vec4 FragColor;
void main() {
    vec2 pos = vUv * uSourceSize - 0.5;
    vec2 f = fract(pos);
    vec2 base = (floor(pos) + 0.5) / uSourceSize;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 t = 1.0 / uSourceSize;
    vec2 p0 = base - t, p3 = base + 2.0 * t, p12 = base + t * (w2 / w12);
    vec3 c = (texture(uSource, vec2(p0.x, p0.y)).rgb * w0.x + texture(uSource, vec2(p12.x, p0.y)).rgb * w12.x + texture(uSource, vec2(p3.x, p0.y)).rgb * w3.x) * w0.y +
             (texture(uSource, vec2(p0.x, p12.y)).rgb * w0.x + texture(uSource, vec2(p12.x, p12.y)).rgb * w12.x + texture(uSource, vec2(p3.x, p12.y)).rgb * w3.x) * w12.y +
             (texture(uSource, vec2(p0.x, p3.y)).rgb * w0.x + texture(uSource, vec2(p12.x, p3.y)).rgb * w12.x + texture(uSource, vec2(p3.x, p3.y)).rgb * w3.x) * w3.y;
    vec3 a = texture(uSource, base).rgb, b = texture(uSource, base + vec2(t.x, 0.0)).rgb;
    vec3 d = texture(uSource, base + vec2(0.0, t.y)).rgb, e = texture(uSource, base + t).rgb;
    c = clamp(c, min(min(a, b), min(d, e)), max(max(a, b), max(d, e)));
    FragColor = vec4(c, 1.0);
}
)";

// Robust contrast-adaptive sharpening (FSR 1 RCAS), at the final size.
inline constexpr const char* kNogeSharpenFragmentShader = R"(
#version 330 core
in vec2 vUv;
uniform sampler2D uSource;
uniform vec2 uTexel;
uniform float uSharpness;   // 0..1
out vec4 FragColor;
void main() {
    vec3 e = texture(uSource, vUv).rgb;
    vec3 b = texture(uSource, vUv - vec2(0.0, uTexel.y)).rgb;
    vec3 d = texture(uSource, vUv - vec2(uTexel.x, 0.0)).rgb;
    vec3 f = texture(uSource, vUv + vec2(uTexel.x, 0.0)).rgb;
    vec3 h = texture(uSource, vUv + vec2(0.0, uTexel.y)).rgb;
    if (uSharpness <= 0.001) { FragColor = vec4(e, 1.0); return; }
    vec3 mn = min(min(b, d), min(f, h)), mx = max(max(b, d), max(f, h));
    vec3 hitMin = mn / (4.0 * mx + 1e-4);
    vec3 hitMax = (1.0 - mx) / (4.0 * mn - 4.0 - 1e-4);
    vec3 lobeRgb = max(-hitMin, hitMax);
    float lobe = max(-0.1875, min(max(lobeRgb.r, max(lobeRgb.g, lobeRgb.b)), 0.0)) * exp2(-(1.0 - uSharpness) * 2.0);
    vec3 c = (lobe * (b + d + f + h) + e) / (4.0 * lobe + 1.0);
    FragColor = vec4(clamp(c, 0.0, 1.0), 1.0);
}
)";

} // namespace oge::render_detail
