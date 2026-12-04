#pragma once

#include "audio/audio_engine.hpp"
#include "character/als_animator.hpp"
#include "material/light_baker.hpp"
#include "physics/boge_world.hpp"
#include "physics/fego_fluid.hpp"
#include "physics/physics_world.hpp"
#include "physics/zego_live.hpp"
#include "render/renderer.hpp"
#include "scene/camera.hpp"
#include "scene/scene.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct GLFWwindow;

namespace oge {

/// Applies the embedded OGE application icon resource (Win32 ID 1) to a GLFW window's taskbar & titlebar.
void ApplyAppWindowIcon(GLFWwindow* window);

/// Returns true if any object in the scene has timeline animation, drivers, instances, or mesh frames.
bool SceneHasAnimatedPlayback(const Scene& scene);

/// Pauses any animation assigned to an Interact trigger target object so it only starts upon interaction.
void PrepareInteractTriggerAnimations(Scene& scene);

/// Advances per-object Interact trigger animations (PlayOnce / PlayAndReverse with 1s exit delay).
void StepInteractTriggerAnimations(Scene& scene, float dt);

/// Keeps triggers with `lockedToObject == true` glued to their target objects.
void SyncLockedTriggersToObjects(Scene& scene);

/// Returns true if `worldPos` lies inside (or near) a Trigger volume, using exact proxy triangles when `matchTargetShape` is set.
bool IsPointNearTriggerVolume(const Scene& scene, const glm::vec3& worldPos, const SceneObject& trigObj, float padXY, float padZ);

/// Builds a map of video texture ID -> active playback state for locked Interact video triggers.
std::unordered_map<uint32_t, bool> BuildTriggerVideoActiveMap(
    const Scene& scene,
    const OgreMaterialLibrary& materials
);

/// Samples pre-baked animated lighting at `frame` and uploads vertex colors to the GPU renderer.
void SyncBakedLightsForScene(
    const std::unordered_map<uint32_t, std::vector<BakedFrameData>>& bakedLights,
    float frame,
    Renderer& renderer
);

/// Advances timeline animation, baked lights, JoltPhysics, FEGO fluids, and BOGE destructibles for one frame.
void StepPlaySimulation(
    Scene& scene,
    PhysicsWorld& physics,
    const std::unordered_map<uint32_t, std::vector<BakedFrameData>>& bakedLights,
    Renderer& renderer,
    float dt,
    AudioEngine* audio = nullptr,
    const Camera* listenerCamera = nullptr,
    FegoFluidWorld* fegoFluids = nullptr,
    BogeBlastWorld* bogeBlast = nullptr,
    ZegoLiveWorld* zegoLive = nullptr
);

/// Moves the orbit camera smoothly via keyboard inputs during Play Mode or standalone games.
void ApplyPlayCameraInput(
    Camera& camera,
    bool forward,
    bool backward,
    bool left,
    bool right,
    bool up,
    bool down,
    bool speedBoost,
    float dt
);

/// Behavior slice types scheduled automatically for Companion NPCs (60% follow / 40% folder clips).
enum class NpcSliceKind : uint8_t {
    FollowPlayer = 0,
    ClipForward = 1,
    ClipOrganicReverse = 2
};

struct NpcScheduleSlice {
    NpcSliceKind kind = NpcSliceKind::FollowPlayer;
    uint32_t clipId = 0;
    std::string clipName;
    float fraction01 = 0.0f;
};

/// Builds a 100%-normalized behavioral plan: 60% predictive follow + 40% dynamic extra clips
/// (splitting any `(and reverse)` clip evenly into organic reverse + forward recovery phases).
std::vector<NpcScheduleSlice> BuildNpcBehaviorSchedule(
    const CharacterAsset& npcChar,
    std::string* outSummary = nullptr
);

/// Manages active Play Mode / Exported Game character controllers, ALS animations,
/// Companion NPC AI (60/40 follow & Mixamo clip scheduler), procedural IK, F-interact triggers,
/// and Spring-Arm Third-Person Camera.
class PlayCharacterSession {
public:
    void Reset(Scene& scene);

    static CharacterInputState PollInput(
        GLFWwindow* window,
        bool& inOutPrevLmb,
        bool& inOutPrevRmb,
        bool& inOutPrevSpace,
        bool& inOutPrevInteract
    );

    void Step(
        Scene& scene,
        PhysicsWorld& physics,
        Camera& camera,
        AudioEngine* audio,
        const CharacterInputState& input,
        float mouseDeltaX,
        float mouseDeltaY,
        float dt,
        BogeBlastWorld* bogeBlast = nullptr
    );

    /// Gives the character back to the player after a cinematic, from its last pose.
    void ResumeFromPose(uint32_t characterId, float yaw, const std::vector<AlsAnimator::BoneLocalPose>& pose) {
        facingYawByObj_[characterId] = yaw;
        animators_[characterId].StartFromPose(pose);
    }

    const std::string& LastDebugState() const { return lastDebugState_; }

    enum class NpcBehaviorMode : uint8_t {
        Follow = 0,
        AmbientContinuous = 1,
        ExpressiveOneShot = 2,
        PostureEnterReverse = 3,
        PostureHold = 4,
        PostureExitForward = 5,
        SearchingPlayer = 6
    };

    struct NpcAiRuntime {
        NpcBehaviorMode mode = NpcBehaviorMode::Follow;
        uint32_t activeClipId = 0;
        std::string activeClipName;
        float modeElapsedSec = 0.0f;
        float modeDurationSec = 7.0f;
        float flankSwitchTimerSec = 0.0f;
        bool leadAheadMode = false;
        float flankSideSign = 1.0f;
        bool runningPace = false;
        bool initialized = false;
        bool exitFollowUrgent = false;

        // Organic weighted probabilities accumulator (tracks 60% follow / 40% folder clips naturally)
        uint32_t rngState = 0x9E3779B9u;
        double totalElapsedSec = 0.0;
        double followAccumSec = 0.0;
        double extraAccumSec = 0.0;
        std::unordered_map<uint32_t, double> clipUsageSec;

        glm::vec2 smoothedVelXY{0.0f};
        glm::vec2 prevPlayerPosXY{0.0f};
        glm::vec2 smoothedPlayerVelXY{0.0f};
        bool hasPlayerPrevPos = false;
        float idleGazeYawOffset = 0.0f;

        // Terrain safety & active >10m breadcrumb search tracking
        glm::vec3 lastSafeGroundPos{0.0f};
        bool hasSafeGroundPos = false;
        float airborneNoGroundSec = 0.0f;
        std::vector<glm::vec3> playerBreadcrumbs;
        float searchScanTimerSec = 0.0f;
        // Ledge jumping (follow the player onto boxes / platforms)
        float jumpAirSec = 0.0f;       // > 0 while the NPC is in its jump arc (keeps forward momentum)
        float jumpCooldownSec = 0.0f;
        glm::vec2 jumpDirXY{0.0f};
        float jumpSpeedXY = 0.0f;
        // Cached behavior plan summary (rebuilt only when the NPC clip list changes)
        size_t planSummaryKey = 0;
        bool hasPlanSummary = false;
    };

private:
    std::unordered_map<uint32_t, AlsAnimator> animators_;
    std::unordered_map<uint32_t, float> facingYawByObj_;
    std::unordered_map<uint32_t, uint32_t> lastActionClipIdByObj_;
    std::unordered_map<uint32_t, NpcAiRuntime> npcStates_;
    std::string lastDebugState_;
};

} // namespace oge
