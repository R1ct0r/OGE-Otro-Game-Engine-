#pragma once

#include "material/ogre_material.hpp"
#include "material/texture_manager.hpp"
#include "render/shader.hpp"
#include "scene/camera.hpp"
#include "scene/scene.hpp"
#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
#include <unordered_map>
#include <vector>

namespace oge {

/// NOGRE (shown as "NOGRE", the plain editor view), OGRE (PS2) and NOGE (modern). The switch goes through them in this order.
enum class RenderMode : uint8_t {
    Normal = 0,
    OGRE = 1,
    NOGE = 2
};

inline RenderMode NextRenderMode(RenderMode m) {
    return m == RenderMode::Normal ? RenderMode::OGRE : m == RenderMode::OGRE ? RenderMode::NOGE : RenderMode::Normal;
}
inline const char* RenderModeName(RenderMode m) {
    return m == RenderMode::OGRE ? "OGRE" : m == RenderMode::NOGE ? "NOGE" : "NOGRE";
}

struct ViewportRect {
    int x = 0;
    int y = 0;
    int width = 1280;
    int height = 720;
};

struct TransformGuideOverlay {
    bool active = false;
    glm::vec3 origin{0.0f};
    int axisIndex = -1; // -1 = none, 0 = X, 1 = Y, 2 = Z

    // Grass Paint Isolation Mode ("Pintar Zonas de Pasto")
    uint32_t isolatedGrassPaintObjId = 0;
    bool brushRingActive = false;
    glm::vec3 brushWorldPos{0.0f};
    float brushRadiusMeters = 1.5f;

    // Blender-style Wireframe Viewport Shading (H toggle)
    bool wireframeMode = false;

    // Material Assigner Mode (Q toggle): isolates object, shows subtle face wireframe & selected faces
    uint32_t materialAssignObjId = 0;
    int materialAssignHoverFace = -1;
    std::vector<uint8_t> materialAssignSelectedFaces;

    // Selected together with the active object (Shift + click, box, A)
    std::vector<uint32_t> alsoSelected;
};

struct FrustumPlanes {
    glm::vec4 planes[6]{}; // Ax + By + Cz + D >= 0 is inside
};

/// Renders the 3D viewport in Normal mode or OGRE (PS2 Emotion Engine + GS + RCA CRT + Materials + Lights).
class Renderer {
public:
    Renderer() = default;
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    bool Initialize();
    void Shutdown();

    void UploadSceneAssets(const Scene& scene);

    void UploadBakedLighting(uint32_t objectId, const std::vector<glm::vec3>& bakedColors);
    void ClearBakedLighting();
    bool HasBakedLighting(uint32_t objectId) const;

    void RenderScene(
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
        bool playMode = false
    );

    static FrustumPlanes ExtractFrustumPlanes(const glm::mat4& viewProj);
    static bool IsSphereInFrustum(const FrustumPlanes& frustum, const glm::vec3& worldCenter, float radiusWithMargin);
    static void ComputeObjectWorldBounds(const Scene& scene, const SceneObject& obj, glm::vec3& outCenter, float& outRadius);

    int LastFrameCulledCount() const { return lastCulledCount_; }
    /// NOGE: resolution of the last 3D image (1 = window size) and GPU time of a recent frame (0: unknown).
    float LastNogeScale() const { return lastNogeScale_; }
    float LastNogeGpuMs() const { return lastNogeGpuMs_; }
    int LastFrameDrawnCount() const { return lastDrawnCount_; }

private:
    struct MeshBuffer {
        GLuint vao = 0;
        GLuint vbo = 0;
        GLuint uvVbo = 0;          // Optional per-vertex UVs (attribute 7)
        GLsizei vertexCount = 0;
    };

    struct BakedBuffer {
        GLuint vbo = 0;
        GLsizei vertexCount = 0;
    };

    struct MultiSlotRange {
        uint8_t slotIdx = 0;
        size_t indexOffsetBytes = 0;
        GLsizei indexCount = 0;
    };

