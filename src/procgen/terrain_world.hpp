#pragma once

// Live side of the procedural terrain: builds ground tiles, water, vegetation and swim boxes on worker threads around
// the camera, and answers height / water questions for physics, fluids, cloth and cinematics.

#include "procgen/terrain_assets.hpp"
#include "procgen/terrain_generator.hpp"
#include <array>
#include <condition_variable>
#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace oge {

struct Scene;
class CityWorld;
struct AssetKit;

inline constexpr int kTerrainQuads = 64;            // Quads per tile side, at every level of detail
inline constexpr float kTerrainChunk = 64.0f;       // Side of the finest tile (1 m quads): also the physics chunk
inline constexpr int kTerrainMaxLevel = 4;          // 1024 m tiles with 16 m quads
inline constexpr float kTerrainSplit = 1.5f;        // A tile splits when closer than this many times its size
inline constexpr float kTerrainGrassCell = 16.0f;

struct TerrainVertex {
    glm::vec3 pos{0.0f};
    float coarseZ = 0.0f;                           // Height in the next coarser level (smooth transitions)
    std::array<int8_t, 4> normal{};
    std::array<uint8_t, 8> layers{};
    std::array<uint8_t, 4> tint{};
};

struct TerrainWaterVertex {
    glm::vec3 pos{0.0f};
    float depth = 0.0f;
    glm::vec2 flow{0.0f};
    float foam = 0.0f;
};

/// Automatic "Box de Nado" (hi.z is the water surface).
struct TerrainSwimBox {
    glm::vec3 lo{0.0f}, hi{0.0f};
};

struct TerrainTile {
    uint32_t id = 0;
    int level = 0, ix = 0, iy = 0;
    float size = kTerrainChunk;
    glm::vec2 origin{0.0f};
    float minZ = 0.0f, maxZ = 0.0f;
    std::vector<TerrainVertex> vertices;            // (N+1)^2 grid followed by the skirt
    std::vector<TerrainWaterVertex> water;
    std::vector<uint32_t> waterIndices;
    // Finest level only
    std::vector<float> waterLevel;                  // Per grid vertex, -1e9 without water
    std::vector<uint8_t> swim;
    std::vector<glm::vec2> flow;
    std::vector<TerrainSwimBox> swimBoxes;
    float Height(int x, int y) const { return vertices[static_cast<size_t>(y * (kTerrainQuads + 1) + x)].pos.z; }
};

struct TerrainInstance {
    glm::vec3 pos{0.0f};
    float scale = 1.0f;
    float yaw = 0.0f;
    glm::vec3 tint{1.0f};
};

struct TerrainPropGroup {
    TerrainAsset asset = TerrainAsset::Oak;
    int variant = 0;
    std::vector<TerrainInstance> items;
};

struct TerrainCell {
    uint32_t id = 0;
    int ix = 0, iy = 0;
    float size = kTerrainChunk;
    float minZ = 0.0f, maxZ = 0.0f;
    std::vector<TerrainPropGroup> groups;
    std::vector<TerrainBridge> bridges;
    std::vector<TerrainAssetVertex> bridgeMesh;     // World space
};

struct TerrainWaterInfo {
    float surfaceZ = 0.0f;
    glm::vec2 flow{0.0f};
    bool swimmable = false;
};

/// Look of the current season and weather (already blended).
struct TerrainAtmosphere {
    glm::vec3 skyTop{0.3f, 0.5f, 0.8f}, skyHorizon{0.8f, 0.8f, 0.7f};
    glm::vec3 lightTint{1.0f};
    glm::vec3 groundTint{1.0f};
    glm::vec3 leafTint{1.0f};                       // Deciduous trees
    float leafTurn = 0.0f;                          // Autumn colours
    float leafLoss = 0.0f;                          // Bare branches
    float snow = 0.0f, wet = 0.0f, cloud = 0.3f;
    float rain = 0.0f, snowfall = 0.0f;
    float veil = 0.0f;                              // Fog that also hides the sky
    float hazeStart = 200.0f, hazeEnd = 1300.0f;
    float wind = 0.5f;
    float night = 0.0f;                             // Only with a city: it has its own clock
    glm::vec3 dayTint{1.0f};                        // Part of lightTint due to the hour
};

class TerrainWorld {
public:
    explicit TerrainWorld(const TerrainSettings& settings, std::shared_ptr<CityWorld> city = nullptr, std::shared_ptr<const AssetKit> kit = nullptr);
    ~TerrainWorld();
    TerrainWorld(const TerrainWorld&) = delete;
    TerrainWorld& operator=(const TerrainWorld&) = delete;

    const TerrainSettings& Settings() const { return settings_; }
    const TerrainGenerator& Generator() const { return *generator_; }
    /// Models and textures in use.
    const AssetKit& Kit() const { return *kit_; }
    /// Null without a city.
    const std::shared_ptr<CityWorld>& City() const { return city_; }
    /// Season, weather, view distances... (nothing that changes the ground).
    void ApplyLook(const TerrainSettings& settings);

