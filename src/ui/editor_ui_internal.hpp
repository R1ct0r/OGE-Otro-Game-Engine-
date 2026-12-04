#pragma once

// Helpers shared by the editor_ui*.cpp files (node editor socket layout, colors, sizes).
// Moved verbatim from src/ui/editor_ui.cpp during the Step 3 reorganisation (no behaviour change).

#include "ui/editor_ui.hpp"

#include <imgui.h>
#include <glm/glm.hpp>
#include <vector>

namespace oge::ui_detail {

// Drag & drop payload of the asset library addon (thumbnail -> node canvas).
inline constexpr const char* kAssetDragPayloadType = "OGE_ASSET_LIB";
struct AssetDragPayload {
    int kind = 0;        // 0 = textura, 1 = HDRI
    char id[128] = {};
    char name[128] = {};
};

// Base node that receives an asset library texture: the one connected to the Output, else the
// selected Base, else the first Base of the graph (0 when the graph has none).
inline uint32_t FindPreferredBaseNode(const OgreMaterialGraph& graph) {
    uint32_t outputId = 0;
    for (const auto& n : graph.nodes) {
        if (n.type == OgreNodeType::Output) { outputId = n.id; break; }
    }
    for (const auto& l : graph.links) {
        if (l.toNodeId == outputId && l.toSocket == 0) {
            const OgreNode* src = graph.FindNode(l.fromNodeId);
            if (src && src->type == OgreNodeType::Base) return src->id;
        }
    }
    if (const OgreNode* sel = graph.FindNode(graph.selectedNodeId); sel && sel->type == OgreNodeType::Base) return sel->id;
    for (const auto& n : graph.nodes) {
        if (n.type == OgreNodeType::Base) return n.id;
    }
    return 0;
}

struct SocketLayout {
    int index = 0;
    const char* label = "";
    ImU32 color = IM_COL32(160, 175, 205, 255);
};

inline std::vector<SocketLayout> GetNodeInputs(OgreNodeType type, bool isEnvironmentGraph) {
    switch (type) {
    case OgreNodeType::Output:
        if (isEnvironmentGraph) {
            return {{0, "Entorno", IM_COL32(115, 175, 245, 255)}};
        }
        return {{0, "Superficie", IM_COL32(105, 210, 130, 255)}};
    case OgreNodeType::Base:
        return {
            {0, "Color",        IM_COL32(235, 200, 75, 255)},
            {1, "Alpha",        IM_COL32(190, 195, 205, 255)},
            {2, "Rugosidad",    IM_COL32(160, 165, 175, 255)},
            {3, "Normal",       IM_COL32(135, 135, 240, 255)},
            {4, "Hornear Luz",  IM_COL32(255, 178, 84, 255)},
        };
    case OgreNodeType::Metal:
        return {
            {0, "Color",        IM_COL32(235, 200, 75, 255)},
            {2, "Rugosidad",    IM_COL32(160, 165, 175, 255)},
            {3, "Normal",       IM_COL32(135, 135, 240, 255)},
        };
    case OgreNodeType::Emissive:
        return {{0, "Color / Video", IM_COL32(235, 200, 75, 255)}};
    default:
        return {};
    }
}

inline std::vector<SocketLayout> GetNodeOutputs(OgreNodeType type) {
    switch (type) {
    case OgreNodeType::Output:
        return {};
    case OgreNodeType::Environment:
        return {{0, "Entorno", IM_COL32(115, 175, 245, 255)}};
    case OgreNodeType::LightBaker:
        return {{0, "Luz Horneada", IM_COL32(255, 178, 84, 255)}};
    case OgreNodeType::TextureImage:
        return {
            {0, "Color", IM_COL32(235, 200, 75, 255)},
            {1, "Alpha", IM_COL32(190, 195, 205, 255)},
        };
    default:
        return {{0, "Material", IM_COL32(105, 210, 130, 255)}};
    }
}

inline ImU32 HeaderColorForNode(OgreNodeType type) {
    switch (type) {
    case OgreNodeType::Output:       return IM_COL32(135, 48, 52, 245);
    case OgreNodeType::Base:         return IM_COL32(52, 118, 78, 245);
    case OgreNodeType::Metal:        return IM_COL32(78, 98, 128, 245);
    case OgreNodeType::Glass:        return IM_COL32(62, 132, 148, 245);
    case OgreNodeType::Water:        return IM_COL32(42, 102, 152, 245);
    case OgreNodeType::Emissive:     return IM_COL32(158, 112, 42, 245);
    case OgreNodeType::Fur:          return IM_COL32(112, 84, 58, 245);
    case OgreNodeType::Volume:       return IM_COL32(96, 86, 140, 245);
    case OgreNodeType::Environment:  return IM_COL32(56, 94, 156, 245);
    case OgreNodeType::LightBaker:   return IM_COL32(168, 104, 38, 245);
    case OgreNodeType::TextureImage: return IM_COL32(136, 94, 44, 245);
    }
    return IM_COL32(70, 75, 88, 245);
}

inline glm::vec2 ComputeNodeBodySize(const OgreNode& node) {
    switch (node.type) {
    case OgreNodeType::Output:       return {165.0f, 84.0f};
    case OgreNodeType::Base:         return {235.0f, 368.0f};
    case OgreNodeType::Metal:        return {220.0f, 224.0f};
    case OgreNodeType::Glass:        return {220.0f, 152.0f};
    case OgreNodeType::Water:        return {228.0f, 212.0f};
    case OgreNodeType::Emissive:     return {225.0f, 178.0f};
    case OgreNodeType::Fur:          return {230.0f, 206.0f};
    case OgreNodeType::Volume:       return {220.0f, 152.0f};
    case OgreNodeType::Environment:  return {235.0f, 178.0f};
    case OgreNodeType::LightBaker:   return {215.0f, 112.0f};
    case OgreNodeType::TextureImage: return {205.0f, 102.0f};
    }
    return {190.0f, 110.0f};
}

} // namespace oge::ui_detail
