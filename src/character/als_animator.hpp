#pragma once

#include "character/character_data.hpp"
#include <functional>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <vector>

namespace oge {

struct CharacterInputState {
    bool moveForward = false;   // W
    bool moveBackward = false;  // S
    bool moveLeft = false;      // A
    bool moveRight = false;     // D
    bool runHeld = false;       // R
    bool crouchHeld = false;    // Ctrl
    bool jumpPressed = false;   // Space
    bool interactPressed = false; // F
    bool shiftHeld = false;     // Shift
    bool lmbHeld = false;       // Left Mouse
    bool lmbPressed = false;
    bool rmbPressed = false;    // Right Mouse
    bool keyStates[512] = {};   // Custom rebound GLFW keys (for user overrides)
};

struct CharacterPhysicsState {
    glm::vec3 worldPosition{0.0f};
    float facingYaw = 0.0f; // Character facing yaw (radians, 0 = facing -Y in Mixamo rest)
    glm::vec3 horizontalVelocity{0.0f};
    float verticalVelocity = 0.0f;
    bool isGrounded = true;
    bool inWater = false;
    float waterSurfaceZ = 0.0f;
    bool inWallTouchTrigger = false;
    bool inInteractTrigger = false;
    float gravityZ = -9.81f;
};

struct SkinnedRenderVertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    glm::vec3 color{0.78f, 0.78f, 0.80f};
    glm::vec2 uv{0.0f, 0.0f};
};

struct RaycastHitResult {
    bool hit = false;
    glm::vec3 point{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    float distance = 0.0f;
};

using SceneRaycastCallback = std::function<RaycastHitResult(const glm::vec3& origin, const glm::vec3& dir, float maxDist)>;

enum class AimPhase : uint8_t {
    Inactive = 0,
    Drawing = 1,
    Holding = 2,
    Shooting = 3,
    PostShotReady = 4,
    Closing = 5
};

struct AlsStepResult {
    std::vector<SkinnedRenderVertex> vertices;
    bool aimShotFired = false;
    bool primaryAttackStarted = false;
    bool secondaryAttackStarted = false;
    bool interactTriggered = false;
    std::string activeBaseClipName;
    std::string activeUpperClipName;
    uint32_t activeBaseClipId = 0;
    uint32_t activeUpperClipId = 0;
    float baseProgress = 0.0f;  // 0..1 within each clip
    float upperProgress = 0.0f;
    std::string stateDebugLabel;
};

struct CharacterAnimOverride {
    bool active = false;
    const CharacterAnimClip* clip = nullptr;
    const CharacterAsset* sourceRig = nullptr; // Non-null when retargeting from another Mixamo rig (e.g. Player Swim onto NPC)
    bool loop = true;
    bool organicReverse = false;
    float normalizedProgress01 = -1.0f; // >=0 drives position within clip [0..1]
    float blendDurationSec = 0.28f;
    std::string stateLabel;
};

/// Returns true if a clip name indicates dual forward+reverse usage such as "(and reverse)".
inline bool ClipHasAndReverseTag(const std::string& clipName) {
    std::string low = clipName;
    for (char& ch : low) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return low.find("and reverse") != std::string::npos ||
           low.find("(reverse)") != std::string::npos ||
           low.find("y reversa") != std::string::npos;
}

/// Advanced Locomotion System (ALS) runtime evaluator: smooth clip crossfades,
/// upper/lower body layering, aim hold/release detection, physics-synced jump timing,
/// procedural slope/stair Foot IK, and Wall-Touch Hand IK.
class AlsAnimator {
public:
    void Reset(const CharacterAsset& character);

    AlsStepResult Update(
        const CharacterAsset& character,
        const CharacterInputState& input,
        const CharacterPhysicsState& physics,
        const SceneRaycastCallback& raycast,
        float dt,
        const CharacterAnimOverride* externalOverride = nullptr
    );

    const std::string& CurrentStateLabel() const { return stateLabel_; }
    /// Largest foot tilt applied by the slope alignment in the last update (degrees; for tests / debug).
    float LastFootTiltDeg() const { return lastFootTiltDeg_; }
    /// Local position of a bone in the last evaluated pose (read-only; used by self-tests).
    glm::vec3 CurrentBoneLocalPos(size_t boneIndex) const {
        return boneIndex < currentPose_.size() ? currentPose_[boneIndex].pos : glm::vec3(0.0f);
    }

    struct BoneLocalPose {
        glm::vec3 pos{0.0f};
        glm::quat rot{1.0f, 0.0f, 0.0f, 0.0f};
    };
    const std::vector<BoneLocalPose>& CurrentPose() const { return currentPose_; }

