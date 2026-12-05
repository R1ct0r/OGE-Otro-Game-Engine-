// Draws "Extras Animados": lit weapons, and the magic that goes with them.

#include "extras/extra_shapes.hpp"
#include "extras/extras_world.hpp"
#include "procgen/terrain_world.hpp"
#include "render/renderer.hpp"
#include "render/world_shader.hpp"
#include "scene/scene.hpp"

namespace oge {

using namespace render_detail;

namespace {

constexpr int kCell = 96;

// Solid. color: rgb, height 0..1. misc: glow, shine, amount (2 = complete), way of appearing. tint: local place.
// uv: colour of the burning edge packed in one number, flash.
const char* kSolidVs = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUv;
layout(location=3) in vec4 aColor;
layout(location=4) in vec4 aMisc;
layout(location=5) in vec4 aTint;
uniform mat4 uViewProj;
uniform mat4 uShadowViewProj;
out vec3 vPos; out vec3 vNormal; out vec4 vColor; out vec4 vMisc; out vec3 vLocal; out vec4 vShadowCoord;
flat out vec3 vEdge; out float vFlash;
void main() {
    vPos = aPos; vNormal = aNormal; vColor = aColor; vMisc = aMisc; vLocal = aTint.xyz; vFlash = aUv.y;
    float c = floor(aUv.x + 0.5);
    vEdge = vec3(floor(c / 65536.0), mod(floor(c / 256.0), 256.0), mod(c, 256.0)) / 255.0;
    vShadowCoord = uShadowViewProj * vec4(aPos, 1.0);
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)";

const char* kSolidFs = R"(#version 330 core
in vec3 vPos; in vec3 vNormal; in vec4 vColor; in vec4 vMisc; in vec3 vLocal; in vec4 vShadowCoord;
flat in vec3 vEdge; in float vFlash;
uniform vec3 uCameraPos;
uniform float uTime;
uniform vec4 uFog;
uniform vec3 uFogColor;
out vec4 FragColor;
#pragma oge_lighting
#pragma finish
#pragma shadow
float Hash(vec3 p) { return fract(sin(dot(p, vec3(12.9898, 78.233, 37.719))) * 43758.5453); }
float Noise(vec3 p) {
    vec3 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(Hash(i), Hash(i + vec3(1,0,0)), f.x), mix(Hash(i + vec3(0,1,0)), Hash(i + vec3(1,1,0)), f.x), f.y),
               mix(mix(Hash(i + vec3(0,0,1)), Hash(i + vec3(1,0,1)), f.x), mix(Hash(i + vec3(0,1,1)), Hash(i + vec3(1,1,1)), f.x), f.y), f.z);
}
void main() {
    vec3 glow = vec3(0.0);
    float a = vMisc.z;
    if (a < 1.5) {
        int way = int(vMisc.w + 0.5);
        if (way == 0) {
            float left = a * 1.15 - (Noise(vLocal * 34.0) * 0.6 + vColor.a * 0.4);
            if (left < 0.0) discard;
            glow += vEdge * 1.6 * (1.0 - smoothstep(0.0, 0.13, left));
        } else if (way == 1) {
            float left = a * 1.04 - vColor.a;
            if (left < 0.0) discard;
            glow += vEdge * 1.6 * (1.0 - smoothstep(0.0, 0.08, left));
        } else if (way == 3) {
            float line = fract(vLocal.z * 70.0 - uTime * 3.0);
            if (line > 0.25 + a * 0.8 || Hash(floor(vLocal * 90.0)) > a * 1.3) discard;
            glow += vEdge * (1.0 - a);
        }
    }
    vec3 V = normalize(uCameraPos - vPos), N = normalize(vNormal);
    if (dot(N, V) < 0.0) N = -N;
    vec3 base, shadowed, keyDir, keyColor;
    ComputeEmotionEngineLighting(vPos, N, base, shadowed, keyDir, keyColor);
    float sun = SunVisible(vShadowCoord);
    vec3 light = base + shadowed * sun;
    float spec = pow(max(dot(N, normalize(keyDir + V)), 0.0), 36.0);
    vec3 R = reflect(-V, N);
    vec3 sky = mix(uAmbientGround, uAmbientSky, smoothstep(-0.2, 0.5, R.z)) * 1.2 + 0.12; // Metal mirrors sky and floor
    vec3 col = vColor.rgb * light;
    col = mix(col, vColor.rgb * (light * 0.45 + sky), 0.5 * vMisc.y) + spec * vMisc.y * 0.7 * min(keyColor, vec3(1.5)) * mix(0.4, 1.0, sun);
    col = mix(col, vColor.rgb, min(vMisc.x, 1.0) * 0.8) + vColor.rgb * vMisc.x * 0.45;
    col += glow + vEdge * vFlash * 1.3;
    float fog = clamp((distance(uCameraPos, vPos) - uFog.x) / uFog.y, 0.0, 1.0) * uFog.z;
    FragColor = vec4(Finish(mix(col, uFogColor, fog)), 1.0);
}
)";

