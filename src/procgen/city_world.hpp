#pragma once

// Live side of the city: builds the blocks around the camera on worker threads and runs traffic and clock.
// Owned by TerrainWorld, which is what physics, fluids, cloth and cinematics talk to.

#include "procgen/city_build.hpp"
#include "procgen/city_traffic.hpp"
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace oge {

inline constexpr float kCityDetailDistance = 210.0f;

class CityWorld {
public:
    explicit CityWorld(const CitySettings& settings, std::shared_ptr<const AssetKit> kit = nullptr);
    ~CityWorld();
    CityWorld(const CityWorld&) = delete;
    CityWorld& operator=(const CityWorld&) = delete;

    const CityPlan& Plan() const { return *plan_; }
    std::shared_ptr<const CityPlan> SharedPlan() const { return plan_; }
    const CitySettings& Settings() const { return live_; }
    const AssetKit& Kit() const { return *kit_; }
    /// Traffic, hour... nothing that changes the buildings.
    void ApplyLive(const CitySettings& settings);

    void Update(const glm::vec3& eye, const glm::vec3& look, float viewDistance, float dt, bool playing);
    /// Cars and people around the camera. Only in the game.
    void UpdateLife(float dt, const std::vector<CityObstacle>& obstacles);
    const glm::vec3& Eye() const { return eye_; }

    const std::vector<std::shared_ptr<const CityCell>>& Cells() const { return cells_; }
    const CityTraffic& Traffic() const { return traffic_; }
    float SignalTime() const { return signalTime_; }
    float Hour() const { return hour_; }
    bool Busy() const;

    /// Complete block. Builds it here if needed.
    std::shared_ptr<const CityCell> Cell(int i, int j);
    /// Solid triangles that touch an area.
    void CollectSolids(const glm::vec2& lo, const glm::vec2& hi, std::vector<glm::vec3>& out);

private:
    struct Job {
        uint64_t key = 0;
        int i = 0, j = 0;
        bool full = false;
        float priority = 0.0f;
    };
    struct Entry {
        std::shared_ptr<const CityCell> data;
        uint32_t lastUsed = 0;
    };
    static uint64_t KeyOf(int i, int j) { return (static_cast<uint64_t>(static_cast<uint32_t>(i)) << 32) | static_cast<uint32_t>(j); }
    void Worker();

    CitySettings live_, applied_;
    std::shared_ptr<const AssetKit> kit_;
    std::shared_ptr<const CityPlan> plan_;
    CityTraffic traffic_;
    float signalTime_ = 0.0f, hour_ = 14.0f;
    glm::vec3 eye_{0.0f};
    glm::vec2 look_{1.0f, 0.0f};
    bool playing_ = false;
    uint32_t frame_ = 0;
    std::vector<std::shared_ptr<const CityCell>> cells_;

    mutable std::mutex mutex_;
    std::condition_variable wake_, done_;
    std::unordered_map<uint64_t, Entry> map_;
    std::vector<Job> queue_, wanted_;
    std::unordered_set<uint64_t> running_;
    std::vector<std::thread> threads_;
    bool stop_ = false;
};

} // namespace oge
