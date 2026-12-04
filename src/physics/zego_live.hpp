#pragma once

// ZEGO Vivo: real-time cloth <-> character interaction for play mode and exported games.
//
// ZOZO (zego_cloth) gives the high-quality motion offline. In game that motion is the "prediction":
//   * A baked cloth plays its ZOZO motion for free while nobody is near it (asleep).
//   * When a character, NPC, dynamic body or moving object is heading towards it (predicted from its
//     velocity) the cloth wakes up a moment BEFORE the contact and a light position-based solver
//     computes only the deviation from the bake: the body pushes the cloth, then it returns to the bake.
//   * Cloths without a bake are pre-settled at play start (they start already hanging / draped) and
//     then simulate freely (gravity, wind, contacts) while awake.
// Budget: sleeping cloths cost nothing, at most N cloths are awake, far cloths never wake, cloths are
// stepped in parallel, and the body of skinned characters is approximated by capsules that follow
// the animated skin (arms and legs push cloth too).

#include "scene/scene.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace oge {

struct ZegoLiveStats {
    int liveCloths = 0;       // Cloths with in-game interaction
    int awakeCloths = 0;      // Simulated this frame
    int particles = 0;        // All live cloth particles
    int awakeParticles = 0;
    int interactors = 0;      // Characters / bodies that can wake cloth
    float lastStepMs = 0.0f;  // CPU time of the last Step()
    float avgStepMs = 0.0f;   // Smoothed
    float buildMs = 0.0f;     // Last (re)build incl. pre-settling
};

constexpr int kZegoLiveQualityCount = 3;
const char* ZegoLiveQualityLabel(int quality);

// Capsules that follow groups of skinned vertices (one per deforming bone with enough vertices).
struct ZegoBodyCapsule {
    std::vector<uint32_t> lowSamples;   // Vertex indices averaged into endpoint A
    std::vector<uint32_t> highSamples;  // Vertex indices averaged into endpoint B
    float extendA = 0.0f;               // Segment extension beyond A, as a fraction of |B - A|
    float extendB = 0.0f;
    float radius = 0.05f;
};
struct ZegoBodyProxy {
    std::vector<ZegoBodyCapsule> capsules;
};
// restPositions/dominantBone are per skinned vertex (bind pose, object space).
ZegoBodyProxy BuildZegoBodyProxy(const std::vector<glm::vec3>& restPositions, const std::vector<int>& dominantBone);

class ZegoLiveWorld {
public:
    ZegoLiveWorld();
    ~ZegoLiveWorld();
    ZegoLiveWorld(const ZegoLiveWorld&) = delete;
    ZegoLiveWorld& operator=(const ZegoLiveWorld&) = delete;

    // Forget everything (call when play starts / ends or the scene is replaced). Rebuilds lazily.
    void Clear();
    // One game frame: wakes/sleeps cloths, simulates the awake ones and writes their render mesh.
    // Call after the timeline was evaluated and characters / physics were stepped.
    void Step(Scene& scene, float dt, const glm::vec3& cameraPos);

    const ZegoLiveStats& Stats() const { return stats_; }
    bool IsAwake(uint32_t objectId) const;
    bool HasCloth(uint32_t objectId) const;
    // Largest distance between a baked cloth and its bake (0 when asleep / unbaked). For tests.
    float MaxDeviationFromBake(uint32_t objectId) const;
    // Baked: deviation from the bake (m); unbaked: fastest particle (m/s). For tests / diagnostics.
    float LastMotion(uint32_t objectId) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    ZegoLiveStats stats_;
};

} // namespace oge