// Glow. misc: drawing (0-47 symbol, 100+ trail, 120+ soft light, 200+ circle), how much it adds light, glow, place
// (0 as it is, 1 on the floor, 2 line that faces the camera). tint: second colour, time or distance along.
const char* kGlowVs = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUv;
layout(location=3) in vec4 aColor;
layout(location=4) in vec4 aMisc;
layout(location=5) in vec4 aTint;
uniform mat4 uViewProj;
uniform vec3 uCameraPos;
out vec3 vPos; out vec2 vUv; out vec4 vColor; out vec4 vTint;
flat out vec3 vMisc;
void main() {
    vec3 p = aPos, toCam = uCameraPos - aPos;
    if (aMisc.w > 1.5) {
        vec3 side = cross(aNormal, toCam);
        float l = length(side);
        p += (l > 1e-6 ? side / l : vec3(0.0)) * length(aNormal) * (aUv.y * 2.0 - 1.0);
    } else if (aMisc.w > 0.5) {
        p += toCam * min(0.012, 0.04 / max(length(toCam), 0.1));
    } else {
        vec3 right = normalize(vec3(uViewProj[0][0], uViewProj[1][0], uViewProj[2][0]));
        vec3 up = normalize(vec3(uViewProj[0][1], uViewProj[1][1], uViewProj[2][1]));
        p += right * aNormal.x + up * aNormal.y;
    }
    vPos = p; vUv = aUv; vColor = aColor; vTint = aTint; vMisc = aMisc.xyz;
    gl_Position = uViewProj * vec4(p, 1.0);
}
)";

