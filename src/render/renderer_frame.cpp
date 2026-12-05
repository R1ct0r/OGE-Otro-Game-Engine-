// Frame composition: world pass, OGRE PS2 post-processing (bloom/CRT), grid, Z axis and 3D cursor.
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

namespace {

/// True when the object is drawn with real per-vertex UVs (skinned characters, or meshes imported with UVs).
bool ObjectUsesMeshUv(const Scene& scene, const SceneObject& obj) {
    if (obj.shape == ShapeType::Character || obj.shape == ShapeType::Npc) return true;
    if (obj.shape != ShapeType::Mesh || !obj.softBodyDeformedVertices.empty() ||
        (obj.boge.enabled && obj.boge.runtimeFractured)) {
        return false;
    }
    uint32_t assetId = obj.meshAssetId;
    if (!obj.instanceFrames.empty()) {
        const InstanceFrame* iframe = obj.FindInstanceFrame(obj.evaluatedFrame);
        if (iframe == nullptr) return false;
        assetId = iframe->prototypeAssetId;
    } else if (const MeshFrame* mf = obj.FindMeshFrame(obj.evaluatedFrame)) {
        assetId = mf->meshAssetId;
    }
    const MeshAsset* asset = scene.FindMeshAsset(assetId);
    return asset != nullptr && !asset->uvs.empty() && asset->uvs.size() == asset->vertices.size();
}

} // namespace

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
        // PS2 games cleared the frame to the fog colour so distant geometry melts into the horizon.
        // Blend the old dark backdrop toward the (exposed + tone-mapped) fog colour by the fog density.
        const OgreRenderSettings& fogOg = OgOf(scene);
        auto aces = [](float x) { return std::clamp((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), 0.0f, 1.0f); };
        const glm::vec3 fogLin = fogOg.fogColor * 0.85f * fogOg.exposure * fogOg.colorGradeTint;
        const glm::vec3 fogOut(aces(fogLin.r), aces(fogLin.g), aces(fogLin.b));
        const float fogMix = std::clamp(fogOg.fogDensity, 0.0f, 1.0f) * 0.85f;
        const glm::vec3 bg = glm::mix(glm::vec3(0.065f, 0.070f, 0.095f), fogOut, fogMix);
        // NOGE paints its own sky where nothing was drawn; black lets the editor grid lie on top of it
        if (nogeActive_ && !scene.terrainWorld) glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        else glClearColor(bg.r, bg.g, bg.b, 1.0f);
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

    std::vector<const SceneObject*> selectedObjs; // The active one first
    auto alsoSelected = [&](uint32_t id) {
        return !playMode && std::find(guide.alsoSelected.begin(), guide.alsoSelected.end(), id) != guide.alsoSelected.end();
    };
    const bool terrainVisible = scene.terrainWorld && guide.isolatedGrassPaintObjId == 0 && (playMode || guide.materialAssignObjId == 0);
    if (terrainVisible && !(ogreMode && env.active && envGlTex != 0)) {
        DrawTerrainSky(viewProj, camPos, scene, ogreMode, elapsedSeconds);
    }

    // Helper to bind OGRE surface parameters & textures
    OgreRenderSettings og = OgOf(scene);
    if (terrainVisible) { // Objects melt into the same haze as the terrain
        const TerrainAtmosphere& air = scene.terrainWorld->Atmosphere();
        og.fogStartMeters = air.hazeStart;
        og.fogRangeMeters = air.hazeEnd - air.hazeStart;
        og.fogColor = air.skyHorizon;
        og.fogDensity = 1.0f;
    }
    auto bindOgreSurface = [&](const Shader& sh, const SceneObject& obj, const EvaluatedOgreSurface& surf, GLuint bakedVbo) {
        sh.SetVec3("uCameraPos", camPos);
        sh.SetVec2("uGsResolution", gsRes);
        sh.SetFloat("uVertexSnapJitter", og.vertexSnapJitter);
        sh.SetFloat("uFogStartMeters", og.fogStartMeters);
        sh.SetFloat("uFogRangeMeters", std::max(og.fogRangeMeters, 1.0f));
        sh.SetFloat("uTime", elapsedSeconds);
        sh.SetVec2("uUvOffset", obj.uvOffset);
        sh.SetVec2("uUvScale", obj.uvScale);
        sh.SetFloat("uUvRotRad", obj.uvRotationRad);
        sh.SetInt("uUseMeshUv", ObjectUsesMeshUv(scene, obj) ? 1 : 0);
        const bool rainEnvActive = rainNow_.enabled && (guide.isolatedGrassPaintObjId == 0);
        sh.SetFloat("uRainFog", rainEnvActive ? rainNow_.fogInfluence : 0.0f);
        sh.SetFloat("uRainWetness", rainEnvActive ? rainNow_.wetnessGloss : 0.0f);
        {
            const bool shelterMap = rainEnvActive && rainOcclusionReady_ && rainDepthTex_ != 0;
            sh.SetInt("uHasRainOcclusion", shelterMap ? 1 : 0);
            if (shelterMap) {
                sh.SetMat4("uRainViewProj", rainViewProj_);
                glActiveTexture(GL_TEXTURE0 + 6);
                glBindTexture(GL_TEXTURE_2D, rainDepthTex_);
                sh.SetInt("uRainDepthTex", 6);
                glActiveTexture(GL_TEXTURE0);
            }
        }

        sh.SetFloat("uTexLodBias", og.textureMipLodBias);
        sh.SetFloat("uShadowContrast", og.shadowContrast);
        sh.SetFloat("uExposure", og.exposure);
        sh.SetFloat("uFogDensity", og.fogDensity);
        sh.SetVec3("uFogColor", og.fogColor);
        sh.SetVec3("uColorGradeTint", og.colorGradeTint);
        sh.SetFloat("uGsDitherStrength", og.gsDitherStrength);
        sh.SetInt("uGs16BitQuantize", og.gs16BitQuantize ? 1 : 0);

        UploadLightsToShader(sh, scene);
        BindShadowUniforms(sh, scene);
        sh.SetInt("uNoge", nogeActive_ ? 1 : 0);
        if (nogeActive_) {
            const NogeSettings& ns = scene.noge;
            sh.SetFloat("uNogeDoll", obj.shape == ShapeType::Character || obj.shape == ShapeType::Npc ? ns.dollShading : 0.0f);
            sh.SetFloat("uNogeSpec", ns.specular);
            sh.SetFloat("uNogeSky", ns.skyLight);
            sh.SetFloat("uNogeSun", ns.sunStrength);
        }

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
        sh.SetInt("uUseMeshUv", ObjectUsesMeshUv(scene, obj) ? 1 : 0);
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

    if (terrainVisible) DrawTerrain(viewProj, camPos, scene, ogreMode, elapsedSeconds);

    // 1. Opaque scene objects & Light bulbs
    for (const auto& obj : scene.objects) {
        const bool isSelected = (!matAssignIsolated && obj.id != 0 && (obj.id == selectedObjectId || alsoSelected(obj.id)));
        if (isSelected) {
            if (obj.id == selectedObjectId) selectedObjs.insert(selectedObjs.begin(), &obj);
            else selectedObjs.push_back(&obj);
        }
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
            ogreFurShader_.SetVec3("uCameraPos", camPos);
            ogreFurShader_.SetFloat("uFogStartMeters", og.fogStartMeters);
            ogreFurShader_.SetFloat("uFogRangeMeters", std::max(og.fogRangeMeters, 1.0f));
            ogreFurShader_.SetFloat("uShadowContrast", og.shadowContrast);
            ogreFurShader_.SetFloat("uExposure", og.exposure);
            ogreFurShader_.SetFloat("uFogDensity", og.fogDensity);
            ogreFurShader_.SetVec3("uFogColor", og.fogColor);
            ogreFurShader_.SetVec3("uColorGradeTint", og.colorGradeTint);
            ogreFurShader_.SetFloat("uGsDitherStrength", og.gsDitherStrength);
            ogreFurShader_.SetInt("uGs16BitQuantize", og.gs16BitQuantize ? 1 : 0);
            {
                const bool rainEnv = rainNow_.enabled && (guide.isolatedGrassPaintObjId == 0);
                ogreFurShader_.SetFloat("uRainFog", rainEnv ? rainNow_.fogInfluence : 0.0f);
                ogreFurShader_.SetFloat("uRainWetness", rainEnv ? rainNow_.wetnessGloss : 0.0f);
            }
            UploadLightsToShader(ogreFurShader_, scene);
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

    if (!isolatedAny && !wireframe) DrawExtras(viewProj, camPos, scene, og, ogreMode, false, elapsedSeconds);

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
            const bool isSel = (obj.id != 0 && (obj.id == selectedObjectId || alsoSelected(obj.id)));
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

    if (terrainVisible && !wireframe) DrawTerrainWater(viewProj, camPos, scene, ogreMode, elapsedSeconds, !playMode);

    if (!transparentQueue.empty() && !isolatedAny) {
        if (wireframe) {
            glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
        }
        glDepthMask(GL_FALSE);
        for (const SceneObject* tObj : transparentQueue) {
            const bool isSelected = (tObj->id != 0 && (tObj->id == selectedObjectId || alsoSelected(tObj->id)));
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
        // The volume shader stops each ray at the scene surface using a copy of the depth buffer.
        // If the copy is not possible, the ordinary depth test is used instead.
        const bool hasSceneDepth = CaptureSceneDepthForGodRays();
        GLint vpRect[4] = {0, 0, 1, 1};
        glGetIntegerv(GL_VIEWPORT, vpRect);
        const glm::vec4 viewportRect(
            static_cast<float>(vpRect[0]), static_cast<float>(vpRect[1]),
            static_cast<float>(vpRect[2]), static_cast<float>(vpRect[3])
        );
        const GLboolean depthTestWasOn = glIsEnabled(GL_DEPTH_TEST);
        if (hasSceneDepth) glDisable(GL_DEPTH_TEST);
        else glEnable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glDepthMask(GL_FALSE);
        for (const SceneObject* grObj : godRayQueue) {
            DrawGodRayVolume(viewProj, camPos, ogreMode, scene, *grObj, elapsedSeconds, hasSceneDepth, viewportRect);
        }
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_TRUE);
        if (depthTestWasOn) glEnable(GL_DEPTH_TEST);
        else glDisable(GL_DEPTH_TEST);
    }

    if (!isolatedAny && !wireframe) DrawExtras(viewProj, camPos, scene, og, ogreMode, true, elapsedSeconds);

    if (!isolatedAny && rainNow_.enabled) {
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
        // Editor-only figure of the 3rd-person camera (never in P test mode or exported games)
        DrawThirdPersonCameraGizmo(viewProj, scene,
                                   static_cast<float>(targetWidth) / static_cast<float>(std::max(targetHeight, 1)));
    }

    // 3. Subtle depth-tested selection silhouette outline (skipped in wireframe since selection is highlighted in orange lines).
    // The active object is lighter, the others darker, as in Blender.
    if (!playMode && !isolatedAny && !wireframe && !selectedObjs.empty()) {
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(GL_NOTEQUAL, 1, 0xFF);
        glStencilMask(0x00);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_FALSE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        const glm::vec2 vpSize(static_cast<float>(targetWidth), static_cast<float>(targetHeight));
        for (const SceneObject* selectedObj : selectedObjs) {
            if (selectedObj->shape == ShapeType::Curve || selectedObj->shape == ShapeType::Empty ||
                selectedObj->shape == ShapeType::Fluid || selectedObj->shape == ShapeType::Trigger ||
                selectedObj->shape == ShapeType::GodRay) {
                continue;
            }
            const glm::vec4 outline = selectedObj->id == selectedObjectId ? glm::vec4(1.0f, 0.64f, 0.20f, 0.62f)
                                                                          : glm::vec4(0.92f, 0.42f, 0.08f, 0.55f);
            if (!selectedObj->instanceFrames.empty()) {
                if (const InstanceFrame* iframe = selectedObj->FindInstanceFrame(selectedObj->evaluatedFrame)) {
                    instancedOutlineShader_.Bind();
                    instancedOutlineShader_.SetVec2("uViewportSize", vpSize);
                    instancedOutlineShader_.SetFloat("uOutlinePixels", 1.85f);
                    instancedOutlineShader_.SetVec4("uColor", outline);
                    DrawInstancedMesh(instancedOutlineShader_, viewProj, scene, *selectedObj, *iframe, 1.0f, nullptr, 0.0f);
                    instancedOutlineShader_.SetFloat("uOutlinePixels", 0.0f);
                }
            } else {
                outlineShader_.Bind();
                outlineShader_.SetVec2("uViewportSize", vpSize);
                outlineShader_.SetFloat("uOutlinePixels", 1.85f);
                outlineShader_.SetVec4("uColor", outline);
                DrawSceneObjectGeometry(outlineShader_, viewProj, *selectedObj, 0.0f, 0);
                outlineShader_.SetFloat("uOutlinePixels", 0.0f);
            }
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

    rainNow_ = scene.rain;
    if (scene.terrainWorld) {
        scene.terrainWorld->Update(camera.Position(), elapsedSeconds, playMode, camera.Target() - camera.Position());
        const TerrainAtmosphere& air = scene.terrainWorld->Atmosphere();
        if (!rainNow_.enabled && (air.rain > 0.02f || air.snowfall > 0.02f)) {
            rainNow_ = Ps2RainSettings{};
            rainNow_.enabled = true;
            rainNow_.fogInfluence = 0.0f;
            if (air.rain >= air.snowfall) {
                rainNow_.intensity = std::clamp(air.rain, 0.05f, 1.0f);
                rainNow_.wetnessGloss = 0.55f * air.wet;
            } else { // Snow falls slowly and leaves no splashes
                rainNow_.intensity = std::clamp(air.snowfall, 0.05f, 1.0f);
                rainNow_.fallSpeed = 4.0f;
                rainNow_.windXY = glm::vec2(1.0f, 0.5f);
                rainNow_.streakLengthMeters = 0.15f;
                rainNow_.splashIntensity = 0.0f;
                rainNow_.wetnessGloss = 0.0f;
                rainNow_.alpha = 0.95f;
                rainNow_.color = glm::vec3(1.0f);
            }
        }
    }
    RenderRainOcclusionMap(camera.Position(), scene);
    shadowReady_ = false;

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, fullFramebufferWidth, fullFramebufferHeight);
    glClearColor(0.08f, 0.09f, 0.11f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    if (mode == RenderMode::NOGE) {
        RenderNoge(camera, viewport, scene, materials, textures, selectedObjectId, elapsedSeconds, guide, playMode);
        return;
    }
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
    // On open terrain a quick turn would show the previous image as ghost trees instead of a blur
    float trail = 1.0f;
    if (scene.terrainWorld && hasPrevOgreViewProj_) {
        const glm::vec3 eye = camera.Position();
        const glm::vec4 ahead = prevOgreViewProj_ * glm::vec4(eye + glm::normalize(camera.Target() - eye) * 500.0f, 1.0f);
        trail = ahead.w > 1e-3f ? 1.0f - glm::smoothstep(0.008f, 0.035f, glm::length(glm::vec2(ahead) / ahead.w) * 0.5f) : 0.0f;
    }

    RenderOgreShadowMap(camera, scene, materials);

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

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);

    // Pass 1 at GS resolution: defocus, motion blur, RCA chroma and bloom
    glBindFramebuffer(GL_FRAMEBUFFER, ogreCompositeFbo_);
    glViewport(0, 0, gsW, gsH);
    ogreCompositeShader_.Bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, ogreColorTex_);
    ogreCompositeShader_.SetInt("uGsTexture", 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, ogreBloomTex_);
    ogreCompositeShader_.SetInt("uBloomTexture", 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, ogreHistoryTex_);
    ogreCompositeShader_.SetInt("uHistoryTexture", 2);
    ogreCompositeShader_.SetVec2("uGsResolution", glm::vec2(static_cast<float>(gsW), static_cast<float>(gsH)));
    ogreCompositeShader_.SetFloat("uBloomIntensity", effBloom);
    ogreCompositeShader_.SetFloat("uBlurIntensity", std::max(ogreBlurIntensity, og.defocusBlur));
    ogreCompositeShader_.SetFloat("uMotionBlur", og.motionBlurAmount * trail);
    ogreCompositeShader_.SetVec2("uMotionVec", motionVec);
    ogreCompositeShader_.SetInt("uHasHistory", (hasPrevOgreViewProj_ && ogreHistoryTex_ != 0) ? 1 : 0);
    ogreCompositeShader_.SetFloat("uRcaChroma", og.rcaCompositeChroma);
    glBindVertexArray(gridVao_);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);

    // Pass 2 at window resolution: CRT curvature, scanlines, mask, grain
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(viewport.x, viewport.y, viewport.width, viewport.height);
    ogreCrtShader_.Bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, ogreCompositeTex_);
    ogreCrtShader_.SetInt("uCompositeTexture", 0);
    ogreCrtShader_.SetVec2("uGsResolution", glm::vec2(static_cast<float>(gsW), static_cast<float>(gsH)));
    ogreCrtShader_.SetFloat("uTime", elapsedSeconds);
    ogreCrtShader_.SetFloat("uInterlaceScanlines", og.interlaceScanlines);
    ogreCrtShader_.SetFloat("uCrtCurvature", og.crtCurvature);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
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
    glDepthMask(nogeActive_ ? GL_FALSE : GL_TRUE); // NOGE: the grid must not hide the sky or count as ground for its air and fog
    gridShader_.Bind();
    gridShader_.SetMat4("uInvViewProj", glm::inverse(viewProj));
    gridShader_.SetMat4("uViewProj", viewProj);
    gridShader_.SetVec3("uCameraPos", cameraPos);
    // Side orthographic views (Frontal / Derecha / ...): the grid lies on the vertical plane through the
    // origin and is drawn behind every object, like Blender. Every other view keeps the floor grid.
    int gridAxis = 2;
    int backgroundGrid = 0;
    const bool orthoView = std::abs(viewProj[0][3]) < 1e-6f && std::abs(viewProj[1][3]) < 1e-6f &&
                           std::abs(viewProj[2][3]) < 1e-6f;
    if (orthoView) {
        const glm::mat4 inv = glm::inverse(viewProj);
        const glm::vec4 a = inv * glm::vec4(0.0f, 0.0f, -1.0f, 1.0f);
        const glm::vec4 b = inv * glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
        glm::vec3 dir = glm::vec3(b) / b.w - glm::vec3(a) / a.w;
        if (glm::length(dir) > 1e-5f) {
            dir = glm::normalize(dir);
            if (std::abs(dir.z) < 0.05f) {
                gridAxis = (std::abs(dir.x) > std::abs(dir.y)) ? 0 : 1;
                backgroundGrid = 1;
            }
        }
    }
    gridShader_.SetInt("uGridAxis", gridAxis);
    gridShader_.SetInt("uBackgroundGrid", backgroundGrid);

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
