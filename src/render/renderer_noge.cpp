// NOGE: the third render engine. The scene is drawn with the OGRE materials and lights, but without the PS2
// limits and with per-pixel physically based light (see kOgreLitFragmentShader). Then, in this file:
// ambient occlusion, sky and light of the air, a low fog simulated as a small fluid that moves away from
// what crosses it, bloom, colour, anti-aliasing, and an FSR 1 style upscale with automatic resolution.

#include "render/renderer.hpp"

#include "render/noge_shaders.hpp"
#include "render/renderer_shaders.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

#ifndef GL_R8
#define GL_R8 0x8229
#endif
#ifndef GL_RED
#define GL_RED 0x1903
#endif
#ifndef GL_HALF_FLOAT
#define GL_HALF_FLOAT 0x140B
#endif

namespace oge {

using namespace render_detail;

namespace {

GLuint MakeTexture(GLint internal, int w, int h, GLenum format, GLenum type, GLint filter) {
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, internal, w, h, 0, format, type, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

GLuint MakeTarget(GLuint tex) {
    GLuint f = 0;
    glGenFramebuffers(1, &f);
    glBindFramebuffer(GL_FRAMEBUFFER, f);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    return f;
}

void Bind(int unit, GLuint tex) {
    glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
    glBindTexture(GL_TEXTURE_2D, tex);
}

} // namespace

struct NogeRenderData {
    Shader ao, aoBlur, atmosphere, bloomDown, bloomUp, grade, aa, upscale, sharpen;
    bool ready = false;

    // Targets of the current size
    int w = 0, h = 0, outW = 0, outH = 0;
    GLuint sceneFbo = 0, sceneColor = 0, sceneDepth = 0;
    GLuint aoFbo[2]{}, aoTex[2]{};
    GLuint litFbo = 0, litTex = 0;
    static constexpr int kLevels = 5;
    GLuint bloomFbo[kLevels]{}, bloomTex[kLevels]{};
    int bloomW[kLevels]{}, bloomH[kLevels]{};
    GLuint gradeFbo = 0, gradeTex = 0, aaFbo = 0, aaTex = 0, upFbo = 0, upTex = 0;

    // Low fog: density and velocity on a grid that follows the focus
    static constexpr int kFog = 64;
    static constexpr float kCell = 0.4f;
    GLuint fogTex = 0;
    std::vector<float> dens, vx, vy, tmpA, tmpB, tmpC;
    glm::ivec2 origin{0};
    bool fogStarted = false;
    std::unordered_map<uint32_t, glm::vec3> lastPos;
    float lastTime = -1.0f;
    glm::vec3 focus{0.0f};
    float base = 0.0f;

    // Automatic resolution: GPU time of the frame, read some frames later so nothing waits
    GLuint queries[4]{};
    bool pending[4]{};
    int head = 0;
    float gpuMs = 0.0f;
    float scale = 1.0f;

    bool Init() {
        const char* vs = kOgreCrtVertexShader;
        ready = ao.CompileFromSource(vs, kNogeAoFragmentShader) && aoBlur.CompileFromSource(vs, kNogeAoBlurFragmentShader) &&
                atmosphere.CompileFromSource(vs, kNogeAtmosphereFragmentShader) && bloomDown.CompileFromSource(vs, kNogeBloomDownFragmentShader) &&
                bloomUp.CompileFromSource(vs, kNogeBloomUpFragmentShader) && grade.CompileFromSource(vs, kNogeGradeFragmentShader) &&
                aa.CompileFromSource(vs, kNogeAaFragmentShader) && upscale.CompileFromSource(vs, kNogeUpscaleFragmentShader) &&
                sharpen.CompileFromSource(vs, kNogeSharpenFragmentShader);
        if (!ready) return false;
        fogTex = MakeTexture(GL_R8, kFog, kFog, GL_RED, GL_UNSIGNED_BYTE, GL_LINEAR);
        const size_t n = static_cast<size_t>(kFog * kFog);
        dens.assign(n, 1.0f);
        vx.assign(n, 0.0f);
        vy.assign(n, 0.0f);
        tmpA = tmpB = tmpC = dens;
        if (glGenQueries && glBeginQuery && glEndQuery && glGetQueryObjectiv && glGetQueryObjectui64v) glGenQueries(4, queries);
        return true;
    }