    // Pose building blocks, shared with the cinematics
    void SamplePose(const CharacterAsset& ch, const CharacterAnimClip& clip, float timeSec, bool loop,
                    std::vector<BoneLocalPose>& outPose, const CharacterAsset* clipSourceRig = nullptr) const {
        SampleClipPose(ch, clip, timeSec, loop, outPose, clipSourceRig);
    }
    void MixPoses(const std::vector<BoneLocalPose>& a, const std::vector<BoneLocalPose>& b, float alpha, std::vector<BoneLocalPose>& out) const {
        BlendPoses(a, b, alpha, out);
    }
    /// Bone matrices in character space.
    static void PoseBoneMatrices(const CharacterAsset& ch, const std::vector<BoneLocalPose>& pose, std::vector<glm::mat4>& outMats);
    static void SkinPose(const CharacterAsset& ch, const std::vector<BoneLocalPose>& pose,
                         std::vector<SkinnedRenderVertex>& outVertices, bool includeHidden = false);
    /// Next update cross-fades from `pose` (end of a cinematic) instead of jumping to the gameplay animation.
    void StartFromPose(const std::vector<BoneLocalPose>& pose);

private:

    const CharacterAnimClip* FindClipByRole(const CharacterAsset& ch, CharacterAnimRole role) const;
    const CharacterAnimClip* FindCustomTriggeredClip(const CharacterAsset& ch, const CharacterInputState& input, bool moving, bool& outUpperOnly) const;

    void SampleClipPose(
        const CharacterAsset& ch,
        const CharacterAnimClip& clip,
        float timeSec,
        bool loop,
        std::vector<BoneLocalPose>& outPose,
        const CharacterAsset* clipSourceRig = nullptr,
        bool organicReverse = false,
        float organicProgress01 = -1.0f
    ) const;
    void BlendPoses(const std::vector<BoneLocalPose>& a, const std::vector<BoneLocalPose>& b, float alpha, std::vector<BoneLocalPose>& out) const;
    void ApplyUpperBodyMask(const CharacterAsset& ch, const std::vector<BoneLocalPose>& lower, const std::vector<BoneLocalPose>& upper, float weight, std::vector<BoneLocalPose>& out) const;

    void SolveProceduralFootIK(const CharacterAsset& ch, const CharacterPhysicsState& phys, const SceneRaycastCallback& raycast, float dt, bool isMoving, std::vector<BoneLocalPose>& pose);
    void SolveProceduralWallHandIK(const CharacterAsset& ch, const CharacterPhysicsState& phys, const SceneRaycastCallback& raycast, float dt, std::vector<BoneLocalPose>& pose);

    uint32_t currBaseClipId_ = 0;
    float currBaseTime_ = 0.0f;
    uint32_t prevBaseClipId_ = 0;
    float prevBaseTime_ = 0.0f;
    float baseBlendAlpha_ = 1.0f;
    uint64_t currBaseStateKey_ = 0;
    std::vector<BoneLocalPose> prevPoseSnapshot_;

    uint32_t activeActionClipId_ = 0;
    float activeActionTime_ = 0.0f;
    float upperLayerWeight_ = 0.0f;
    bool actionFullBody_ = false;
    AimPhase aimPhase_ = AimPhase::Inactive;
    bool prevLmbHeld_ = false;
    bool wasAirborne_ = false;
    float airborneElapsed_ = 0.0f;
    float estimatedAirDuration_ = 0.75f;
    float jumpPeakVz_ = 5.8f;
    float lastAirVz_ = 0.0f;          // vertical speed on the last airborne frame
    float landingRecoverySec_ = 0.0f; // > 0 while the jump clip's landing part plays after touchdown

    float prevPhysZ_ = 0.0f;
    bool hasPrevPhysZ_ = false;
    float visualStepOffsetZ_ = 0.0f;
    float interactSuppressTimer_ = 0.0f;

    float smoothedHipOffsetZ_ = 0.0f;
    glm::vec3 footNormalL_{0.0f, 0.0f, 1.0f}; // smoothed ground normal under each foot (character space)
    glm::vec3 footNormalR_{0.0f, 0.0f, 1.0f};
    float lastFootTiltDeg_ = 0.0f;
    float swimHipSinkZ_ = 0.0f;
    float smoothedLeftFootTargetZ_ = 0.0f;
    float smoothedRightFootTargetZ_ = 0.0f;
    float wallLeftBlend_ = 0.0f;
    float wallRightBlend_ = 0.0f;

    std::vector<BoneLocalPose> currentPose_;
    std::string stateLabel_ = "Reposo";
};

} // namespace oge
