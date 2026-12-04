#pragma once

// Deterministic infinite world: any point can be evaluated on its own from the seed and the parameters, so every
// part of the world is the same no matter when or from where it is generated.

#include "procgen/terrain_settings.hpp"
#include <array>
#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace oge {

class CityPlan;

/// Ground textures blended per vertex.
enum TerrainLayer : int {
    kLayerGrass = 0, kLayerForest, kLayerDirt, kLayerRock, kLayerSand, kLayerSnow, kLayerPath, kLayerMud, kTerrainLayerCount
};

struct TerrainSample {
    float height = 0.0f;
    float waterLevel = -1e9f;         // Surface height of the nearest water
    float shore = 1e9f;               // Metres to the shore (< 0 inside the water)
    bool swimmable = false;           // That water is large enough for swimming
    glm::vec2 flow{0.0f};             // Current (m/s)
    float path = 0.0f;                // 1 on a path
    float pathDist = 1e9f;            // Metres to the edge of the nearest path
    float temperature = 0.0f, humidity = 0.0f;
    float cityDrop = 0.0f;            // The city has its own ground: this one hides below it
    std::array<float, kTerrainBiomeCount> biome{};
    int MainBiome() const;
    bool UnderWater() const { return shore < 0.0f && waterLevel > height; }
};

struct TerrainBridge {
    glm::vec3 a{0.0f}, b{0.0f};
    float width = 2.6f;
};

struct TerrainPathNode {
    glm::vec2 pos{0.0f};
    bool valid = false;
};

struct TerrainPathRoute {
    std::vector<glm::vec3> points;    // Centre line, z = height of the path
    std::vector<uint8_t> overWater;   // Per point: the segment that starts here is a bridge
    std::vector<TerrainBridge> bridges;
    glm::vec2 lo{0.0f}, hi{0.0f};
};

class TerrainGenerator {
public:
    explicit TerrainGenerator(const TerrainSettings& settings, std::shared_ptr<const CityPlan> city = nullptr);

    /// Rivers, lakes, hills and paths near an area, collected once and reused for all its points.
    struct Context;
    std::shared_ptr<const Context> Gather(const glm::vec2& lo, const glm::vec2& hi, bool withPaths = true) const;

    TerrainSample Sample(const glm::vec2& p, const Context& ctx) const;
    TerrainSample Sample(const glm::vec2& p) const;

    const TerrainSettings& Settings() const { return s_; }
    float SeaLevel() const { return sea_; }
    uint32_t Seed() const { return seed_; }

    // Path network (triangular lattice of meeting points)
    TerrainPathNode PathNode(int ix, int iy) const;
    /// Direction 0..2 = right, up-right, up-left neighbour. Null when there is no path.
    std::shared_ptr<const TerrainPathRoute> PathEdge(int ix, int iy, int dir) const;
    static glm::ivec2 PathNeighbour(int ix, int iy, int dir);
    /// Meeting points whose surroundings touch the area.
    void PathNodesIn(const glm::vec2& lo, const glm::vec2& hi, std::vector<glm::ivec2>& out) const;

private:
    struct RiverEdge;
    /// Computed once even when several threads ask for it at the same time.
    template <typename T>
    struct Slot {
        std::once_flag once;
        T value{};
    };
    template <typename T>
    using SlotMap = std::unordered_map<uint64_t, std::shared_ptr<Slot<T>>>;
    template <typename T, typename F>
    const T& Once(SlotMap<T>& map, uint64_t key, F&& make) const;

    float Macro(const glm::vec2& p) const;
    float MountainMask(const glm::vec2& p) const;
    void Climate(const glm::vec2& p, float macro, float mountain, TerrainSample& out) const;
    float BaseHeight(const glm::vec2& p, const Context& ctx, TerrainSample& out) const;
    void ApplyWater(const glm::vec2& p, const Context& ctx, TerrainSample& out) const;
    void ApplyPaths(const glm::vec2& p, const Context& ctx, TerrainSample& out) const;

    glm::vec2 SitePos(int ix, int iy) const;
    float SiteLevel(int ix, int iy) const;
    int SiteDown(int ix, int iy) const;
    int SiteFlow(int ix, int iy, int depth) const;
    std::shared_ptr<const RiverEdge> Edge(int ix, int iy) const;
    std::shared_ptr<const RiverEdge> BuildEdge(int ix, int iy) const;
    float PathCost(int ax, int ay, int bx, int by) const;
    bool PathKept(int ix, int iy, int dir) const;
    std::shared_ptr<const TerrainPathRoute> BuildRoute(const glm::vec2& a, const glm::vec2& b, uint32_t seed) const;

    TerrainSettings s_;
    std::shared_ptr<const CityPlan> city_;
    uint32_t seed_ = 1;
    float macro0_ = 0.0f;
    float sea_ = -1e6f;
    float siteSpacing_ = 420.0f;
    float nodeSpacing_ = 230.0f;

    mutable std::mutex mutex_;
    mutable SlotMap<std::shared_ptr<const RiverEdge>> edges_;
    mutable SlotMap<float> siteLevels_;
    mutable SlotMap<float> pathCosts_;
    mutable SlotMap<TerrainPathNode> pathNodes_;
    mutable SlotMap<std::shared_ptr<const TerrainPathRoute>> routes_;
};

} // namespace oge