    struct MultiSlotMeshBuffer {
        GLuint vao = 0;
        GLuint vbo = 0;
        GLuint ebo = 0;
        GLuint uvVbo = 0;
        uint64_t builtRevision = 0;
        uint32_t builtMeshAssetId = 0;
        ShapeType builtShape = ShapeType::Box;
        glm::vec3 builtHalfExtents{0.5f};
        std::vector<MultiSlotRange> ranges;
    };

    void ClearDynamicAssets();
    const MultiSlotMeshBuffer* EnsureMultiSlotMesh(const Scene& scene, const SceneObject& obj);
    void DrawMaterialAssignerOverlay(
        const glm::mat4& viewProj,
        const Scene& scene,
        const SceneObject& obj,
        const TransformGuideOverlay& guide
    );
    void EnsureOgreFramebuffer(int targetWidth, int targetHeight);
    void DestroyOgreFramebuffer();
    void RenderRainOcclusionMap(const glm::vec3& camPos, const Scene& scene);
    /// Renders the OGRE real-time shadow depth map for the first Sun/Spot light with Cast Shadows.
    void RenderOgreShadowMap(const Camera& camera, const Scene& scene, const OgreMaterialLibrary& materials);
    void EnsureShadowMap(int resolution);
    void DestroyShadowMap();
    /// Uploads shadow-map uniforms/texture (unit 5) to an OGRE shader (disables shadows when not ready).
    void BindShadowUniforms(const Shader& shader, const Scene& scene) const;

    void CreateUnitMeshes();
    void CreateGridGeometry();
    void CreateAxisGeometry();
    void CreateCursorGeometry();
    void CreateLightGizmoGeometry();

    void RenderWorldContents(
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
    );

    void UploadLightsToShader(const Shader& shader, const Scene& scene);

    // NOGE (renderer_noge.cpp)
    void RenderNoge(const Camera& camera, const ViewportRect& viewport, const Scene& scene, const OgreMaterialLibrary& materials, const TextureManager& textures,
                    uint32_t selectedObjectId, float elapsedSeconds, const TransformGuideOverlay& guide, bool playMode);
    void DestroyNoge();
    /// The OGRE settings in use: the scene's, or while NOGE draws, the same without the limits of the PS2.
    const OgreRenderSettings& OgOf(const Scene& scene) const { return nogeActive_ ? nogeOg_ : scene.ogreSettings; }

    // Procedural terrain (renderer_terrain.cpp)
    void DrawExtras(const glm::mat4& viewProj, const glm::vec3& camPos, const Scene& scene, const OgreRenderSettings& og, bool ogreMode, bool glow, float time);
    bool EnsureTerrainRenderer(const Scene& scene);
    void BindTerrainShader(const Shader& sh, const Scene& scene, const glm::mat4& viewProj, const glm::vec3& camPos, bool ogreMode, float time);
    void DrawTerrainSky(const glm::mat4& viewProj, const glm::vec3& camPos, const Scene& scene, bool ogreMode, float time);
    void DrawTerrain(const glm::mat4& viewProj, const glm::vec3& camPos, const Scene& scene, bool ogreMode, float time);
    void DrawTerrainGround(const glm::mat4& viewProj, const Scene& scene, const glm::vec3& lodCenter, float maxDistance);
    void DrawTerrainProps(const glm::mat4& viewProj, const Scene& scene, const glm::vec3& eye, float maxDistance, bool withPlants);
    void DrawTerrainDepth(const glm::mat4& viewProj, const glm::vec3& center, const Scene& scene, float radius, bool withTrees);
    bool EnsureCityRenderer(const Scene& scene);
    void DrawCity(const glm::mat4& viewProj, const glm::vec3& camPos, const Scene& scene, bool ogreMode, float time);
    void DrawCityDepth(const glm::mat4& viewProj, const glm::vec3& center, const Scene& scene, float radius, bool withCars);
    void DrawCityGlow(const glm::mat4& viewProj, const glm::vec3& camPos, const Scene& scene, bool ground);
    void DrawCityCells(const Shader& sh, const glm::mat4& viewProj, const Scene& scene, const glm::vec3& eye, float maxDistance, bool depthOnly);
    void DrawCityLife(const glm::mat4& viewProj, const Scene& scene, const glm::vec3& eye, float maxDistance, bool depthOnly);
    void DrawTerrainWater(const glm::mat4& viewProj, const glm::vec3& camPos, const Scene& scene, bool ogreMode, float time, bool editor);

