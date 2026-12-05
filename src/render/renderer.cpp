// Renderer lifecycle: shader compilation, GPU buffers, scene asset upload and helper geometry.
// Moved verbatim from src/render/renderer.cpp during the Step 3 reorganisation (no behaviour change).

#include "render/renderer.hpp"
#include "extras/extras_world.hpp"
#include "procgen/terrain_world.hpp"
#include <string>

#include "animation/scene_evaluator.hpp"
#include "environment/env_systems.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <vector>
#include "render/renderer_internal.hpp"
#include "render/renderer_shaders.hpp"

namespace oge {

using namespace render_detail;

Renderer::~Renderer() {
    Shutdown();
}

bool Renderer::Initialize() {
    if (!litShader_.CompileFromSource(kLitVertexShader, kLitFragmentShader)) return false;
    if (!instancedLitShader_.CompileFromSource(kInstancedLitVertexShader, kLitFragmentShader)) return false;
    // OGRE vertex shaders share one VU1 lighting model, injected at "#pragma oge_lighting"
    auto withOgreLighting = [](const char* src) {
        std::string out(src);
        const std::string marker = "#pragma oge_lighting";
        const size_t at = out.find(marker);
        if (at != std::string::npos) {
            out.replace(at, marker.size(), kOgreLightingGlsl);
        }
        return out;
    };
    // The fragment shader uses it too: NOGE lights every pixel
    if (!ogreLitShader_.CompileFromSource(withOgreLighting(kOgreLitVertexShader), withOgreLighting(kOgreLitFragmentShader))) return false;
    if (!ogreInstancedLitShader_.CompileFromSource(withOgreLighting(kOgreInstancedLitVertexShader), withOgreLighting(kOgreLitFragmentShader))) return false;
    if (!ogreFurShader_.CompileFromSource(withOgreLighting(kOgreFurVertexShader), kOgreFurFragmentShader)) return false;
    if (!ogreGodRayShader_.CompileFromSource(kOgreGodRayVertexShader, kOgreGodRayFragmentShader)) return false;
    if (!ogreSkyShader_.CompileFromSource(kOgreSkyVertexShader, kOgreSkyFragmentShader)) return false;
    if (!ogreBloomShader_.CompileFromSource(kOgreCrtVertexShader, kOgreBloomFragmentShader)) return false;
    if (!ogreCrtShader_.CompileFromSource(kOgreCrtVertexShader, kOgreCrtFragmentShader)) return false;
    if (!ogreCompositeShader_.CompileFromSource(kOgreCrtVertexShader, kOgreCompositeFragmentShader)) return false;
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
            if (m.uvVbo) glDeleteBuffers(1, &m.uvVbo);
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
        if (m.uvVbo) glDeleteBuffers(1, &m.uvVbo);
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
    if (ogreCompositeFbo_) { glDeleteFramebuffers(1, &ogreCompositeFbo_); ogreCompositeFbo_ = 0; }
    if (ogreCompositeTex_) { glDeleteTextures(1, &ogreCompositeTex_); ogreCompositeTex_ = 0; }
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

    // GS-resolution composite target (post-process pass 1)
    glGenFramebuffers(1, &ogreCompositeFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, ogreCompositeFbo_);
    glGenTextures(1, &ogreCompositeTex_);
    glBindTexture(GL_TEXTURE_2D, ogreCompositeTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, targetWidth, targetHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ogreCompositeTex_, 0);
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
            if (asset.uvs.size() == asset.vertices.size()) {
                glGenBuffers(1, &buf.uvVbo);
                glBindBuffer(GL_ARRAY_BUFFER, buf.uvVbo);
                glBufferData(
                    GL_ARRAY_BUFFER,
                    static_cast<GLsizeiptr>(asset.uvs.size() * sizeof(glm::vec2)),
                    asset.uvs.data(),
                    GL_STATIC_DRAW
                );
                glEnableVertexAttribArray(7);
                glVertexAttribPointer(7, 2, GL_FLOAT, GL_FALSE, sizeof(glm::vec2), nullptr);
            }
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
    DestroyShadowMap();
    DestroyGodRayDepth();
    DestroyNoge();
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
    const glm::vec3 sky = scene.terrainWorld ? scene.terrainWorld->Atmosphere().lightTint : glm::vec3(1.0f);
    for (const auto& obj : scene.objects) {
        if (obj.shape != ShapeType::Light || count >= kMaxLights) continue;
        char nameBuf[32];
        const glm::vec3 weather = obj.light.type == LightType::Sun ? sky : glm::vec3(1.0f);
        const glm::vec3 dir = glm::normalize(obj.rotation * glm::vec3(0.0f, 0.0f, -1.0f));
        const float spotCosOuter = std::cos(glm::radians(obj.light.spotAngleDeg * 0.5f));

        std::snprintf(nameBuf, sizeof(nameBuf), "uLightPos[%d]", count);
        shader.SetVec3(nameBuf, obj.position);
        std::snprintf(nameBuf, sizeof(nameBuf), "uLightDir[%d]", count);
        shader.SetVec3(nameBuf, dir);
        std::snprintf(nameBuf, sizeof(nameBuf), "uLightColor[%d]", count);
        shader.SetVec3(nameBuf, obj.light.color * weather);
        std::snprintf(nameBuf, sizeof(nameBuf), "uLightParams[%d]", count);
        shader.SetVec4(nameBuf, glm::vec4(
            static_cast<float>(obj.light.type),
            obj.light.intensity,
            obj.light.rangeMeters,
            spotCosOuter
        ));
        // Inner cone from Spot Blend (same falloff the LightBaker uses)
        const float innerHalfDeg = obj.light.spotAngleDeg * 0.5f * (1.0f - std::clamp(obj.light.spotBlend, 0.0f, 1.0f));
        std::snprintf(nameBuf, sizeof(nameBuf), "uLightSpotInner[%d]", count);
        shader.SetFloat(nameBuf, std::cos(glm::radians(innerHalfDeg)));
        ++count;
    }
    if (scene.extrasWorld && count > 0) { // Magic lights up what is near (scenes without lights keep their own look)
        for (const auto& l : scene.extrasWorld->Lights()) {
            if (count >= kMaxLights) break;
            const std::string i = "[" + std::to_string(count) + "]";
            shader.SetVec3(("uLightPos" + i).c_str(), l.pos);
            shader.SetVec3(("uLightDir" + i).c_str(), glm::vec3(0.0f, 0.0f, -1.0f));
            shader.SetVec3(("uLightColor" + i).c_str(), l.color);
            shader.SetVec4(("uLightParams" + i).c_str(), glm::vec4(0.0f, l.intensity, l.range, 0.0f));
            shader.SetFloat(("uLightSpotInner" + i).c_str(), 1.0f);
            ++count;
        }
    }
    shader.SetInt("uLightCount", count);
    shader.SetVec3("uHourTint", scene.terrainWorld ? scene.terrainWorld->Atmosphere().dayTint : glm::vec3(1.0f));
    shader.SetVec3("uAmbientSky", OgOf(scene).ambientSkyColor * sky);
    shader.SetVec3("uAmbientGround", OgOf(scene).ambientGroundColor * sky);
    shader.SetInt("uShadowLightIndex", shadowReady_ ? shadowLightIndex_ : -1);
}

} // namespace oge
