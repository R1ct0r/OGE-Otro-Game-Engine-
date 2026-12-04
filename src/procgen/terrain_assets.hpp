#pragma once

// Procedural low-poly models and painted textures for the biomes (GameCube era look: few triangles, hand-painted
// muted textures, leaf cards and shading stored in the vertices).

#include <array>
#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

namespace oge {

enum class TerrainAsset : uint8_t {
    Oak = 0, Birch, Pine, Willow, Acacia, DeadTree, Cactus,       // Trees (drawn far away, solid trunk)
    Boulder, RockSmall, RockTall, Log, Ruin, Signpost,             // Solid
    Bush, Fern, Flower, Reed, Mushroom, DryBush, Lily, Grass,      // Walk-through
    Count
};
inline constexpr int kTerrainAssetCount = static_cast<int>(TerrainAsset::Count);
inline constexpr int kTerrainAssetVariants = 2;

/// How a surface reacts to the season.
enum class TerrainSurface : uint8_t { Fixed = 0, Deciduous = 1, Evergreen = 2, GroundTinted = 3, OwnCard = 4, OwnLeaf = 5, OwnGrass = 6 };

struct TerrainAssetVertex {
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    glm::vec2 uv{0.0f};
    float shade = 1.0f;   // Painted occlusion
    float sway = 0.0f;    // Wind
    float surface = 0.0f; // TerrainSurface
    float glow = 0.0f;
    glm::vec4 own{1.0f, 1.0f, 1.0f, -1.0f}; // Colour, and layer of the user's textures (-1: atlas)
};

struct TerrainAssetMesh {
    std::vector<TerrainAssetVertex> near_;  // Triangle list
    std::vector<TerrainAssetVertex> far_;   // Cheaper version (empty: same mesh)
    float radius = 1.0f, height = 1.0f;     // Bounds at scale 1
    float trunkRadius = 0.0f;               // > 0: solid cylinder
    float trunkHeight = 0.0f;
    std::vector<glm::vec3> hull;            // Non-empty: solid convex shape
};

struct TerrainAssetLibrary {
    std::array<std::vector<TerrainAssetMesh>, static_cast<size_t>(kTerrainAssetCount)> meshes; // The first ones are the built-in variants
    std::array<std::vector<int>, static_cast<size_t>(kTerrainAssetCount)> land, city;          // Variants that each generator uses
    const TerrainAssetMesh& Get(TerrainAsset a, int variant) const { return meshes[static_cast<size_t>(a)][static_cast<size_t>(variant)]; }
    /// Built-in style.
    static const TerrainAssetLibrary& Instance();
};

struct TerrainBridge;
/// Wooden bridge in world space.
void BuildTerrainBridge(const TerrainBridge& bridge, std::vector<TerrainAssetVertex>& out);

inline constexpr int kTerrainAtlasSize = 512;  // 4 x 4 painted tiles of 128 pixels
inline constexpr int kTerrainGroundSize = 128;
/// Point of a tile of the atlas (0..1 inside the tile), and back.
glm::vec2 TerrainAtlasUv(int tile, const glm::vec2& uv);
int TerrainAtlasTile(const glm::vec2& atlasUv, glm::vec2& outUv);
/// RGBA atlas used by every model (alpha = cutout).
std::vector<uint8_t> PaintTerrainAtlas();
/// RGB, seamless. Layer = TerrainLayer.
std::vector<uint8_t> PaintTerrainGround(int layer);

} // namespace oge