const char* kGlowFs = R"(#version 330 core
in vec3 vPos; in vec2 vUv; in vec4 vColor; in vec4 vTint;
flat in vec3 vMisc;
uniform vec3 uCameraPos;
uniform float uTime;
uniform vec4 uFog;
uniform sampler2D uSymbols;
out vec4 FragColor;
const float PI = 3.14159265;
float Hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
float Noise(vec2 p) {
    vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(Hash(i), Hash(i + vec2(1,0)), f.x), mix(Hash(i + vec2(0,1)), Hash(i + vec2(1,1)), f.x), f.y);
}
float Sd(int id, vec2 p) { // Over 0.5: inside the symbol
    vec2 q = clamp(p * 0.5 + 0.5, 0.01, 0.99);
    vec2 edge = max(abs(p) - 0.98, 0.0);
    return textureLod(uSymbols, (vec2(id % 8, id / 8) + q) / vec2(8.0, 6.0), 0.0).r - (edge.x + edge.y) * 2.0;
}
float Sym(int id, vec2 p, float w) { return smoothstep(0.5 - w, 0.5 + w, Sd(id, p)); }
float Band(float x, float half_, float w) { return 1.0 - smoothstep(half_, half_ + w, abs(x)); }
vec2 Around(float ang, float r, float n, float at, float size, out float k) { // Cell of a wheel of n symbols
    float s = 2.0 * PI / n;
    k = floor(ang / s + 0.5);
    float t = (ang - k * s);
    k = mod(k + n, n);
    return vec2(-sin(t) * r, cos(t) * r - at) / size;
}
float Polygon(vec2 p, float n, float turn) {
    float s = 2.0 * PI / n, t = atan(p.x, p.y) + turn;
    return cos(t - floor(t / s + 0.5) * s) * length(p);
}
void main() {
    int shape = int(vMisc.x + 0.5);
    float add = vMisc.y, glow = vMisc.z, a = 0.0, core = 0.0;
    if (shape < 100) {
        float d = Sd(shape, vUv);
        float w = clamp(fwidth(d) * 0.8, 0.02, 0.25);
        a = smoothstep(0.5 - w, 0.5 + w, d);
        core = smoothstep(0.54, 0.72, d);
        float halo = smoothstep(0.02, 0.5, d);
        a = max(a, halo * halo * 0.20 * min(glow, 1.5));
        if (shape == 0) { a = exp(-dot(vUv, vUv) * 7.0); core = smoothstep(0.5, 0.95, a); }
        if (shape == 30) { a = smoothstep(0.25, 0.72, d) * (0.7 + 0.3 * Noise(vUv * 3.0 + vPos.xy)); core = 0.0; }
    } else if (shape < 120) {
        float age = vUv.x, y = vUv.y, along = vTint.w;
        int style = shape - 100;
        float left = 1.0 - age;
        if (style == 0) { float e = 1.0 - abs(y * 2.0 - 1.0); a = smoothstep(0.0, 0.5, e) * left; core = smoothstep(0.45, 1.0, e); }
        else if (style == 1) { a = pow(left, 1.4) * smoothstep(0.0, 0.9, y) * (1.0 - smoothstep(0.93, 1.0, y)); core = smoothstep(0.65, 0.95, y) * left; a *= 0.8; }
        else if (style == 2) { float k = smoothstep(0.35 * age + 0.1, 1.0, y); a = k * k * pow(left, 1.2) * 0.75 + Band(y - 0.95, 0.02, 0.04) * left; core = smoothstep(0.8, 0.97, y); }
        else if (style == 3) {
            float w = max(fwidth(y), 0.006), l = 0.0;
            for (int i = 0; i < 5; ++i) l = max(l, Band(y - 0.14 - 0.18 * float(i), 0.012, w * 1.3));
            float cell = floor(along * 4.0), row = floor(Hash(vec2(cell, 3.0)) * 5.0);
            vec2 q = vec2(fract(along * 4.0) - 0.5, (y - 0.14 - 0.18 * row) * 1.1) * vec2(4.2, 8.0);
            float note = 1.0 - smoothstep(0.75, 1.0, length(vec2(q.x - q.y * 0.35, q.y)));
            a = (max(l, note) + 0.10) * smoothstep(0.0, 0.45, left); core = note * 0.8 + l * 0.35;
        }
        else if (style == 4) { float n = Noise(vec2(along * 7.0 - uTime * 2.5, y * 4.0 - uTime * 5.0)) * 0.65 + Noise(vec2(along * 16.0, y * 9.0 - uTime * 9.0)) * 0.35; float e = smoothstep(0.0, 0.35, y) * left * 1.5 - n * (0.35 + age); a = smoothstep(0.0, 0.28, e) * (1.0 - smoothstep(0.96, 1.0, y)); core = smoothstep(0.6, 1.3, e); }
        else if (style == 5) {
            float t = floor(uTime * 18.0), b = 0.0;
            for (int i = 0; i < 3; ++i) { float s = float(i) * 7.3 + t; float c = 0.5 + (Noise(vec2(along * 9.0, s)) - 0.5) * 1.1 + (Noise(vec2(along * 27.0, s)) - 0.5) * 0.35; b += 0.022 / (abs(y - c) + 0.012); }
            a = clamp(b * 0.55, 0.0, 1.0) * left; core = smoothstep(0.6, 1.4, b);
        }
        else if (style == 6) { float n = Noise(vec2(along * 2.2, y * 22.0)), m = Noise(vec2(along * 9.0, y * 7.0)); a = smoothstep(0.0, 0.16, left * 1.25 - n * 0.75 * (0.3 + age) - m * 0.22) * smoothstep(0.0, 0.1 + 0.25 * m, y) * (1.0 - smoothstep(0.9, 1.0, y)) * 0.95; }
        else if (style == 7) { vec2 c = vec2(floor(along * 16.0), floor(y * 8.0)); float h = Hash(c); a = step(h, left * 1.1) * step(0.12, y + h * 0.1) * (0.55 + 0.45 * Hash(c + 7.0)); core = step(0.8, Hash(c + 3.0)); }
        else if (style == 8) { float n = Noise(vec2(along * 3.0 - uTime * 0.6, y * 3.0 + uTime * 0.4)) * 0.6 + Noise(vec2(along * 8.0, y * 6.0)) * 0.4; a = smoothstep(0.15, 0.75, n + left * 0.5 - 0.15) * sin(y * PI) * left * 0.6; }
        else { float w = fwidth(y); float row = floor(y * 9.0); float on = step(0.45, Hash(vec2(floor(along * 11.0 + row * 2.3), row))); a = (on * Band(fract(y * 9.0) - 0.5, 0.26, w * 9.0) + 0.08) * left; core = on * step(0.8, Hash(vec2(row, 2.0))); }
    } else if (shape < 200) { // Soft light around a blade, or a column
        float e = 1.0 - abs(vUv.y * 2.0 - 1.0);
        a = shape == 120 ? e * e : smoothstep(0.0, 0.6, e) * (0.75 + 0.25 * sin(vUv.y * 40.0 + uTime));
        if (shape == 121) a *= exp(-vTint.w * 0.9);
    } else if (shape == 210) { // Wave that opens and fades
        float t = vTint.w, r = length(vUv), k = 1.0 - (1.0 - t) * (1.0 - t), w = max(fwidth(r), 0.006);
        float d = r - k * 0.94;
        a = (exp(-abs(d) * 26.0) + Band(d, 0.012, w * 1.5) + 0.6 * Band(r - k * 0.62, 0.007, w * 1.5) + 0.10 * step(r, k * 0.94)) * (1.0 - t) * (1.0 - smoothstep(0.94, 1.0, r));
        core = Band(d, 0.012, w);
    } else {
        float r = length(vUv), ang = atan(vUv.x, vUv.y), w = max(fwidth(r), 0.004) * 1.4, k = 0.0, t = vTint.w;
        int sa = int(mod(vMisc.z, 64.0) + 0.5), sb = int(vMisc.z / 64.0);
        int type = shape - 200;
        glow = 1.0;
        float sw = clamp(w * 4.0, 0.03, 0.2);
        if (type == 1) {
            a = Band(r - 0.97, 0.010, w) + Band(r - 0.74, 0.007, w) + Band(r - 0.28, 0.006, w);
            vec2 q = Around(ang, r, 14.0, 0.855, 0.12, k);
            a += Sym(8 + int(mod(k, 3.0)), q, sw);
            a += (Band(Polygon(vUv, 3.0, 0.0) - 0.365, 0.006, w) + Band(Polygon(vUv, 3.0, PI) - 0.365, 0.006, w)) * step(r, 0.735);
            a += Sym(sa, vUv / 0.24, sw);
        } else if (type == 2) {
            for (int i = 0; i < 5; ++i) a += Band(r - 0.60 - 0.085 * float(i), 0.0045, w);
            float s = 2.0 * PI / 16.0, c = floor(ang / s + 0.5);
            vec2 q = Around(ang, r, 16.0, 0.66 + 0.0425 * floor(Hash(vec2(mod(c + 16.0, 16.0), 1.0)) * 5.0), 0.12, k);
            float n = Sym(4 + int(mod(k, 3.0)), q, sw);
            a += n; core = n;
            a += Sym(7, vUv / 0.50, sw * 0.6) + Band(r - 0.50, 0.005, w);
        } else if (type == 3) {
            float sweep = fract(ang / (2.0 * PI) - t * 0.4);
            a = Band(r - 0.97, 0.008, w) + 0.6 * Band(r - 0.64, 0.005, w) + 0.6 * Band(r - 0.32, 0.005, w);
            a += 0.5 * (Band(vUv.x, 0.004, w) + Band(vUv.y, 0.004, w)) * step(r, 0.97);
            a += pow(sweep, 5.0) * 0.55 * step(r, 0.97) + Band(r - 0.90, 0.03, w) * step(0.5, fract(ang * 11.459)) * 0.5;
        } else if (type == 4) {
            float q = fract(r * 2.6 - t * 0.55);
            a = pow(q, 7.0) * (1.0 - smoothstep(0.55, 1.0, r)) * 1.1 + Band(r - 0.97, 0.005, w) * 0.3 + exp(-r * r * 9.0) * 0.16;
        } else if (type == 5) {
            a = Band(Polygon(vUv, 6.0, 0.0) - 0.82, 0.009, w) + Band(Polygon(vUv, 6.0, 0.0) - 0.74, 0.004, w);
            a += Band(Polygon(vUv, 3.0, t * 0.4) - 0.36, 0.007, w) + Band(Polygon(vUv, 3.0, PI - t * 0.4) - 0.36, 0.007, w);
            a += Band(r - 0.22, 0.007, w);
            vec2 q = Around(ang, r, 6.0, 0.86, 0.11, k);
            a += Sym(sa, q, sw);
        } else if (type == 6) {
            float tooth = 0.86 + 0.09 * smoothstep(-0.25, 0.25, cos(ang * 16.0));
            a = Band(r - tooth, 0.010, w * 1.6) + Band(r - 0.70, 0.009, w) + Band(r - 0.26, 0.010, w);
            a += Band(sin(ang * 3.0) * r, 0.05, w * 3.0) * step(0.26, r) * step(r, 0.70) * 0.6;
            for (int i = 0; i < 3; ++i) { float b = float(i) * 2.0944 + t * 0.2; vec2 q = vUv - vec2(sin(b), cos(b)) * 0.48; float c = cos(t), s = sin(t); a += Sym(27, mat2(c, -s, s, c) * q / 0.22, sw); }
        } else if (type == 7) {
            a = Band(r - 0.97, 0.008, w) + Band(r - 0.64, 0.005, w);
            vec2 q = Around(ang, r, 10.0, 0.805, 0.15, k);
            a += Sym(mod(k, 2.0) < 0.5 ? sa : sb, q, sw);
            a += Sym(sa, vUv / 0.42, sw * 0.6) * 0.85;
        } else {
            float n = Noise(vec2(ang * 3.0, r * 4.0 - t * 0.9)) * 0.5 + Noise(vUv * 6.0 + t * 0.3) * 0.5;
            a = smoothstep(1.0, 0.45, r + n * 0.4) * 0.85;
            FragColor = vec4(mix(vColor.rgb * 0.10, vColor.rgb, smoothstep(0.35, 0.95, r + n * 0.25)) * a * vColor.a * 0.85, a * vColor.a);
            return;
        }
        a = clamp(a, 0.0, 1.0) * (1.0 - smoothstep(0.985, 1.0, r)) + exp(-abs(r - 0.96) * 14.0) * 0.16 * (1.0 - smoothstep(0.97, 1.02, r));
        core = max(core, smoothstep(0.75, 1.0, a) * 0.2);
    }
    a = clamp(a, 0.0, 1.0) * vColor.a;
    a *= 1.0 - clamp((distance(uCameraPos, vPos) - uFog.x) / uFog.y, 0.0, 1.0) * uFog.z;
    if (a < 0.003) discard;
    vec3 col = mix(vColor.rgb, vTint.rgb, clamp(core, 0.0, 1.0) * 0.55) * (shape < 100 ? 0.88 : 1.0 + 0.12 * glow);
    FragColor = vec4(min(col, vec3(1.6)) * a, a * (1.0 - add));
}
)";

} // namespace

