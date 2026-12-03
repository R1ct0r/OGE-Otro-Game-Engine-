#pragma once

#include <cstdint>
#include <glm/glm.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace oge {

enum class OgreNodeType : uint8_t {
    Output = 0,
    Base = 1,
    Metal = 2,
    Glass = 3,
    Water = 4,
    Emissive = 5,
    Fur = 6,
    Volume = 7,
    Environment = 8,
    LightBaker = 9,
    TextureImage = 10
};

enum class GsAlphaMode : uint8_t {
    Opaque = 0,
    AlphaTest = 1,  // PS2 GS TEST_1 ATST cutout
    AlphaBlend = 2  // PS2 GS ALPHA_1 blending
};

struct OgreNode {
    uint32_t id = 0;
    OgreNodeType type = OgreNodeType::Base;
    std::string title;
    glm::vec2 canvasPos{0.0f, 0.0f};

    // Base parameters (PS2 EE+GS opaque/alpha conventional material)
    glm::vec3 baseColor{0.74f, 0.76f, 0.80f};
    float alpha = 1.0f;
    GsAlphaMode gsAlphaMode = GsAlphaMode::Opaque;
    float alphaCutoff = 0.45f;
    float roughness = 0.55f;
    float gsSpecular = 0.25f;
    float normalStrength = 1.0f;
    float clearCoat = 0.0f;     // Gran Turismo 4 dual-lobe clear coat
    float rimBoost = 0.22f;     // God of War II / Tekken 5 silhouette rim
    float wrapDiffuse = 0.18f;  // Tekken 5 / MGS3 soft skin/cloth wrap
    float detailGrit = 0.25f;   // Black / MGS3 procedural micro-detail weight

    // Metal parameters (PS2 env-mapped metallic)
    float metallic = 0.90f;
    float envReflection = 0.85f;
    float anisotropy = 0.25f;

    // Glass parameters (PS2 GS additive/alpha Fresnel glass)
    float glassOpacity = 0.22f;
    float glassFresnel = 0.85f;
    float glassIor = 1.45f;

    // Water parameters (PS2 dual-scrolling wave water)
    glm::vec3 waterDeepColor{0.05f, 0.22f, 0.36f};
    glm::vec3 waterShallowColor{0.18f, 0.58f, 0.66f};
    float waveSpeed = 1.2f;
    float waveScale = 2.4f;
    float waveAmplitude = 0.35f;

    // Emissive parameters (PS2 GS overbright self-lit)
    glm::vec3 emissiveColor{0.35f, 0.82f, 1.0f};
    float emissiveIntensity = 1.8f;
    float emissivePulseHz = 0.0f;

    // Fur parameters (Shadow of the Colossus PS2 multi-shell fur)
    glm::vec3 furRootColor{0.16f, 0.14f, 0.11f};
    glm::vec3 furTipColor{0.48f, 0.45f, 0.38f};
    float furLengthMeters = 0.14f;
    float furDensity = 28.0f;
    int furShellCount = 10;
    float furGravityDroop = 0.35f;

    // Volume parameters (PS2 volumetric fog/haze)
    glm::vec3 volumeColor{0.58f, 0.72f, 0.88f};
    float volumeDensity = 0.85f;
    float volumeSoftness = 1.4f;
    float volumeTurbulence = 0.45f;

    // Environment parameters (HDRI / Simil-HDRI)
    uint32_t envTextureId = 0;
    std::string envImageName;
    bool envIsSimilHdri = false;
    float envExposure = 1.0f;
    float envSimilBoost = 3.5f;
    float envRotationDeg = 0.0f;

    // TextureImage parameters
    uint32_t textureId = 0;
    std::string textureName;
    bool isVideo = false;

    // LightBaker parameters
    bool bakedReady = false;
    int bakedVertexCount = 0;
    int bakedLightCount = 0;
    bool autoBakeDirty = true;
};

struct OgreNodeLink {
    uint32_t id = 0;
    uint32_t fromNodeId = 0;
    int fromSocket = 0;
    uint32_t toNodeId = 0;
    int toSocket = 0;
};

