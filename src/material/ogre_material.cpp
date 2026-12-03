#include "material/ogre_material.hpp"

#include <algorithm>

namespace oge {

namespace {

const char* NodeTitleForType(OgreNodeType type) {
    switch (type) {
    case OgreNodeType::Output: return "Salida OGRE";
    case OgreNodeType::Base: return "Base";
    case OgreNodeType::Metal: return "Metal";
    case OgreNodeType::Glass: return "Vidrio";
    case OgreNodeType::Water: return "Agua";
    case OgreNodeType::Emissive: return "Emisivos";
    case OgreNodeType::Fur: return "Pelaje";
    case OgreNodeType::Volume: return "Volumen";
    case OgreNodeType::Environment: return "Entorno";
    case OgreNodeType::LightBaker: return "Horneador de Luces";
    case OgreNodeType::TextureImage: return "Textura";
    }
    return "Nodo";
}

} // namespace

OgreNode* OgreMaterialGraph::FindNode(uint32_t nodeId) {
    for (auto& n : nodes) {
        if (n.id == nodeId) return &n;
    }
    return nullptr;
}

const OgreNode* OgreMaterialGraph::FindNode(uint32_t nodeId) const {
    for (const auto& n : nodes) {
        if (n.id == nodeId) return &n;
    }
    return nullptr;
}

bool OgreMaterialGraph::HasNodeOfType(OgreNodeType type) const {
    for (const auto& n : nodes) {
        if (n.type == type) return true;
    }
    return false;
}

uint32_t OgreMaterialGraph::AddNode(OgreNodeType type, const glm::vec2& canvasPos) {
    OgreNode node;
    node.id = nextNodeId++;
    node.type = type;
    node.title = NodeTitleForType(type);
    node.canvasPos = canvasPos;
    nodes.push_back(node);
    return node.id;
}

void OgreMaterialGraph::RemoveLinksToInput(uint32_t toNodeId, int toSocket) {
    links.erase(
        std::remove_if(links.begin(), links.end(), [&](const OgreNodeLink& l) {
            return l.toNodeId == toNodeId && l.toSocket == toSocket;
        }),
        links.end()
    );
}

void OgreMaterialGraph::AddOrReplaceLink(uint32_t fromNodeId, int fromSocket, uint32_t toNodeId, int toSocket) {
    if (fromNodeId == toNodeId) return;
    RemoveLinksToInput(toNodeId, toSocket);
    OgreNodeLink link;
    link.id = nextLinkId++;
    link.fromNodeId = fromNodeId;
    link.fromSocket = fromSocket;
    link.toNodeId = toNodeId;
    link.toSocket = toSocket;
    links.push_back(link);
}

void OgreMaterialGraph::RemoveNode(uint32_t nodeId) {
    const OgreNode* n = FindNode(nodeId);
    if (!n || n->type == OgreNodeType::Output) return;

    links.erase(
        std::remove_if(links.begin(), links.end(), [&](const OgreNodeLink& l) {
            return l.fromNodeId == nodeId || l.toNodeId == nodeId;
        }),
        links.end()
    );
    nodes.erase(
        std::remove_if(nodes.begin(), nodes.end(), [&](const OgreNode& item) {
            return item.id == nodeId;
        }),
        nodes.end()
    );
    if (selectedNodeId == nodeId) {
        selectedNodeId = 0;
    }
}

OgreMaterialLibrary::OgreMaterialLibrary() {
    Clear();
}

void OgreMaterialLibrary::Clear() {
    graphs_.clear();
    GetOrCreateGraph(1);

    environmentGraph_ = OgreMaterialGraph{};
    environmentGraph_.id = 0;
    environmentGraph_.name = "Entorno 3D";
    environmentGraph_.AddNode(OgreNodeType::Output, glm::vec2(260.0f, 140.0f));
}

OgreMaterialGraph& OgreMaterialLibrary::GetOrCreateGraph(uint32_t materialId) {
    auto it = graphs_.find(materialId);
    if (it != graphs_.end()) {
        return it->second;
    }

    OgreMaterialGraph graph;
    graph.id = materialId;
    graph.name = "Material #" + std::to_string(materialId);
    graph.AddNode(OgreNodeType::Output, glm::vec2(260.0f, 140.0f));
    auto [inserted, ok] = graphs_.emplace(materialId, std::move(graph));
    return inserted->second;
}

const OgreMaterialGraph* OgreMaterialLibrary::FindGraph(uint32_t materialId) const {
    auto it = graphs_.find(materialId);
    return (it != graphs_.end()) ? &it->second : nullptr;
}

bool OgreMaterialLibrary::RemoveGraph(uint32_t materialId) {
    if (graphs_.size() <= 1) return false;
    return graphs_.erase(materialId) > 0;
}

EvaluatedOgreSurface OgreMaterialLibrary::EvaluateSurface(uint32_t materialId) const {
    EvaluatedOgreSurface out;
    const OgreMaterialGraph* graph = FindGraph(materialId);
    if (!graph) return out;

    // Find Output node
    const OgreNode* outputNode = nullptr;
    for (const auto& n : graph->nodes) {
        if (n.type == OgreNodeType::Output) {
            outputNode = &n;
            break;
        }
    }
    if (!outputNode) return out;

    // Find node connected to Output socket 0 (Superficie)
    const OgreNode* surfaceNode = nullptr;
    for (const auto& l : graph->links) {
        if (l.toNodeId == outputNode->id && l.toSocket == 0) {
            surfaceNode = graph->FindNode(l.fromNodeId);
            break;
        }
    }
    if (!surfaceNode) return out;

    out.hasCustomSurface = true;
    out.surfaceType = surfaceNode->type;

    switch (surfaceNode->type) {
    case OgreNodeType::Base:
        out.color = surfaceNode->baseColor;
        out.alpha = surfaceNode->alpha;
        out.alphaMode = surfaceNode->gsAlphaMode;
        out.alphaCutoff = surfaceNode->alphaCutoff;
        out.roughness = surfaceNode->roughness;
        out.gsSpecular = surfaceNode->gsSpecular;
        out.normalStrength = surfaceNode->normalStrength;
        out.clearCoat = surfaceNode->clearCoat;
        out.rimBoost = surfaceNode->rimBoost;
        out.wrapDiffuse = surfaceNode->wrapDiffuse;
        out.detailGrit = surfaceNode->detailGrit;

        // Inspect connected TextureImage / LightBaker inputs on Base node
        for (const auto& l : graph->links) {
            if (l.toNodeId != surfaceNode->id) continue;
            const OgreNode* src = graph->FindNode(l.fromNodeId);
            if (!src) continue;
            if (src->type == OgreNodeType::TextureImage && src->textureId != 0) {
                if (l.toSocket == 0) {
                    out.colorTexId = src->textureId;
                    if (src->isVideo) out.hasVideo = true;
                }
                else if (l.toSocket == 1) out.alphaTexId = src->textureId;
                else if (l.toSocket == 2) out.roughnessTexId = src->textureId;
                else if (l.toSocket == 3) out.normalTexId = src->textureId;
            } else if (src->type == OgreNodeType::LightBaker && l.toSocket == 4) {
                out.useLightBaker = true;
                out.lightBakerNodeId = src->id;
            }
        }
        if (out.alphaTexId != 0 && out.alphaMode == GsAlphaMode::Opaque) {
            out.alphaMode = GsAlphaMode::AlphaTest;
        }
        if (out.alpha < 0.99f && out.alphaMode == GsAlphaMode::Opaque) {
            out.alphaMode = GsAlphaMode::AlphaBlend;
        }
        break;

    case OgreNodeType::Metal:
        out.color = surfaceNode->baseColor;
        out.metallic = surfaceNode->metallic;
        out.roughness = surfaceNode->roughness;
        out.gsSpecular = surfaceNode->envReflection;
        out.paramC = surfaceNode->anisotropy;
        out.clearCoat = surfaceNode->clearCoat;
        out.rimBoost = surfaceNode->rimBoost;
        out.detailGrit = surfaceNode->detailGrit;
        out.normalStrength = surfaceNode->normalStrength;
        // Textured metal (GT4 / MGS3 style patterned, brushed or worn metal)
        for (const auto& l : graph->links) {
            if (l.toNodeId != surfaceNode->id) continue;
            const OgreNode* src = graph->FindNode(l.fromNodeId);
            if (!src || src->type != OgreNodeType::TextureImage || src->textureId == 0) continue;
            if (l.toSocket == 0) {
                out.colorTexId = src->textureId;
                if (src->isVideo) out.hasVideo = true;
            } else if (l.toSocket == 2) {
                out.roughnessTexId = src->textureId;
            } else if (l.toSocket == 3) {
                out.normalTexId = src->textureId;
            }
        }
        break;

    case OgreNodeType::Glass:
        out.color = surfaceNode->baseColor;
        out.alpha = surfaceNode->glassOpacity;
        out.alphaMode = GsAlphaMode::AlphaBlend;
        out.paramA = surfaceNode->glassIor;
        out.paramB = surfaceNode->glassFresnel;
        out.gsSpecular = 0.9f;
        break;

    case OgreNodeType::Water:
        out.color = surfaceNode->waterDeepColor;
        out.secondaryColor = surfaceNode->waterShallowColor;
        out.alpha = surfaceNode->alpha;
        out.alphaMode = GsAlphaMode::AlphaBlend;
        out.paramA = surfaceNode->waveSpeed;
        out.paramB = surfaceNode->waveScale;
        out.paramC = surfaceNode->waveAmplitude;
        out.gsSpecular = surfaceNode->gsSpecular;
        break;

    case OgreNodeType::Emissive:
        out.color = surfaceNode->emissiveColor;
        out.paramA = surfaceNode->emissiveIntensity;
        out.paramB = surfaceNode->emissivePulseHz;
        for (const auto& l : graph->links) {
            if (l.toNodeId != surfaceNode->id || l.toSocket != 0) continue;
            const OgreNode* src = graph->FindNode(l.fromNodeId);
            if (src && src->type == OgreNodeType::TextureImage && src->textureId != 0) {
                out.colorTexId = src->textureId;
                if (src->isVideo) out.hasVideo = true;
                break;
            }
        }
        break;

    case OgreNodeType::Fur:
        out.color = surfaceNode->furRootColor;
        out.secondaryColor = surfaceNode->furTipColor;
        out.paramA = surfaceNode->furLengthMeters;
        out.paramB = surfaceNode->furDensity;
        out.paramC = surfaceNode->furGravityDroop;
        out.furShellCount = std::clamp(surfaceNode->furShellCount, 4, 16);
        break;

    case OgreNodeType::Volume:
        out.color = surfaceNode->volumeColor;
        out.alphaMode = GsAlphaMode::AlphaBlend;
        out.paramA = surfaceNode->volumeDensity;
        out.paramB = surfaceNode->volumeSoftness;
        out.paramC = surfaceNode->volumeTurbulence;
        break;

    default:
        out.hasCustomSurface = false;
        break;
    }

    return out;
}

EvaluatedOgreEnvironment OgreMaterialLibrary::EvaluateEnvironment() const {
    EvaluatedOgreEnvironment env;
    const OgreNode* outputNode = nullptr;
    for (const auto& n : environmentGraph_.nodes) {
        if (n.type == OgreNodeType::Output) {
            outputNode = &n;
            break;
        }
    }
    if (!outputNode) return env;

    for (const auto& l : environmentGraph_.links) {
        if (l.toNodeId == outputNode->id && l.toSocket == 0) {
            const OgreNode* src = environmentGraph_.FindNode(l.fromNodeId);
            if (src && src->type == OgreNodeType::Environment && src->envTextureId != 0) {
                env.active = true;
                env.envTextureId = src->envTextureId;
                env.exposure = src->envExposure;
                env.rotationDeg = src->envRotationDeg;
                return env;
            }
        }
    }
    return env;
}

bool OgreMaterialLibrary::HasAnyVideoMaterial(uint32_t primaryMaterialId, const std::vector<uint32_t>& extraSlots) const {
    if (EvaluateSurface(primaryMaterialId).hasVideo) return true;
    for (uint32_t sid : extraSlots) {
        if (sid != 0 && EvaluateSurface(sid).hasVideo) return true;
    }
    return false;
}

} // namespace oge