    void FreeTargets() {
        auto tex = [](GLuint& t) { if (t) { glDeleteTextures(1, &t); t = 0; } };
        auto fbo = [](GLuint& f) { if (f) { glDeleteFramebuffers(1, &f); f = 0; } };
        fbo(sceneFbo); tex(sceneColor); tex(sceneDepth);
        for (int i = 0; i < 2; ++i) { fbo(aoFbo[i]); tex(aoTex[i]); }
        fbo(litFbo); tex(litTex);
        for (int i = 0; i < kLevels; ++i) { fbo(bloomFbo[i]); tex(bloomTex[i]); }
        fbo(gradeFbo); tex(gradeTex); fbo(aaFbo); tex(aaTex); fbo(upFbo); tex(upTex);
        w = h = outW = outH = 0;
    }

    ~NogeRenderData() {
        FreeTargets();
        if (fogTex) glDeleteTextures(1, &fogTex);
        if (queries[0] && glDeleteQueries) glDeleteQueries(4, queries);
    }

    void Ensure(int nw, int nh, int ow, int oh) {
        if (nw == w && nh == h && ow == outW && oh == outH && sceneFbo) return;
        FreeTargets();
        w = nw; h = nh; outW = ow; outH = oh;
        sceneColor = MakeTexture(GL_RGBA8, w, h, GL_RGBA, GL_UNSIGNED_BYTE, GL_LINEAR);
        sceneDepth = MakeTexture(GL_DEPTH24_STENCIL8, w, h, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, GL_NEAREST);
        sceneFbo = MakeTarget(sceneColor);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, sceneDepth, 0);
        const int hw = std::max(w / 2, 1), hh = std::max(h / 2, 1);
        for (int i = 0; i < 2; ++i) {
            aoTex[i] = MakeTexture(GL_R8, hw, hh, GL_RED, GL_UNSIGNED_BYTE, GL_LINEAR);
            aoFbo[i] = MakeTarget(aoTex[i]);
        }
        litTex = MakeTexture(GL_RGBA16F, w, h, GL_RGBA, GL_HALF_FLOAT, GL_LINEAR);
        litFbo = MakeTarget(litTex);
        int bw = w, bh = h;
        for (int i = 0; i < kLevels; ++i) {
            bw = std::max(bw / 2, 1);
            bh = std::max(bh / 2, 1);
            bloomW[i] = bw;
            bloomH[i] = bh;
            bloomTex[i] = MakeTexture(GL_RGBA16F, bw, bh, GL_RGBA, GL_HALF_FLOAT, GL_LINEAR);
            bloomFbo[i] = MakeTarget(bloomTex[i]);
        }
        gradeTex = MakeTexture(GL_RGBA8, w, h, GL_RGBA, GL_UNSIGNED_BYTE, GL_LINEAR);
        gradeFbo = MakeTarget(gradeTex);
        aaTex = MakeTexture(GL_RGBA8, w, h, GL_RGBA, GL_UNSIGNED_BYTE, GL_LINEAR);
        aaFbo = MakeTarget(aaTex);
        if (w != outW || h != outH) {
            upTex = MakeTexture(GL_RGBA8, outW, outH, GL_RGBA, GL_UNSIGNED_BYTE, GL_LINEAR);
            upFbo = MakeTarget(upTex);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    // ------------------------------------------------------------------------------------------- Low fog

    float Sample(const std::vector<float>& f, float x, float y) const {
        x = std::clamp(x, 0.0f, kFog - 1.001f);
        y = std::clamp(y, 0.0f, kFog - 1.001f);
        const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
        const float tx = x - static_cast<float>(x0), ty = y - static_cast<float>(y0);
        auto at = [&](int i, int j) { return f[static_cast<size_t>(j * kFog + i)]; };
        return (at(x0, y0) * (1 - tx) + at(x0 + 1, y0) * tx) * (1 - ty) + (at(x0, y0 + 1) * (1 - tx) + at(x0 + 1, y0 + 1) * tx) * ty;
    }

    void Recentre(const glm::ivec2& wanted) {
        const glm::ivec2 shift = wanted - origin;
        if (shift == glm::ivec2(0)) return;
        auto move = [&](std::vector<float>& f, float fill) {
            std::vector<float> o(f.size(), fill);
            for (int y = 0; y < kFog; ++y) {
                for (int x = 0; x < kFog; ++x) {
                    const int sx = x + shift.x, sy = y + shift.y;
                    if (sx >= 0 && sy >= 0 && sx < kFog && sy < kFog) o[static_cast<size_t>(y * kFog + x)] = f[static_cast<size_t>(sy * kFog + sx)];
                }
            }
            f.swap(o);
        };
        move(dens, 1.0f);
        move(vx, 0.0f);
        move(vy, 0.0f);
        origin = wanted;
    }

    void StepFog(const Scene& scene, const Camera& camera, float time, float react) {
        float dt = lastTime < 0.0f ? 0.0f : std::clamp(time - lastTime, 0.0f, 0.05f);
        if (time < lastTime) dt = 0.0f; // Time went back (another frame of the timeline)
        lastTime = time;
        // Focus: the player, or what the camera looks at
        const SceneObject* hero = nullptr;
        for (const auto& o : scene.objects) {
            if (o.shape == ShapeType::Character) { hero = &o; break; }
        }
        if (hero) {
            glm::vec3 c;
            float r = 1.0f;
            Renderer::ComputeObjectWorldBounds(scene, *hero, c, r);
            focus = hero->position;
            base = std::min(hero->position.z, c.z - std::min(r, 1.2f));
        } else {
            focus = camera.Target();
            base = 0.0f;
        }
        const glm::ivec2 wanted = glm::ivec2(glm::floor(glm::vec2(focus) / kCell)) - glm::ivec2(kFog / 2);
        if (!fogStarted || std::abs(wanted.x - origin.x) > kFog / 2 || std::abs(wanted.y - origin.y) > kFog / 2) {
            origin = wanted;
            std::fill(dens.begin(), dens.end(), 1.0f);
            std::fill(vx.begin(), vx.end(), 0.0f);
            std::fill(vy.begin(), vy.end(), 0.0f);
            fogStarted = true;
        } else {
            Recentre(wanted);
        }
        if (dt <= 0.0f) return;
        // What moves pushes the fog: characters, companions and objects thrown around
        const glm::vec2 lo = glm::vec2(origin) * kCell;
        for (const auto& o : scene.objects) {
            if (o.shape == ShapeType::Light || o.shape == ShapeType::Audio || o.shape == ShapeType::Trigger || o.shape == ShapeType::Empty ||
                o.shape == ShapeType::Curve || o.shape == ShapeType::GodRay) continue;
            const glm::vec3 p = o.position;
            auto it = lastPos.find(o.id);
            const glm::vec3 before = it == lastPos.end() ? p : it->second;
            lastPos[o.id] = p;
            const glm::vec3 v = (p - before) / dt;
            const float speed = glm::length(glm::vec2(v));
            if (speed < 0.08f || speed > 60.0f || p.z > base + 3.0f) continue;
            const glm::vec2 g = (glm::vec2(p) - lo) / kCell;
            const float radius = (o.shape == ShapeType::Character || o.shape == ShapeType::Npc ? 0.9f : 0.7f) / kCell;
            for (int y = static_cast<int>(g.y - radius); y <= static_cast<int>(g.y + radius) + 1; ++y) {
                for (int x = static_cast<int>(g.x - radius); x <= static_cast<int>(g.x + radius) + 1; ++x) {
                    if (x < 0 || y < 0 || x >= kFog || y >= kFog) continue;
                    const glm::vec2 d = glm::vec2(static_cast<float>(x), static_cast<float>(y)) - g;
                    const float dl = glm::length(d), wt = 1.0f - dl / radius;
                    if (wt <= 0.0f) continue;
                    const glm::vec2 out = dl > 1e-3f ? d / dl : glm::vec2(0.0f);
                    const size_t i = static_cast<size_t>(y * kFog + x);
                    const float k = std::min(wt * 6.0f * dt, 1.0f) * react;
                    vx[i] += (v.x * 0.8f + out.x * speed * 0.7f - vx[i]) * k;
                    vy[i] += (v.y * 0.8f + out.y * speed * 0.7f - vy[i]) * k;
                    dens[i] = std::max(0.0f, dens[i] - wt * speed * 0.35f * dt * react);
                }
            }
        }
        // Semi-Lagrangian advection, a little diffusion, and the fog slowly coming back
        const float damp = std::exp(-1.4f * dt), refill = 1.0f - std::exp(-0.3f * dt);
        for (int y = 0; y < kFog; ++y) {
            for (int x = 0; x < kFog; ++x) {
                const size_t i = static_cast<size_t>(y * kFog + x);
                const float bx = static_cast<float>(x) - vx[i] * dt / kCell, by = static_cast<float>(y) - vy[i] * dt / kCell;
                tmpA[i] = Sample(vx, bx, by) * damp;
                tmpB[i] = Sample(vy, bx, by) * damp;
                tmpC[i] = Sample(dens, bx, by);
            }
        }
        for (int y = 0; y < kFog; ++y) {
            for (int x = 0; x < kFog; ++x) {
                const size_t i = static_cast<size_t>(y * kFog + x);
                auto blur = [&](const std::vector<float>& f) {
                    const int xl = std::max(x - 1, 0), xr = std::min(x + 1, kFog - 1), yd = std::max(y - 1, 0), yu = std::min(y + 1, kFog - 1);
                    return f[i] * 0.6f + (f[static_cast<size_t>(y * kFog + xl)] + f[static_cast<size_t>(y * kFog + xr)] + f[static_cast<size_t>(yd * kFog + x)] + f[static_cast<size_t>(yu * kFog + x)]) * 0.1f;
                };
                vx[i] = blur(tmpA);
                vy[i] = blur(tmpB);
                dens[i] = std::clamp(tmpC[i] + (1.0f - tmpC[i]) * refill, 0.0f, 1.0f);
            }
        }
        if (lastPos.size() > 4096) lastPos.clear();
    }

    void UploadFog() {
        std::vector<uint8_t> px(dens.size());
        for (size_t i = 0; i < dens.size(); ++i) px[i] = static_cast<uint8_t>(std::clamp(dens[i], 0.0f, 1.0f) * 255.0f + 0.5f);
        glBindTexture(GL_TEXTURE_2D, fogTex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kFog, kFog, GL_RED, GL_UNSIGNED_BYTE, px.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    }

    // ---------------------------------------------------------------------------- Automatic resolution

    void ReadTimers() {
        if (!queries[0]) return;
        for (int k = 0; k < 4; ++k) {
            if (!pending[k]) continue;
            GLint available = 0;
            glGetQueryObjectiv(queries[k], GL_QUERY_RESULT_AVAILABLE, &available);
            if (!available) continue;
            uint64_t ns = 0;
            glGetQueryObjectui64v(queries[k], GL_QUERY_RESULT, &ns);
            pending[k] = false;
            const float ms = static_cast<float>(static_cast<double>(ns) / 1.0e6);
            gpuMs = gpuMs <= 0.0f ? ms : gpuMs * 0.85f + ms * 0.15f;
        }
    }
    bool Begin() {
        if (!queries[0] || pending[head]) return false;
        glBeginQuery(GL_TIME_ELAPSED, queries[head]);
        return true;
    }
    void End() {
        glEndQuery(GL_TIME_ELAPSED);
        pending[head] = true;
        head = (head + 1) % 4;
    }
    /// 60 fps leaves 16.7 ms: NOGE keeps about 12 for itself, the rest is for the game and the editor.
    void Adapt(const NogeSettings& s) {
        const float top = s.renderScale, low = std::min(s.minScale, top);
        if (!s.autoResolution) {
            scale = top;
            return;
        }
        if (gpuMs > 12.5f) scale -= 0.02f;
        else if (gpuMs > 0.0f && gpuMs < 8.5f) scale += 0.01f;
        scale = std::clamp(scale, low, top);
    }
};

void Renderer::RenderNoge(const Camera& camera, const ViewportRect& viewport, const Scene& scene, const OgreMaterialLibrary& materials, const TextureManager& textures,
                          uint32_t selectedObjectId, float elapsedSeconds, const TransformGuideOverlay& guide, bool playMode) {
    if (!noge_) {
        noge_ = std::make_shared<NogeRenderData>();
        if (!noge_->Init()) noge_->ready = false;
    }
    NogeRenderData& n = *noge_;
    const NogeSettings& ns = scene.noge;
    if (!n.ready) { // Without its shaders NOGE shows the scene as NOGRE does
        glViewport(viewport.x, viewport.y, viewport.width, viewport.height);
        RenderWorldContents(camera, viewport.width, viewport.height, scene, materials, textures, selectedObjectId, false, elapsedSeconds, guide, playMode);
        return;
    }
    n.ReadTimers();
    n.Adapt(ns);
    const float scale = std::round(n.scale * 50.0f) / 50.0f; // Steps, so the targets are not made again every frame
    const int w = std::max(64, static_cast<int>(std::round(static_cast<float>(viewport.width) * scale)));
    const int h = std::max(64, static_cast<int>(std::round(static_cast<float>(viewport.height) * scale)));
    lastNogeScale_ = scale;
    lastNogeGpuMs_ = n.gpuMs;
    n.Ensure(w, h, viewport.width, viewport.height);
    const bool timing = n.Begin();

    // The OGRE settings without the limits of the PS2
    nogeOg_ = scene.ogreSettings;
    nogeOg_.vertexSnapJitter = 0.0f;
    nogeOg_.gsDitherStrength = 0.0f;
    nogeOg_.gs16BitQuantize = false;
    nogeOg_.clutPaletteQuantize = false;
    nogeOg_.textureMipLodBias = 0.0f;
    nogeOg_.surfaceMicroGrit = 0.0f;
    nogeOg_.exposure = ns.exposure;
    nogeOg_.colorGradeTint = glm::vec3(1.0f);
    nogeOg_.shadowContrast = 1.0f;
    nogeOg_.shadowMapResolution = ns.shadowResolution;
    nogeOg_.shadowSoftness = ns.shadowSoftness;
    nogeOg_.shadowDistanceMeters = ns.shadowDistance;
    nogeOg_.motionBlurAmount = 0.0f;
    nogeOg_.defocusBlur = 0.0f;
    if (!scene.terrainWorld) nogeOg_.fogDensity = 0.0f; // The air is added afterwards, with the sky
    nogeActive_ = true;

    RenderOgreShadowMap(camera, scene, materials);
    glBindFramebuffer(GL_FRAMEBUFFER, n.sceneFbo);
    glViewport(0, 0, w, h);
    RenderWorldContents(camera, w, h, scene, materials, textures, selectedObjectId, true, elapsedSeconds, guide, playMode);
    nogeActive_ = false;

    const float aspect = static_cast<float>(w) / static_cast<float>(h);
    const glm::mat4 proj = camera.ProjectionMatrix(aspect);
    const glm::mat4 viewProj = proj * camera.ViewMatrix();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glDepthMask(GL_FALSE);
    glBindVertexArray(gridVao_);
    auto quad = [] { glDrawArrays(GL_TRIANGLES, 0, 6); };
    const int hw = std::max(w / 2, 1), hh = std::max(h / 2, 1);

    // 1. Ambient occlusion (half size) and its blur
    const bool ao = ns.ambientOcclusion > 0.01f;
    if (ao) {
        glBindFramebuffer(GL_FRAMEBUFFER, n.aoFbo[0]);
        glViewport(0, 0, hw, hh);
        n.ao.Bind();
        Bind(0, n.sceneDepth);
        n.ao.SetInt("uDepth", 0);
        n.ao.SetMat4("uInvProj", glm::inverse(proj));
        n.ao.SetVec2("uTexel", glm::vec2(1.0f / static_cast<float>(w), 1.0f / static_cast<float>(h)));
        n.ao.SetFloat("uRadius", ns.aoRadius);
        n.ao.SetFloat("uProjScale", 0.5f * static_cast<float>(h) * proj[1][1]);
        quad();
        glBindFramebuffer(GL_FRAMEBUFFER, n.aoFbo[1]);
        n.aoBlur.Bind();
        Bind(0, n.aoTex[0]);
        n.aoBlur.SetInt("uAo", 0);
        Bind(1, n.sceneDepth);
        n.aoBlur.SetInt("uDepth", 1);
        n.aoBlur.SetVec2("uTexel", glm::vec2(1.0f / static_cast<float>(hw), 1.0f / static_cast<float>(hh)));
        quad();
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, n.aoFbo[1]);
        glViewport(0, 0, hw, hh);
        glClearColor(1.0f, 1.0f, 1.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    // 2. Sky, air and low fog
    if (ns.lowFog > 0.001f) {
        n.StepFog(scene, camera, elapsedSeconds, ns.lowFogReact);
        n.UploadFog();
    }
    glm::vec3 sunDir(0.5550f, -0.4843f, 0.8274f), sunColor(1.0f, 0.95f, 0.85f);
    for (const auto& obj : scene.objects) {
        if (obj.shape == ShapeType::Light && obj.light.type == LightType::Sun) {
            sunDir = glm::normalize(obj.rotation * glm::vec3(0.0f, 0.0f, 1.0f));
            sunColor = obj.light.color;
            break;
        }
    }
    const EvaluatedOgreEnvironment env = materials.EvaluateEnvironment();
    const bool dome = env.active && textures.GetGlTexture(env.envTextureId) != 0;
    const float night = glm::smoothstep(0.05f, -0.2f, sunDir.z);
    glBindFramebuffer(GL_FRAMEBUFFER, n.litFbo);
    glViewport(0, 0, w, h);
    n.atmosphere.Bind();
    Bind(0, n.sceneColor);
    n.atmosphere.SetInt("uColor", 0);
    Bind(1, n.sceneDepth);
    n.atmosphere.SetInt("uDepth", 1);
    Bind(2, n.aoTex[1]);
    n.atmosphere.SetInt("uAo", 2);
    Bind(3, n.fogTex);
    n.atmosphere.SetInt("uFog", 3);
    n.atmosphere.SetMat4("uInvViewProj", glm::inverse(viewProj));
    n.atmosphere.SetVec3("uCameraPos", camera.Position());
    n.atmosphere.SetVec3("uSunDir", sunDir);
    n.atmosphere.SetVec3("uSunColor", sunColor * ns.sunStrength);
    n.atmosphere.SetInt("uDrawSky", !scene.terrainWorld && !dome ? 1 : 0);
    n.atmosphere.SetInt("uAerial", !scene.terrainWorld ? 1 : 0);
    n.atmosphere.SetFloat("uAoStrength", ao ? std::min(ns.ambientOcclusion, 1.0f) : 0.0f);
    n.atmosphere.SetFloat("uAtmosphere", ns.atmosphere);
    n.atmosphere.SetFloat("uHaze", ns.hazeDistance);
    n.atmosphere.SetFloat("uLowFog", ns.lowFog);
    n.atmosphere.SetFloat("uLowFogHeight", ns.lowFogHeight);
    n.atmosphere.SetFloat("uLowFogBase", n.base);
    n.atmosphere.SetVec3("uLowFogColor", ns.lowFogColor);
    n.atmosphere.SetVec3("uFogCenter", glm::vec3((glm::vec2(n.origin) + glm::vec2(NogeRenderData::kFog * 0.5f)) * NogeRenderData::kCell, NogeRenderData::kFog * NogeRenderData::kCell));
    n.atmosphere.SetFloat("uTime", elapsedSeconds);
    n.atmosphere.SetFloat("uNight", night);
    quad();

    // 3. Bloom: down to 1/32, then back up adding every level
    const bool bloom = ns.bloom > 0.005f;
    if (bloom) {
        n.bloomDown.Bind();
        n.bloomDown.SetInt("uSource", 0);
        n.bloomDown.SetFloat("uThreshold", ns.bloomThreshold);
        for (int i = 0; i < NogeRenderData::kLevels; ++i) {
            glBindFramebuffer(GL_FRAMEBUFFER, n.bloomFbo[i]);
            glViewport(0, 0, n.bloomW[i], n.bloomH[i]);
            Bind(0, i == 0 ? n.litTex : n.bloomTex[i - 1]);
            const int sw = i == 0 ? w : n.bloomW[i - 1], sh = i == 0 ? h : n.bloomH[i - 1];
            n.bloomDown.SetVec2("uTexel", glm::vec2(1.0f / static_cast<float>(sw), 1.0f / static_cast<float>(sh)));
            n.bloomDown.SetInt("uPrefilter", i == 0 ? 1 : 0);
            quad();
        }
        n.bloomUp.Bind();
        n.bloomUp.SetInt("uSource", 0);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        for (int i = NogeRenderData::kLevels - 1; i > 0; --i) {
            glBindFramebuffer(GL_FRAMEBUFFER, n.bloomFbo[i - 1]);
            glViewport(0, 0, n.bloomW[i - 1], n.bloomH[i - 1]);
            Bind(0, n.bloomTex[i]);
            n.bloomUp.SetVec2("uTexel", glm::vec2(1.0f / static_cast<float>(n.bloomW[i]), 1.0f / static_cast<float>(n.bloomH[i])));
            quad();
        }
        glDisable(GL_BLEND);
    }

    // 4. Colour
    glBindFramebuffer(GL_FRAMEBUFFER, n.gradeFbo);
    glViewport(0, 0, w, h);
    n.grade.Bind();
    Bind(0, n.litTex);
    n.grade.SetInt("uColor", 0);
    Bind(1, n.bloomTex[0]);
    n.grade.SetInt("uBloom", 1);
    n.grade.SetFloat("uBloomAmount", bloom ? ns.bloom * 0.35f : 0.0f);
    n.grade.SetFloat("uSaturation", ns.saturation);
    n.grade.SetFloat("uContrast", ns.contrast);
    n.grade.SetFloat("uWarmth", ns.warmth);
    n.grade.SetFloat("uVignette", ns.vignette);
    quad();

    // 5. Anti-aliasing
    GLuint image = n.gradeTex;
    if (ns.antialias) {
        glBindFramebuffer(GL_FRAMEBUFFER, n.aaFbo);
        n.aa.Bind();
        Bind(0, n.gradeTex);
        n.aa.SetInt("uSource", 0);
        n.aa.SetVec2("uTexel", glm::vec2(1.0f / static_cast<float>(w), 1.0f / static_cast<float>(h)));
        quad();
        image = n.aaTex;
    }

    // 6. Upscale to the window and sharpen
    if (n.upFbo) {
        glBindFramebuffer(GL_FRAMEBUFFER, n.upFbo);
        glViewport(0, 0, viewport.width, viewport.height);
        n.upscale.Bind();
        Bind(0, image);
        n.upscale.SetInt("uSource", 0);
        n.upscale.SetVec2("uSourceSize", glm::vec2(static_cast<float>(w), static_cast<float>(h)));
        quad();
        image = n.upTex;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(viewport.x, viewport.y, viewport.width, viewport.height);
    n.sharpen.Bind();
    Bind(0, image);
    n.sharpen.SetInt("uSource", 0);
    n.sharpen.SetVec2("uTexel", glm::vec2(1.0f / static_cast<float>(viewport.width), 1.0f / static_cast<float>(viewport.height)));
    n.sharpen.SetFloat("uSharpness", ns.sharpen * (n.upFbo ? 1.0f : 0.6f));
    quad();

    glBindVertexArray(0);
    for (int u = 3; u >= 0; --u) Bind(u, 0);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    if (timing) n.End();
}

void Renderer::DestroyNoge() { noge_.reset(); }

} // namespace oge
