#pragma once

// Shader pieces shared by the terrain and the city: final colour and sun shadows.

#include "render/renderer_shaders.hpp"
#include "render/shader.hpp"
#include <string>
#include <utility>

namespace oge::render_detail {

inline constexpr const char* kFinishGlsl = R"(
uniform int uOgreMode;
uniform float uExposure;
uniform vec3 uColorGradeTint;
uniform float uGsDitherStrength;
uniform int uGs16BitQuantize;
float Bayer4x4(ivec2 p) {
    const int kBayer[16] = int[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
    return float(kBayer[(p.y & 3) * 4 + (p.x & 3)]) / 16.0 - 0.5;
}
vec3 Finish(vec3 col) {
    if (uOgreMode == 0) return clamp(col, 0.0, 1.0);
    col *= uExposure * uColorGradeTint;
    col = (col * (2.51 * col + 0.03)) / (col * (2.43 * col + 0.59) + 0.14);
    col = clamp(col + Bayer4x4(ivec2(gl_FragCoord.xy)) * (uGsDitherStrength / 31.0), 0.0, 1.0);
    if (uGs16BitQuantize == 1) col = floor(col * 31.0 + 0.5) / 31.0;
    return col;
}
)";

inline constexpr const char* kShadowGlsl = R"(
uniform int uShadowEnabled;
uniform sampler2DShadow uShadowMap;
uniform vec2 uShadowTexel;
uniform float uShadowStrength;
uniform float uShadowBias;
float SunVisible(vec4 coord) {
    if (uShadowEnabled == 0) return 1.0;
    vec3 p = coord.xyz / coord.w * 0.5 + 0.5;
    if (p.x <= 0.0 || p.y <= 0.0 || p.x >= 1.0 || p.y >= 1.0 || p.z >= 1.0) return 1.0;
    p.z -= uShadowBias * 2.0;
    float s = 0.0;
    for (int i = 0; i < 4; ++i) s += texture(uShadowMap, p + vec3((vec2(i & 1, i >> 1) - 0.5) * 1.4 * uShadowTexel, 0.0));
    vec2 e = smoothstep(vec2(0.0), vec2(0.08), min(p.xy, 1.0 - p.xy)); // Fades out at the border of the map
    return mix(1.0, s * 0.25, uShadowStrength * e.x * e.y);
}
)";

/// Compiles a shader after replacing "#pragma oge_lighting", "#pragma finish" and "#pragma shadow".
inline bool CompileWorldShader(Shader& sh, const std::string& vs, const std::string& fs) {
    auto expand = [](std::string s) {
        const std::pair<const char*, const char*> parts[3] = {{"#pragma oge_lighting", kOgreLightingGlsl}, {"#pragma finish", kFinishGlsl}, {"#pragma shadow", kShadowGlsl}};
        for (const auto& [key, text] : parts) {
            const size_t at = s.find(key);
            if (at != std::string::npos) s.replace(at, std::string(key).size(), text);
        }
        return s;
    };
    return sh.CompileFromSource(expand(vs).c_str(), expand(fs).c_str());
}

} // namespace oge::render_detail