    /// Once per frame: chooses what is visible and asks for what is missing. timeSeconds drives season and weather.
    void Update(const glm::vec3& eye, float timeSeconds, bool playing, const glm::vec3& look = glm::vec3(1.0f, 0.0f, 0.0f));
    const std::vector<std::shared_ptr<const TerrainTile>>& Tiles() const { return tiles_; }
    const std::vector<std::shared_ptr<const TerrainCell>>& Cells() const { return cells_; }
    const std::vector<std::shared_ptr<const TerrainCell>>& GrassCells() const { return grass_; }
    const TerrainAtmosphere& Atmosphere() const { return atmosphere_; }
    bool Busy() const;

    /// Finest tile and its objects. With wait = false returns null while it is still being built.
    std::shared_ptr<const TerrainTile> Chunk(int ix, int iy, bool wait);
    std::shared_ptr<const TerrainCell> ChunkObjects(int ix, int iy, bool wait);

    bool Contains(const glm::vec2& p, bool playing) const;
    float HeightAt(const glm::vec2& p) const;
    glm::vec3 NormalAt(const glm::vec2& p) const;
    bool WaterAt(const glm::vec2& p, TerrainWaterInfo& out) const;
    /// First hit of a ray with the ground.
    bool Raycast(const glm::vec3& origin, const glm::vec3& dir, float maxDistance, float& outDistance) const;
    /// Ground triangles inside an area (3 points each), for systems that need geometry.
    void CollectTriangles(const glm::vec2& lo, const glm::vec2& hi, std::vector<glm::vec3>& out, float step = 1.0f) const;

    bool showSwimBoxes = true;

private:
    enum Kind : int { kTile = 0, kObjects = 1, kGrass = 2 };
    struct Job {
        uint64_t key = 0;
        int kind = 0, level = 0, ix = 0, iy = 0;
        float priority = 0.0f;
    };
    template <typename T>
    struct Entry {
        std::shared_ptr<const T> data;
        uint32_t lastUsed = 0;
    };

    static uint64_t KeyOf(int kind, int level, int ix, int iy);
    void Worker();
    void Run(const Job& job);
    std::shared_ptr<TerrainTile> BuildTile(int level, int ix, int iy) const;
    std::shared_ptr<TerrainCell> BuildObjects(int ix, int iy) const;
    std::shared_ptr<TerrainCell> BuildGrass(int ix, int iy) const;
    void BuildSwimBoxes(TerrainTile& t) const;
    std::shared_ptr<const TerrainTile> FindTile(int level, int ix, int iy) const;
    void Request(int kind, int level, int ix, int iy, float priority);
    int Inside(const glm::vec2& lo, float size) const; // 0 outside, 1 partly, 2 inside the world
    bool Ready(int level, int ix, int iy);
    void Select(int level, int ix, int iy, const glm::vec3& eye);
    void UpdateAtmosphere(float timeSeconds, bool playing);

    TerrainSettings settings_, applied_;
    std::shared_ptr<const AssetKit> kit_;
    std::shared_ptr<CityWorld> city_;
    std::unique_ptr<TerrainGenerator> generator_;
    bool unbounded_ = false;
    uint32_t frame_ = 0;
    float lastTime_ = -1.0f, lastDt_ = 0.0f, playClock_ = 0.0f;
    int weatherSlot_ = -1; // Period the automatic weather was chosen for
    float season_ = 1.0f;
    std::array<float, kTerrainWeatherCount> weather_{};
    TerrainAtmosphere atmosphere_;

    std::vector<std::shared_ptr<const TerrainTile>> tiles_;
    std::vector<std::shared_ptr<const TerrainCell>> cells_, grass_;

    mutable std::mutex mutex_;
    std::condition_variable wake_, done_;
    std::unordered_map<uint64_t, Entry<TerrainTile>> tileMap_;
    std::unordered_set<uint64_t> split_, wasSplit_; // Tiles drawn as their four parts, now and in the previous frame
    std::unordered_map<uint64_t, Entry<TerrainCell>> cellMap_;
    std::vector<Job> queue_, wanted_;
    std::unordered_set<uint64_t> running_;
    std::vector<std::thread> threads_;
    bool stop_ = false;
};

/// Creates, replaces or removes the live terrain so it matches scene.terrain. Cheap when nothing changed.
void SyncTerrain(Scene& scene);

/// Ground colour and texture weights of a point (shared by tiles and vegetation).
void TerrainSurfaceAt(const TerrainSample& s, const glm::vec2& p, float slope, uint32_t seed, float outLayers[kTerrainLayerCount], glm::vec3& outTint);

} // namespace oge
