#pragma once

// Cars and pedestrians around the player. Only alive while playing.
// Cars keep their distance (Intelligent Driver Model), stop at red lights, and only enter a crossing when their way
// through it is free and there is room on the other side, so crossings never get blocked.

#include "procgen/asset_kit.hpp"
#include "procgen/city_plan.hpp"
#include "procgen/terrain_noise.hpp"
#include <array>
#include <glm/glm.hpp>
#include <vector>

namespace oge {

/// Something cars must not run over.
struct CityObstacle {
    glm::vec3 pos{0.0f};
    float radius = 0.4f;
    bool player = false;
};

struct CityCar {
    uint32_t id = 0;
    CityVehicle type = CityVehicle::Sedan;
    uint32_t seed = 1;
    // Street being driven: from crossing (i, j) towards dir
    int i = 0, j = 0, dir = 0, lane = 0;
    int nextDir = 0, nextLane = 0;      // Street taken at the next crossing
    bool turning = false;               // Inside the crossing at the end of that street
    bool granted = false;               // Allowed to enter it
    float s = 0.0f;                     // Metres of the centre along the street or the turn
    float length = 1.0f;                // Of the street or the turn
    float speed = 0.0f, accel = 0.0f, waited = 0.0f, age = 0.0f, blocked = 0.0f, horn = 0.0f;
    std::array<glm::vec2, 4> curve{};   // Way through the crossing
    glm::vec3 pos{0.0f};
    glm::vec2 heading{1.0f, 0.0f};
    float pitch = 0.0f, steer = 0.0f, rolled = 0.0f;
    bool braking = false;
    int blinker = 0;                    // 1 left, -1 right
};

struct CityPerson {
    uint32_t id = 0, seed = 1;
    int i = 0, j = 0, corner = 0, turn = 1; // Walks around block (i, j) towards that corner
    std::array<glm::vec2, 4> way{};         // Points left to visit
    int wayCount = 0, wayAt = 0;
    int crossAxis = -1;                     // Street being crossed (-1: none)
    bool onRoad = false, waiting = false;
    glm::ivec2 node{0};
    glm::vec3 pos{0.0f};
    glm::vec2 heading{1.0f, 0.0f}, push{0.0f};
    float speed = 1.3f, moving = 0.0f, phase = 0.0f, age = 0.0f;
};

class CityTraffic {
public:
    CityTraffic(const CityPlan& plan, const AssetKit& kit) : plan_(plan), kit_(kit), rng_(plan.Seed() ^ 0x5EEDu) {}

    void Update(float dt, float signalTime, const CitySettings& live, const glm::vec3& eye, const glm::vec2& look, const std::vector<CityObstacle>& obstacles);
    void Clear() {
        cars_.clear();
        people_.clear();
        warm_ = false;
    }
    const std::vector<CityCar>& Cars() const { return cars_; }
    const std::vector<CityPerson>& People() const { return people_; }

private:
    struct Street {
        glm::vec2 a{0.0f}, d{1.0f, 0.0f};
        float length = 1.0f, lane[2] = {1.8f, 5.4f};
        int lanes = 1;
    };
    Street StreetOf(int i, int j, int dir) const;
    glm::vec2 LanePoint(const Street& st, int lane, float s) const;
    void ChooseTurn(CityCar& c);
    void PlaceCar(CityCar& c, float dt);
    bool MayEnter(const CityCar& c, float signalTime, const CitySettings& live, float gapToLine) const;
    void DriveCar(CityCar& c, float dt, float signalTime, const CitySettings& live, const std::vector<CityObstacle>& obstacles);
    void SpawnCar(const glm::vec3& eye, const glm::vec2& look, bool anywhere);
    void SpawnPerson(const glm::vec3& eye, const glm::vec2& look, bool anywhere);
    glm::vec2 Corner(const CityBlock& b, int k) const;
    void NextCorner(CityPerson& p);
    void Walk(CityPerson& p, float dt, float signalTime, const CitySettings& live, const std::vector<CityObstacle>& obstacles);

    const CityVehicleModel& ModelOf(const CityCar& c) const { return kit_.Vehicle(c.type, c.seed); }
    float HalfLength(const CityCar& c) const { return ModelOf(c).half.x; }

    const CityPlan& plan_;
    const AssetKit& kit_;
    procgen::Rng rng_;
    std::vector<CityCar> cars_;
    std::vector<CityPerson> people_;
    uint32_t nextId_ = 1;
    bool warm_ = false;
    float spawnWait_ = 0.0f;
};

} // namespace oge