    void DrawSceneObjectGeometry(
        const Shader& shader,
        const glm::mat4& viewProj,
        const SceneObject& obj,
        float outlinePaddingMeters,
        GLuint bakedVbo
    );
    void DrawBogeChunks(
        const Shader& shader,
        const glm::mat4& viewProj,
        const SceneObject& obj,
        const glm::vec3& exteriorColor,
        const FrustumPlanes* cullingFrustum,
        float cullingMarginMeters
    );

    void DrawInstancedMesh(
        const Shader& shader,
        const glm::mat4& viewProj,
        const Scene& scene,
        const SceneObject& obj,
        const InstanceFrame& frame,
        float outlineScaleFactor,
        const FrustumPlanes* cullingFrustum,
        float cullingMarginMeters
    );

    void DrawCurveObject(const glm::mat4& viewProj, const SceneObject& obj, bool selected);
    void DrawLightGizmo(const glm::mat4& viewProj, const SceneObject& obj, bool selected);
    void DrawTriggerVolume(const glm::mat4& viewProj, const SceneObject& obj, bool selected);
    void DrawAudioGizmo(const glm::mat4& viewProj, const SceneObject& obj, bool selected);
    void DrawGodRayGizmo(const glm::mat4& viewProj, const SceneObject& obj, bool selected);
    void DrawGodRayVolume(
        const glm::mat4& viewProj,
        const glm::vec3& camPos,
        bool ogreMode,
        const Scene& scene,
        const SceneObject& obj,
        float elapsedSeconds,
        bool hasSceneDepth,
        const glm::vec4& viewportRect
    );
    /// Copies the depth of the render target currently bound (viewport area) into godRayDepthTex_.
    bool CaptureSceneDepthForGodRays();
    void DestroyGodRayDepth();
    void DrawSkyDome(const glm::mat4& viewProj, const glm::vec3& camPos, const EvaluatedOgreEnvironment& env, const TextureManager& textures);
    void DrawTransformGuide(const glm::mat4& viewProj, const TransformGuideOverlay& guide);
    void DrawThirdPersonCameraGizmo(const glm::mat4& viewProj, const Scene& scene, float aspectRatio);
    void DrawPaintBrushRing(const glm::mat4& viewProj, const TransformGuideOverlay& guide);
    void DrawPs2Rain(const glm::mat4& viewProj, const glm::vec3& camPos, const Scene& scene, float elapsedSeconds);
    void DrawGrassForObject(
        const glm::mat4& viewProj,
        const glm::vec3& camPos,
        bool ogreMode,
        const Scene& scene,
        const SceneObject& obj,
        float elapsedSeconds,
        const FrustumPlanes* cullingFrustum
    );
    void DrawFegoFluidObject(
        const glm::mat4& viewProj,
        const glm::vec3& camPos,
        bool ogreMode,
        const Scene& scene,
        const SceneObject& obj,
        bool selected,
        bool playMode
    );
    void DrawGrid(const glm::mat4& viewProj, const glm::vec3& cameraPos);
    void DrawZAxis(const glm::mat4& viewProj);
    void DrawCursor3D(const glm::mat4& viewProj, int width, int height);

    Shader litShader_;
    Shader instancedLitShader_;
    Shader ogreLitShader_;
    Shader ogreInstancedLitShader_;
    Shader ogreFurShader_;
    Shader ogreGodRayShader_;
    Shader ogreSkyShader_;
    Shader ogreBloomShader_;
    Shader ogreCrtShader_;
    Shader ogreCompositeShader_;
    Shader outlineShader_;
    Shader instancedOutlineShader_;
    Shader gridShader_;
    Shader lineShader_;
    Shader cursorShader_;
    Shader grassShader_;
    Shader rainDepthShader_;
    Shader rainInstancedDepthShader_;
    Shader rainShader_;

    MeshBuffer unitBox_;
    MeshBuffer unitSphere_;
    MeshBuffer unitCylinder_;
    MeshBuffer unitBarrel_;
    MeshBuffer unitHemisphere_;

