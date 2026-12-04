#pragma once

// Plays cinematics in test mode and in exported games: the opening one and the ones fired by cinematic boxes.

#include "cinematics/cinematic_eval.hpp"
#include <unordered_map>
#include <unordered_set>

namespace oge {

class AudioEngine;
class PhysicsWorld;
class PlayCharacterSession;

/// Pose of the in-game third-person camera for a character standing at `charPos` (same rules as the game).
/// False when the scene has no third-person camera.
bool GameplayCameraPose(const Scene& scene, const PhysicsWorld& physics, uint32_t characterId, const glm::vec3& charPos,
                        float camYaw, float camPitch, CinematicCameraKey& out);

/// Sounds of a cinematic: each one starts when its frame is reached.
class CinematicSoundTrack {
public:
    /// Silences the sounds of a cinematic until it starts them.
    static void Wait(const Cinematic& cin, Scene& scene);
    void Restart() { started_.clear(); }
    void Step(const Cinematic& cin, Scene& scene, AudioEngine* audio, float frame);
    /// The cinematic ended: "in game" sounds carry on, the others fade out.
    static void End(const Cinematic& cin, Scene& scene);

private:
    std::unordered_set<uint32_t> started_;
};

class CinematicPlayer {
public:
    /// Call when the game starts (after physics and triggers are ready).
    void BeginSession(Scene& scene, const Camera& camera);
    void Clear();

    /// Returns true while a cinematic is in control (the player's input must be ignored that frame).
    bool Step(Scene& scene, PhysicsWorld& physics, Camera& camera, PlayCharacterSession& session, float dt,
              AudioEngine* audio = nullptr);
    /// Call after the gameplay camera is updated: eases from the cinematic's last shot to it.
    void BlendToGameplay(Camera& camera, float dt);

    bool Active() const { return active_ != 0; }
    int32_t ActiveNumber() const { return active_; }
    float CurrentFrame() const { return frame_; }
    bool Start(Scene& scene, int32_t number);

private:
    void Finish(Scene& scene, PhysicsWorld& physics, Camera& camera, PlayCharacterSession& session);

    int32_t active_ = 0;
    float frame_ = 1.0f;
    bool firstFrame_ = false;
    float startPitch_ = 0.25f;
    CinematicCameraKey lastShot_;
    CinematicCameraKey viewBefore_;
    float handoff_ = 1.0f; // 0..1, 1 = done
    CinematicSoundTrack sounds_;
    std::unordered_map<uint32_t, ObjectTriggerAnimRuntime> animsBefore_; // Given back when the cinematic ends
    std::unordered_set<uint32_t> inside_;  // Boxes the player is standing in
    std::unordered_set<uint32_t> played_;  // "Only once" boxes already used
};

} // namespace oge
