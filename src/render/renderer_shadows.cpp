// OGRE real-time shadow map.
//
// PS2 games mostly faked dynamic shadows (blob decals, projected textures, stencil volumes in a few titles
// such as MGS2/MGS3 and SotC's character shadows). OGRE renders one low-resolution depth map from the main
// shadow-casting light and samples it with a dithered 4-tap filter, which keeps the crisp, slightly
// grainy edge of those games while staying correct for any geometry. Point lights are not mapped
// (they would need a cube map); they keep their per-vertex lighting and baked shadows.

#include "render/renderer.hpp"

#include "render/renderer_internal.hpp"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace oge {

using namespace render_detail;

namespace {

/// Index (in UploadLightsToShader order) and object of the light that drives the shadow map, or -1.
int FindShadowLight(const Scene& scene, const SceneObject** outLight) {
    int count = 0;
    for (const auto& obj : scene.objects) {
        if (obj.shape != ShapeType::Light || count >= kMaxLights) continue;
        if (obj.light.castShadows &&
            (obj.light.type == LightType::Sun || obj.light.type == LightType::Spot) &&
            obj.light.intensity > 0.0f) {
            *outLight = &obj;
            return count;
        }
        ++count;
    }
    *outLight = nullptr;
    return -1;
}

bool CastsRealtimeShadow(const SceneObject& obj, const OgreMaterialLibrary& materials) {
    switch (obj.shape) {
    case ShapeType::Curve:
    case ShapeType::Empty:
    case ShapeType::Trigger:
    case ShapeType::Light:
    case ShapeType::Audio:
    case ShapeType::Fluid:
    case ShapeType::GodRay:
        return false;
    default:
        break;
    }
    if (obj.pegoType == PegoPhysicsType::WaterVolume) return false;
    const EvaluatedOgreSurface surf = materials.EvaluateSurface(obj.materialId);
    if (surf.hasCustomSurface) {
        if (surf.alphaMode == GsAlphaMode::AlphaBlend) return false;
        if (surf.surfaceType == OgreNodeType::Volume || surf.surfaceType == OgreNodeType::Water ||
            surf.surfaceType == OgreNodeType::Glass) {
            return false;
        }
    }
    return true;
}

} // namespace