struct OgreMaterialGraph {
    uint32_t id = 1;
    std::string name = "Material OGRE";
    uint32_t nextNodeId = 1;
    uint32_t nextLinkId = 1;
    uint32_t selectedNodeId = 0;
    glm::vec2 panOffset{0.0f, 0.0f};
    float zoom = 1.0f;

    std::vector<OgreNode> nodes;
    std::vector<OgreNodeLink> links;

    OgreNode* FindNode(uint32_t nodeId);
    const OgreNode* FindNode(uint32_t nodeId) const;
    bool HasNodeOfType(OgreNodeType type) const;
    uint32_t AddNode(OgreNodeType type, const glm::vec2& canvasPos);
    void AddOrReplaceLink(uint32_t fromNodeId, int fromSocket, uint32_t toNodeId, int toSocket);
    void RemoveLinksToInput(uint32_t toNodeId, int toSocket);
    void RemoveNode(uint32_t nodeId);
};

struct EvaluatedOgreSurface {
    OgreNodeType surfaceType = OgreNodeType::Base;
    bool hasCustomSurface = false;

    // Resolved surface properties
    glm::vec3 color{0.74f, 0.76f, 0.80f};
    glm::vec3 secondaryColor{0.18f, 0.58f, 0.66f};
    float alpha = 1.0f;
    GsAlphaMode alphaMode = GsAlphaMode::Opaque;
    float alphaCutoff = 0.45f;
    float roughness = 0.55f;
    float metallic = 0.0f;
    float gsSpecular = 0.25f;
    float normalStrength = 1.0f;
    float clearCoat = 0.0f;
    float rimBoost = 0.22f;
    float wrapDiffuse = 0.18f;
    float detailGrit = 0.25f;

    // Specialized parameters
    float paramA = 0.0f; // Glass IOR / Water speed / Emissive intensity / Fur length / Volume density
    float paramB = 0.0f; // Glass Fresnel / Water scale / Emissive pulse / Fur density / Volume softness
    float paramC = 0.0f; // Metal anisotropy / Water amplitude / Fur droop / Volume turbulence
    int furShellCount = 10;

    // Texture IDs (TextureManager IDs)
    uint32_t colorTexId = 0;
    uint32_t alphaTexId = 0;
    uint32_t roughnessTexId = 0;
    uint32_t normalTexId = 0;
    bool hasVideo = false;

    // Light baking
    bool useLightBaker = false;
    uint32_t lightBakerNodeId = 0;
};

struct EvaluatedOgreEnvironment {
    bool active = false;
    uint32_t envTextureId = 0;
    float exposure = 1.0f;
    float rotationDeg = 0.0f;
};

class OgreMaterialLibrary {
public:
    OgreMaterialLibrary();

    OgreMaterialGraph& GetOrCreateGraph(uint32_t materialId);
    const OgreMaterialGraph* FindGraph(uint32_t materialId) const;
    const std::unordered_map<uint32_t, OgreMaterialGraph>& Graphs() const { return graphs_; }
    void SetGraph(uint32_t materialId, OgreMaterialGraph graph) { graphs_[materialId] = std::move(graph); }
    bool RemoveGraph(uint32_t materialId);

    OgreMaterialGraph& GetEnvironmentGraph() { return environmentGraph_; }
    const OgreMaterialGraph& GetEnvironmentGraph() const { return environmentGraph_; }
    void SetEnvironmentGraph(OgreMaterialGraph graph) { environmentGraph_ = std::move(graph); }

    EvaluatedOgreSurface EvaluateSurface(uint32_t materialId) const;
    EvaluatedOgreEnvironment EvaluateEnvironment() const;
    bool HasAnyVideoMaterial(uint32_t primaryMaterialId, const std::vector<uint32_t>& extraSlots) const;

    void Clear();

private:
    std::unordered_map<uint32_t, OgreMaterialGraph> graphs_;
    OgreMaterialGraph environmentGraph_;
};

} // namespace oge