struct ExtrasRenderData {
    Shader solid, glow;
    GLuint vao = 0, vbo = 0, symbols = 0;
    bool ready = false;

    bool Initialize() {
        if (!CompileWorldShader(solid, kSolidVs, kSolidFs) || !CompileWorldShader(glow, kGlowVs, kGlowFs)) return false;
        glGenVertexArrays(1, &vao);
        glGenBuffers(1, &vbo);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        const GLint count[6] = {3, 3, 2, 4, 4, 4};
        size_t at = 0;
        for (GLuint i = 0; i < 6; ++i) {
            glEnableVertexAttribArray(i);
            glVertexAttribPointer(i, count[i], GL_FLOAT, GL_FALSE, sizeof(ExtraVertex), reinterpret_cast<void*>(at * sizeof(float)));
            at += static_cast<size_t>(count[i]);
        }
        glBindVertexArray(0);

        const std::vector<uint8_t> px = BuildExtraSymbolAtlas(kCell);
        glGenTextures(1, &symbols);
        glBindTexture(GL_TEXTURE_2D, symbols);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, 0x8229, kCell * 8, kCell * 6, 0, GL_RED, GL_UNSIGNED_BYTE, px.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        return true;
    }
};

void Renderer::DrawExtras(const glm::mat4& viewProj, const glm::vec3& camPos, const Scene& scene, const OgreRenderSettings& og, bool ogreMode, bool glow, float time) {
    if (!scene.extrasWorld) return;
    const std::vector<ExtraVertex>& verts = glow ? scene.extrasWorld->Glow() : scene.extrasWorld->Solid();
    if (verts.empty()) return;
    if (!extras_) {
        extras_ = std::make_shared<ExtrasRenderData>();
        extras_->ready = extras_->Initialize();
    }
    if (!extras_->ready) return;

    const Shader& sh = glow ? extras_->glow : extras_->solid;
    sh.Bind();
    sh.SetMat4("uViewProj", viewProj);
    sh.SetVec3("uCameraPos", camPos);
    sh.SetFloat("uTime", std::fmod(time, 600.0f));
    const bool fog = ogreMode || scene.terrainWorld;
    sh.SetVec4("uFog", glm::vec4(og.fogStartMeters, std::max(og.fogRangeMeters, 1.0f), fog ? std::min(og.fogDensity, scene.terrainWorld ? 1.0f : 0.9f) : 0.0f, 0.0f));
    if (glow) {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, extras_->symbols);
        sh.SetInt("uSymbols", 0);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
    } else {
        sh.SetVec3("uFogColor", og.fogColor);
        sh.SetInt("uOgreMode", ogreMode ? 1 : 0);
        sh.SetFloat("uExposure", og.exposure);
        sh.SetVec3("uColorGradeTint", og.colorGradeTint);
        sh.SetFloat("uGsDitherStrength", og.gsDitherStrength);
        sh.SetInt("uGs16BitQuantize", og.gs16BitQuantize ? 1 : 0);
        UploadLightsToShader(sh, scene);
        BindShadowUniforms(sh, scene);
    }
    const GLboolean culled = glIsEnabled(GL_CULL_FACE);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(extras_->vao);
    glBindBuffer(GL_ARRAY_BUFFER, extras_->vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(ExtraVertex)), verts.data(), GL_DYNAMIC_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(verts.size()));
    glBindVertexArray(0);
    if (culled) glEnable(GL_CULL_FACE);
    if (glow) {
        glDepthMask(GL_TRUE);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
}

} // namespace oge
