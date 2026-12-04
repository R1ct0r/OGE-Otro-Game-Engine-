// Environment drawing: sky dome, transform guides, PS2 rain (with occlusion map), grass and FEGO fluids.
// Moved verbatim from src/render/renderer.cpp during the Step 3 reorganisation (no behaviour change).

#include "render/renderer.hpp"
#include "procgen/terrain_world.hpp"

#include "animation/scene_evaluator.hpp"
#include "environment/env_systems.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <vector>
#include "render/renderer_internal.hpp"

namespace oge {

using namespace render_detail;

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

void Renderer::DrawThirdPersonCameraGizmo(const glm::mat4& viewProj, const Scene& scene, float aspectRatio) {
    if (brushVao_ == 0 || brushVbo_ == 0) return;
    std::vector<glm::vec3> lines;
    glm::vec3 camPos(0.0f), focus(0.0f);
    if (!BuildThirdPersonCameraGizmo(scene, aspectRatio, lines, &camPos, &focus)) return;

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_DEPTH_TEST);
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetMat4("uModel", glm::mat4(1.0f));
    glBindVertexArray(brushVao_);
    glBindBuffer(GL_ARRAY_BUFFER, brushVbo_);

    // Faint aim line from the lens to the point it looks at (over the character's head)
    const glm::vec3 aim[2] = {camPos, focus};
    glLineWidth(1.0f);
    lineShader_.SetVec4("uColor", glm::vec4(0.85f, 0.88f, 0.95f, 0.28f));
    glBufferData(GL_ARRAY_BUFFER, sizeof(aim), aim, GL_DYNAMIC_DRAW);
    glDrawArrays(GL_LINES, 0, 2);

    // Camera body (pyramid + frame + up triangle), Blender style
    glLineWidth(2.0f);
    lineShader_.SetVec4("uColor", glm::vec4(0.90f, 0.92f, 0.96f, 0.95f));
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(lines.size() * sizeof(glm::vec3)), lines.data(), GL_DYNAMIC_DRAW);
    glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(lines.size()));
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
    if (!rainNow_.enabled || rainDepthFbo_ == 0 || rainDepthTex_ == 0) {
        rainOcclusionReady_ = false;
        return;
    }

    const Ps2RainSettings& rs = rainNow_;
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

    if (scene.terrainWorld) DrawTerrainDepth(rainViewProj_, camPos, scene, 90.0f, false);

    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    rainOcclusionReady_ = true;
}

void Renderer::DrawPs2Rain(const glm::mat4& viewProj, const glm::vec3& camPos, const Scene&, float elapsedSeconds) {
    if (!rainNow_.enabled || rainVao_ == 0 || rainVbo_ == 0) return;

    const Ps2RainSettings& rs = rainNow_;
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
    grassShader_.SetFloat("uRainFog", rainNow_.enabled ? rainNow_.fogInfluence : 0.0f);
    {
        std::vector<glm::vec4> pushers;
        CollectGrassPushers(scene, camPos, pushers);
        grassShader_.SetInt("uPusherCount", static_cast<int>(pushers.size()));
        char uname[24];
        for (size_t i = 0; i < pushers.size(); ++i) {
            std::snprintf(uname, sizeof(uname), "uPushers[%d]", static_cast<int>(i));
            grassShader_.SetVec4(uname, pushers[i]);
        }
    }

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
            sh.SetFloat("uRainFog", rainNow_.enabled ? rainNow_.fogInfluence : 0.0f);
            sh.SetFloat("uRainWetness", rainNow_.enabled ? rainNow_.wetnessGloss : 0.0f);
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

} // namespace oge