void Renderer::EnsureShadowMap(int resolution) {
    resolution = std::clamp(resolution, 256, 2048);
    if (shadowFbo_ != 0 && shadowRes_ == resolution) return;
    DestroyShadowMap();

    glGenFramebuffers(1, &shadowFbo_);
    glGenTextures(1, &shadowTex_);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, resolution, resolution, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    // Hardware depth compare + bilinear = 2x2 PCF per tap
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const float borderFar[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, borderFar);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowTex_, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    const bool complete = (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (!complete) {
        DestroyShadowMap();
        return;
    }
    shadowRes_ = resolution;
}

void Renderer::DestroyShadowMap() {
    if (shadowFbo_) { glDeleteFramebuffers(1, &shadowFbo_); shadowFbo_ = 0; }
    if (shadowTex_) { glDeleteTextures(1, &shadowTex_); shadowTex_ = 0; }
    shadowRes_ = 0;
    shadowReady_ = false;
}

void Renderer::RenderOgreShadowMap(const Camera& camera, const Scene& scene, const OgreMaterialLibrary& materials) {
    shadowReady_ = false;
    shadowLightIndex_ = -1;
    const OgreRenderSettings& og = scene.ogreSettings;
    if (!og.realtimeShadows) return;

    const SceneObject* lightObj = nullptr;
    const int lightIndex = FindShadowLight(scene, &lightObj);
    if (lightIndex < 0 || lightObj == nullptr) return;

    EnsureShadowMap(og.shadowMapResolution);
    if (shadowFbo_ == 0) return;

    const glm::vec3 lightDir = glm::normalize(lightObj->rotation * glm::vec3(0.0f, 0.0f, -1.0f));
    const glm::vec3 upRef = (std::abs(lightDir.z) < 0.95f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
    const float texels = static_cast<float>(shadowRes_);

    if (lightObj->light.type == LightType::Sun) {
        // Orthographic map centred on the camera focus, snapped to whole texels so edges do not shimmer
        const float extent = std::clamp(og.shadowDistanceMeters, 5.0f, 400.0f);
        const glm::mat4 lightView = glm::lookAt(glm::vec3(0.0f), lightDir, upRef);
        glm::vec3 centerLs = glm::vec3(lightView * glm::vec4(camera.Target(), 1.0f));
        const float texelWorld = (2.0f * extent) / texels;
        centerLs.x = std::floor(centerLs.x / texelWorld) * texelWorld;
        centerLs.y = std::floor(centerLs.y / texelWorld) * texelWorld;
        const float depthHalf = extent * 3.0f;
        const glm::mat4 lightProj = glm::ortho(
            centerLs.x - extent, centerLs.x + extent,
            centerLs.y - extent, centerLs.y + extent,
            -centerLs.z - depthHalf, -centerLs.z + depthHalf
        );
        shadowViewProj_ = lightProj * lightView;
        shadowLightVec_ = glm::vec4(-lightDir, 0.0f);
        // About one texel of world-space slack, expressed in [0..1] depth units
        shadowBias_ = std::max(texelWorld * 0.6f / (2.0f * depthHalf), 1e-5f);
    } else {
        const float range = std::max(lightObj->light.rangeMeters, 1.0f);
        const float fovDeg = std::clamp(lightObj->light.spotAngleDeg + 6.0f, 10.0f, 170.0f);
        const glm::mat4 lightView = glm::lookAt(lightObj->position, lightObj->position + lightDir, upRef);
        const glm::mat4 lightProj = glm::perspective(glm::radians(fovDeg), 1.0f, 0.1f, range);
        shadowViewProj_ = lightProj * lightView;
        shadowLightVec_ = glm::vec4(lightObj->position, 1.0f);
        shadowBias_ = 0.00012f;
    }

    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    GLint prevViewport[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_VIEWPORT, prevViewport);

    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_);
    glViewport(0, 0, shadowRes_, shadowRes_);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
    // Slope-scaled offset removes acne on surfaces grazing the light
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.6f, 4.0f);

    for (const auto& obj : scene.objects) {
        if (!CastsRealtimeShadow(obj, materials)) continue;
        if (!obj.instanceFrames.empty()) {
            if (const InstanceFrame* iframe = obj.FindInstanceFrame(obj.evaluatedFrame)) {
                rainInstancedDepthShader_.Bind();
                DrawInstancedMesh(rainInstancedDepthShader_, shadowViewProj_, scene, obj, *iframe, 1.0f, nullptr, 0.0f);
            }
        } else {
            rainDepthShader_.Bind();
            rainDepthShader_.SetFloat("uLocalScale", 1.0f);
            if (obj.boge.enabled && obj.boge.runtimeFractured) {
                if (!obj.boge.renderChunks.empty()) {
                    DrawBogeChunks(rainDepthShader_, shadowViewProj_, obj, obj.color, nullptr, 0.0f);
                }
            } else {
                DrawSceneObjectGeometry(rainDepthShader_, shadowViewProj_, obj, 0.0f, 0);
            }
        }
    }

    if (scene.terrainWorld) DrawTerrainDepth(shadowViewProj_, camera.Target(), scene, std::clamp(og.shadowDistanceMeters, 5.0f, 400.0f) * 1.8f, true);

    glDisable(GL_POLYGON_OFFSET_FILL);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);

    shadowLightIndex_ = lightIndex;
    shadowReady_ = true;
}

void Renderer::BindShadowUniforms(const Shader& shader, const Scene& scene) const {
    const bool active = shadowReady_ && shadowTex_ != 0;
    shader.SetInt("uShadowEnabled", active ? 1 : 0);
    shader.SetMat4("uShadowViewProj", shadowViewProj_);
    // Sampler must always point at a depth texture unit (unit 5) to keep sampler2DShadow valid
    shader.SetInt("uShadowMap", 5);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);
    glActiveTexture(GL_TEXTURE0);
    if (!active) return;
    const OgreRenderSettings& og = scene.ogreSettings;
    const float texel = 1.0f / static_cast<float>(std::max(shadowRes_, 1));
    shader.SetVec2("uShadowTexel", glm::vec2(texel));
    shader.SetFloat("uShadowStrength", std::clamp(og.shadowStrength, 0.0f, 1.0f));
    shader.SetFloat("uShadowSoftness", std::clamp(og.shadowSoftness, 0.0f, 1.0f));
    shader.SetFloat("uShadowBias", shadowBias_);
    shader.SetVec4("uShadowLightVec", shadowLightVec_);
}

} // namespace oge
