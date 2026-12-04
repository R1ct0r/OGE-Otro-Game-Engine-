#pragma once

// Cinematics data (saved in the .oge since v25; sounds and static cameras since v26). Everything needed to play a cinematic is embedded here,
// including its Mixamo clips, so exported games never read the cinematics/ folder.

#include "character/character_data.hpp"
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <string>
#include <vector>

namespace oge {

enum class CinematicMode : uint8_t {
    Manual = 0,   // Camera + character rig keyed by hand
    SemiAuto = 1  // Numbered Mixamo actions; OGE works out how the character moves between them
};

/// How the character gets from one place to another.
enum class CinematicMove : uint8_t {
    None = 0,
    Walk = 1,
    Run = 2,
    Crouch = 3,
    Crawl = 4,
    Swim = 5,
    Jump = 6,
    Climb = 7,
    Fall = 8
};
inline constexpr int kCinematicMoveCount = 9;

/// Clips shared between copies of a cinematic (undo, play mode...): never modified in place.
struct CinematicClipSet {
    std::vector<std::string> boneNames;     // Rig the clips were imported for (retargets if the character changes)
    std::vector<int32_t> boneParents;
    std::vector<CharacterAnimClip> clips;
};

struct CinematicCameraKey {
    float frame = 1.0f;
    glm::vec3 position{0.0f};
    float yaw = 0.0f;      // Same convention as Camera (orbit angles)
    float pitch = 0.0f;
    float distance = 5.0f; // Distance to the orbit target (keeps the editor camera comfortable)
    bool still = false;    // Static camera: stays here until the next keyframe, then cuts to it
    bool cut = false;      // The camera appears here instead of travelling from the previous keyframe
};

struct CinematicPoseKey {
    float frame = 1.0f;
    glm::vec3 position{0.0f};
    float yaw = 0.0f;
    std::vector<glm::vec3> bonePos;
    std::vector<glm::quat> boneRot;
};

/// One numbered action of the Semi-Auto mode ("1_Leaning.fbx").
struct CinematicAction {
    int32_t clip = -1;             // Index in the clip set
    glm::vec3 position{0.0f};
    float yaw = 0.0f;
    float durationFrames = 0.0f;   // 0 = not timed yet
    int32_t travelClip = -1;       // Clip forced by the user to arrive here (-1 = automatic)
    // Computed by the planner
    float startFrame = 1.0f;
    float travelStartFrame = 1.0f;
    std::string travelSummary;     // "Caminar 4.2 m"
    bool travelBlocked = false;    // No route found: goes in a straight line
};

enum class CinematicSpanTiming : uint8_t {
    Loop = 0,      // Clip plays in real time, looping
    Distance = 1,  // Clip advances with the distance covered (feet do not slide)
    Stretch = 2    // Clip is fitted once into the span (jumps, climbs)
};

/// A clip that is on during [startFrame, endFrame], fading in from the previous one.
struct CinematicSpan {
    int32_t clip = -1;
    CinematicSpanTiming timing = CinematicSpanTiming::Loop;
    float startFrame = 1.0f;
    float endFrame = 1.0f;
    float blendFrames = 8.0f;
    float metersPerSecond = 1.4f;  // Natural speed of the clip (Distance)
    float clipIn = 0.0f;           // Part of the clip used (seconds; Stretch)
    float clipOut = 0.0f;
    float distanceOffset = 0.0f;   // Distance already covered when the span begins
    bool stripRootMotion = true;
};

struct CinematicRootKey {
    float frame = 1.0f;
    glm::vec3 position{0.0f};
    float yaw = 0.0f;       // Unwrapped (no +-180 jumps)
    float distance = 0.0f;  // Metres covered since the cinematic started
};

/// Blender animation of a mesh, moved in time inside this cinematic only.
struct CinematicMeshAnim {
    uint32_t objectId = 0;
    std::string objectName;
    float shiftFrames = 0.0f;
    bool staysAfter = false; // The object stays as the animation left it; its triggers can use it again
};

enum class CinematicSoundMode : uint8_t {
    Once = 0,   // Heard once, inside the cinematic
    InGame = 1  // Keeps playing when the cinematic ends, without restarting
};

/// A sound of the scene that starts at a frame of the cinematic.
struct CinematicSound {
    uint32_t objectId = 0;
    std::string objectName;
    float startFrame = 1.0f;
    CinematicSoundMode mode = CinematicSoundMode::Once;
};

struct Cinematic {
    int32_t number = 1;
    CinematicMode mode = CinematicMode::Manual;
    float fps = 24.0f;
    float lengthFrames = 120.0f;   // Frames 1..lengthFrames
    std::vector<CinematicCameraKey> cameraKeys;
    std::vector<CinematicPoseKey> poseKeys;       // Manual
    std::vector<CinematicAction> actions;         // Semi-Auto
    std::vector<CinematicSpan> spans;             // Semi-Auto (computed)
    std::vector<CinematicRootKey> rootKeys;       // Semi-Auto (computed)
    std::vector<CinematicMeshAnim> meshAnims;
    std::vector<CinematicSound> sounds;
    std::shared_ptr<const CinematicClipSet> clipSet;
    uint64_t revision = 0;                        // Not saved: changes on every edit (undo comparison)
};

} // namespace oge
