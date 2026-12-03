#pragma once

#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <vector>

namespace oge {

enum class BoneBodyRegion : uint8_t {
    RootLower = 0,
    UpperBody = 1,
    LeftArm = 2,
    RightArm = 3,
    LeftLeg = 4,
    RightLeg = 5
};

struct SkeletonBone {
    std::string name;
    int32_t parentIndex = -1;
    BoneBodyRegion region = BoneBodyRegion::RootLower;
    glm::vec3 restLocalPos{0.0f};
    glm::quat restLocalRot{1.0f, 0.0f, 0.0f, 0.0f};
    glm::mat4 invBindMatrix{1.0f};
};

struct SkinnedVertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    glm::vec3 color{0.78f, 0.78f, 0.80f};
    glm::vec2 uv{0.0f, 0.0f};
    glm::ivec4 boneIds{0, 0, 0, 0};
    glm::vec4 boneWeights{1.0f, 0.0f, 0.0f, 0.0f};
};

struct CharacterSubmeshRange {
    std::string name;
    uint32_t vertexStart = 0;
    uint32_t vertexCount = 0;
    bool visible = true;
};

struct CharacterMorphTarget {
    std::string name;
    std::vector<glm::vec3> deltaPositions; // Matches bindVertices.size()
};

enum class CharacterAnimRole : uint8_t {
    Custom = 0,
    Idle = 1,
    Walk = 2,
    WalkBack = 3,
    Run = 4,
    Jump = 5,
    CrouchIdle = 6,
    CrouchWalk = 7,
    AttackPrimary = 8,    // Left Mouse Button
    AttackSecondary = 9,  // Right Mouse Button
    AimShoot = 10,        // Shift + Left Mouse Button
    Block = 11,
    Swim = 12,
    Interact = 13         // F key
};

enum class InputTriggerKind : uint8_t {
    None = 0,
    Key = 1,
    MouseLeft = 2,
    MouseRight = 3,
    ShiftMouseLeft = 4,
    MovePlusKey = 5,
    AutoIdle = 6,
    AutoSwim = 7
};

struct CharacterKeyBinding {
    InputTriggerKind kind = InputTriggerKind::None;
    int primaryKey = 0;      // GLFW key code (e.g. GLFW_KEY_W, GLFW_KEY_R)
    int modifierMask = 0;    // 0 = none, 1 = Shift, 2 = Ctrl
    std::string displayLabel = "Sin asignar";
};

struct AnimBonePoseSample {
    glm::vec3 localPos{0.0f};
    glm::quat localRot{1.0f, 0.0f, 0.0f, 0.0f};
    bool hasTrack = false;
};

struct CharacterAnimClip {
    uint32_t id = 0;
    std::string name;
    std::string sourcePath;
    CharacterAnimRole role = CharacterAnimRole::Custom;
    CharacterKeyBinding binding;

    float fps = 24.0f;
    int32_t frameCount = 0;
    int32_t boneCount = 0;

    bool loop = true;
    bool upperBodyOnly = false;
    bool hasHoldPoint = false;
    float holdFrame = 0.0f;
    float releaseEndFrame = 0.0f;
    float speedScale = 1.0f;

    // Indexed as [frame * boneCount + boneIndex]
    std::vector<AnimBonePoseSample> samples;
};

struct CharacterSemanticBones {
    int32_t hips = -1;
    int32_t spine = -1;
    int32_t spine2 = -1;
    int32_t head = -1;
    int32_t leftArm = -1;
    int32_t leftForeArm = -1;
    int32_t leftHand = -1;
    int32_t rightArm = -1;
    int32_t rightForeArm = -1;
    int32_t rightHand = -1;
    int32_t leftUpLeg = -1;
    int32_t leftLeg = -1;
    int32_t leftFoot = -1;
    int32_t rightUpLeg = -1;
    int32_t rightLeg = -1;
    int32_t rightFoot = -1;
};

struct CharacterAsset {
    uint32_t id = 0;
    std::string name;
    std::string sourcePath;
    float heightMeters = 1.90f;
    float radiusMeters = 0.34f;
    glm::vec3 boundsMin{-0.4f, -0.4f, 0.0f};
    glm::vec3 boundsMax{0.4f, 0.4f, 1.9f};

    std::vector<SkeletonBone> bones;
    std::vector<SkinnedVertex> bindVertices;
    std::vector<CharacterSubmeshRange> submeshes;
    std::vector<CharacterMorphTarget> morphTargets;
    std::string sourceTexturePath;
    CharacterSemanticBones semanticBones;

    std::vector<CharacterAnimClip> animations;
    uint32_t nextAnimId = 1;

    // Physics / Locomotion parameters
    bool characterPhysicsApplied = false;
    float walkSpeed = 2.6f;
    float runSpeed = 5.6f;
    float crouchSpeed = 1.6f;
    float swimSpeed = 2.4f;
    float jumpSpeed = 5.8f;
    float maxSlopeDeg = 48.0f;
    float stepUpHeight = 0.42f;
    bool enableFootIK = true;
    bool enableWallHandIK = true;
};

struct ThirdPersonCameraConfig {
    bool enabled = false;
    float distanceMeters = 4.2f;
    float heightOffsetMeters = 1.50f;
    float shoulderOffsetMeters = 0.38f;
    float yaw = 1.5708f; // Behind -Y facing character (looking toward -Y)
    float pitch = 0.25f;
    float sensitivity = 0.0032f;
    float smoothSpeed = 14.0f;
    float collisionRadiusMeters = 0.22f;
    bool cameraCullingEnabled = true;
    float cullingMarginMeters = 2.5f;
    glm::vec3 smoothedFocus{0.0f};
    float smoothedDistance = 4.2f;
    bool initialized = false;
};

} // namespace oge