    GLuint instanceVbo_ = 0;
    GLuint grassVao_ = 0;
    GLuint grassVbo_ = 0;
    GLuint grassInstVbo_ = 0;
    GLuint rainVao_ = 0;
    GLuint rainVbo_ = 0;
    GLuint brushVao_ = 0;
    GLuint brushVbo_ = 0;
    MeshBuffer deformedFluidMesh_;
    std::unordered_map<uint32_t, MeshBuffer> dynamicMeshes_;
    std::unordered_map<uint32_t, MeshBuffer> dynamicCurves_;
    std::unordered_map<uint32_t, MeshBuffer> characterRestMeshes_;
    std::unordered_map<uint32_t, BakedBuffer> bakedBuffers_;
    std::unordered_map<uint32_t, MultiSlotMeshBuffer> multiSlotMeshes_;
    GLuint assignOverlayVao_ = 0;
    GLuint assignOverlayVbo_ = 0;

    GLuint gridVao_ = 0;
    GLuint gridVbo_ = 0;

    GLuint axisVao_ = 0;
    GLuint axisVbo_ = 0;

    GLuint guideVao_ = 0;
    GLuint guideVbo_ = 0;

    GLuint lightGizmoVao_ = 0;
    GLuint lightGizmoVbo_ = 0;
    GLsizei lightGizmoVertexCount_ = 0;

    GLuint wireBoxVao_ = 0;
    GLuint wireBoxVbo_ = 0;
    MeshBuffer deformedSoftMesh_;
    MeshBuffer deformedCharMesh_;
    MeshBuffer bogeChunkMesh_;

    GLuint cursorRingVao_ = 0;
    GLuint cursorRingVbo_ = 0;
    GLsizei cursorRingVertexCount_ = 0;

    GLuint cursorCrossVao_ = 0;
    GLuint cursorCrossVbo_ = 0;
    GLsizei cursorCrossVertexCount_ = 0;

    GLuint ogreFbo_ = 0;
    GLuint ogreColorTex_ = 0;
    GLuint ogreDepthStencilRbo_ = 0;
    GLuint ogreBloomFbo_ = 0;
    GLuint ogreBloomTex_ = 0;
    GLuint ogreHistoryTex_ = 0;
    GLuint godRayDepthFbo_ = 0;     // Copy of the scene depth so GodRays stop at geometry
    GLuint godRayDepthTex_ = 0;
    int godRayDepthW_ = 0;
    int godRayDepthH_ = 0;
    bool godRayDepthBlitFailed_[2] = {false, false};  // [window framebuffer, offscreen FBO]
    GLuint ogreCompositeFbo_ = 0;   // GS-resolution post-process result (pass 1)
    GLuint ogreCompositeTex_ = 0;
    glm::mat4 prevOgreViewProj_{1.0f};
    bool hasPrevOgreViewProj_ = false;
    int ogreFbWidth_ = 0;
    int ogreFbHeight_ = 0;

    GLuint rainDepthFbo_ = 0;
    GLuint rainDepthTex_ = 0;
    glm::mat4 rainViewProj_{1.0f};
    glm::mat4 invRainViewProj_{1.0f};
    bool rainOcclusionReady_ = false;

    GLuint shadowFbo_ = 0;
    GLuint shadowTex_ = 0;
    int shadowRes_ = 0;
    glm::mat4 shadowViewProj_{1.0f};
    glm::vec4 shadowLightVec_{0.0f, 0.0f, 1.0f, 0.0f};
    float shadowBias_ = 0.0005f;
    int shadowLightIndex_ = -1;
    bool shadowReady_ = false;

    std::shared_ptr<struct TerrainRenderData> terrain_;
    std::shared_ptr<struct CityRenderData> city_;
    std::shared_ptr<struct ExtrasRenderData> extras_;
    std::shared_ptr<struct NogeRenderData> noge_;
    bool nogeActive_ = false;      // NOGE is drawing the scene
    OgreRenderSettings nogeOg_;
    float lastNogeScale_ = 1.0f;
    float lastNogeGpuMs_ = 0.0f;
    Ps2RainSettings rainNow_; // Rain of the scene, or the one the terrain weather brings

    int lastCulledCount_ = 0;
    int lastDrawnCount_ = 0;
    std::vector<glm::mat4> visibleInstancesScratch_;
};

} // namespace oge
